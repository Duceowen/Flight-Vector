// The Direct3D 12 reader, for a game whose frame is drawn by a D3D12 renderer (edup-next). Included once, inside fv_dll.cpp's namespace.
//
// It touches nothing of the renderer's own: it detours the system's D3D12 runtime (d3d12.dll / D3D12Core.dll) only, always calls the
// original, and changes no argument and no result.
//
//   D3D12CreateDevice            the first device made names the runtime's code for the methods below, before any buffer exists on it
//   ID3D12Resource::Map          where CPU-written (upload) buffers are: GPU address range -> CPU pointer
//   Set*RootConstantBufferView,  which GPU addresses are bound as constant buffers. Only the address is noted, in a ring
//   CreateConstantBufferView
//   CopyBufferRegion             upload -> default copies: the destination's addresses read from the source's CPU memory
//   ExecuteCommandLists          the CPU has finished writing what is submitted: test the noted addresses for the camera's rows
//
// Upload memory is write-combined, so reads bypass the cache: only the 96 bytes of the camera's rows are read, with streaming loads,
// each address once a submission, within a budget. The route the camera was found on gets most of the budget.

using D12CreateDeviceFn = HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
using D12MapFn = HRESULT(STDMETHODCALLTYPE*)(ID3D12Resource*, UINT, const D3D12_RANGE*, void**);
using D12CbvFn = void(STDMETHODCALLTYPE*)(ID3D12Device*, const D3D12_CONSTANT_BUFFER_VIEW_DESC*, D3D12_CPU_DESCRIPTOR_HANDLE);
using D12RootCbvFn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT, D3D12_GPU_VIRTUAL_ADDRESS);
using D12CopyFn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12Resource*, UINT64, ID3D12Resource*, UINT64, UINT64);
using D12ExecFn = void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);

constexpr int k12Map = 8, k12Exec = 10, k12CopyRegion = 15, k12Cbv = 17, k12ComputeRootCbv = 37, k12GraphicsRootCbv = 38;
constexpr UINT64 k12SceneBytes = fv::kClipEndBytes;           // a constant buffer must reach this far to hold the camera's rows

std::atomic<bool> g_12active{false};      // D3D12 is the renderer: a device was made and its functions detoured
std::atomic<uint64_t> g_12binds{0}, g_12maps{0}, g_12copies{0}, g_12execs{0};
uint64_t g_12atOrigin = 0, g_12otherView = 0, g_12leftover = 0, g_12minor = 0;
uint64_t g_12rejFyLow = 0, g_12rejFyHigh = 0, g_12rejAspect = 0;
float g_12rejFyMin = 999.0f, g_12rejFyMax = 0.0f;
float g_12activeFy = 0.0f;
double g_12activeFyAt = 0.0;
constexpr int kRecentCam12 = 16;
uint64_t g_12recentCamVa[kRecentCam12] = {};
int g_12recentCamHead = 0;

bool isRecentCamVa12(uint64_t va) {
    for (int i = 0; i < kRecentCam12; ++i) {
        const uint64_t r = g_12recentCamVa[i];
        if (r && (va >= r ? va - r : r - va) <= 65536ull) return true;
    }
    return false;
}
void recordRecentCamVa12(uint64_t va) {
    for (int i = 0; i < kRecentCam12; ++i) if (g_12recentCamVa[i] == va) return;
    g_12recentCamVa[g_12recentCamHead] = va;
    g_12recentCamHead = (g_12recentCamHead + 1) % kRecentCam12;
}
uint64_t g_12unmappedBy[4][16] = {};       // [route kind][root parameter], under g_probeLock
uint64_t g_12tested = 0, g_12unmapped = 0, g_12overBudget = 0, g_12cameras = 0, g_12totalCameras = 0;   // under g_probeLock

// ---- CPU-visible memory by GPU address -------------------------------------------------------------------------------------------------

struct Range12 { uint64_t va, size; const uint8_t* cpu; };
SRWLOCK g_12rangeLock = SRWLOCK_INIT;
std::vector<Range12> g_12ranges;          // sorted by va, never overlapping
struct Alias12 { uint64_t va, size; const uint8_t* cpu; double at; };
constexpr int kAlias12 = 256;
Alias12 g_12alias[kAlias12] = {};         // recent copies' destinations (under g_12rangeLock)
unsigned g_12aliasNext = 0;

const Range12* rangeOf12(uint64_t va) {   // g_12rangeLock held
    auto it = std::upper_bound(g_12ranges.begin(), g_12ranges.end(), va, [](uint64_t v, const Range12& r) { return v < r.va; });
    if (it == g_12ranges.begin()) return nullptr;
    --it;
    return va - it->va < it->size ? &*it : nullptr;
}

void addRange12(uint64_t va, uint64_t size, const uint8_t* cpu) {
    AcquireSRWLockShared(&g_12rangeLock);
    const Range12* r = rangeOf12(va);
    const bool same = r && r->va == va && r->size == size && r->cpu == cpu;
    ReleaseSRWLockShared(&g_12rangeLock);
    if (same) return;
    AcquireSRWLockExclusive(&g_12rangeLock);
    // Whatever overlapped these addresses has been released: the runtime never gives two live buffers the same ones, except placed
    // buffers sharing a heap, and then the newest is the one in use.
    g_12ranges.erase(std::remove_if(g_12ranges.begin(), g_12ranges.end(),
                                    [&](const Range12& o) { return o.va < va + size && va < o.va + o.size; }), g_12ranges.end());
    const Range12 n{va, size, cpu};
    g_12ranges.insert(std::upper_bound(g_12ranges.begin(), g_12ranges.end(), va, [](uint64_t v, const Range12& o) { return v < o.va; }), n);
    ReleaseSRWLockExclusive(&g_12rangeLock);
}

// Reading there faulted. If the system says the buffer's memory is gone, the buffer has been released: forget it (a new Map of those
// addresses adds it again), so it faults once and not at every bind. Memory still there is kept, so a live buffer is never lost.
bool memoryGone12(const uint8_t* p) {
    MEMORY_BASIC_INFORMATION m{};
    return !VirtualQuery(p, &m, sizeof(m)) || m.State != MEM_COMMIT;
}
void forget12(uint64_t va) {
    AcquireSRWLockExclusive(&g_12rangeLock);
    if (const Range12* r = rangeOf12(va)) {
        if (memoryGone12(r->cpu + (va - r->va) + fv::kClipFirstRow * 16)) g_12ranges.erase(g_12ranges.begin() + (r - g_12ranges.data()));
    } else {
        for (Alias12& a : g_12alias) if (a.size && va >= a.va && va - a.va < a.size) a = Alias12{};
    }
    ReleaseSRWLockExclusive(&g_12rangeLock);
}

const uint8_t* cpuOf12(uint64_t va, double now) {
    const uint8_t* p = nullptr;
    AcquireSRWLockShared(&g_12rangeLock);
    if (const Range12* r = rangeOf12(va)) {
        if (va - r->va + k12SceneBytes <= r->size) p = r->cpu + (va - r->va);
    } else {
        for (int i = 1; i <= kAlias12 && !p; ++i) {           // newest first
            const Alias12& a = g_12alias[(g_12aliasNext - i) % kAlias12];
            if (a.size && now - a.at < 0.5 && va >= a.va && va - a.va + k12SceneBytes <= a.size) p = a.cpu + (va - a.va);
        }
    }
    ReleaseSRWLockShared(&g_12rangeLock);
    return p;
}

// ---- noted addresses ---------------------------------------------------------------------------------------------------------------------

// One entry: the address (48 bits) and the route it came by (graphics or compute root parameter n, or a descriptor).
constexpr uint32_t kRing12 = 1u << 15;
std::atomic<uint64_t> g_12ring[kRing12];
std::atomic<uint32_t> g_12head{0};
uint32_t g_12tail = 0;                    // under g_probeLock
std::atomic<uint32_t> g_12epoch{1};
enum : uint32_t { kRouteGraphics = 0x100, kRouteCompute = 0x200, kRouteDescriptor = 0x300 };

void note12(uint64_t va, uint32_t route) {
    if (!va || (va >> 48)) return;
    // The same address is bound for draw after draw: once a submission per thread is enough.
    struct Seen { uint64_t va; uint32_t epoch, route; };
    thread_local Seen seen[256];
    const uint32_t epoch = g_12epoch.load(std::memory_order_relaxed);
    Seen& s = seen[((va >> 8) ^ (va >> 16)) & 255u];
    if (s.va == va && s.epoch == epoch && s.route == route) return;
    s = Seen{va, epoch, route};
    g_12binds.fetch_add(1, std::memory_order_relaxed);
    const uint32_t at = g_12head.fetch_add(1, std::memory_order_relaxed);
    g_12ring[at % kRing12].store(va | (static_cast<uint64_t>(route) << 48), std::memory_order_release);
}

// The camera's rows, by streaming loads. dst: 16-byte aligned, 96 bytes. The source is 16-byte aligned (constant buffers are on 256).
bool streamRows12(void* dst, const uint8_t* src) {
    bool ok = false;
    FV_TRY {
        __m128i* d = static_cast<__m128i*>(dst);
        __m128i* s = reinterpret_cast<__m128i*>(const_cast<uint8_t*>(src));
        for (int i = 0; i < 6; ++i) _mm_store_si128(d + i, _mm_stream_load_si128(s + i));
        ok = true;
    }
    FV_EXCEPT { ++g_faults; }
    return ok;
}

struct Route12 { uint32_t route; double at; uint64_t cameras; };
Route12 g_12routes[8] = {};               // where cameras were found lately
bool goodRoute12(uint32_t route, double now) {
    for (const Route12& r : g_12routes) if (r.cameras && r.route == route && now - r.at < 5.0) return true;
    return false;
}
void creditRoute12(uint32_t route, double now) {
    Route12* slot = nullptr;
    for (Route12& r : g_12routes) if (r.cameras && r.route == route) { slot = &r; break; }
    if (!slot) {
        slot = &g_12routes[0];
        for (Route12& r : g_12routes) if (r.at < slot->at) slot = &r;
        *slot = Route12{route, now, 0};
        logLine("d3d12: camera rows found on %s %u", route >= kRouteDescriptor ? "a descriptor" : route >= kRouteCompute ? "compute root parameter"
                : "graphics root parameter", route & 0xFFu);
    }
    slot->at = now;
    ++slot->cameras;
}

void report12(double now) {               // g_probeLock held
    static double last = 0;
    if (now - last < 5.0) return;
    last = now;
    AcquireSRWLockShared(&g_12rangeLock);
    const size_t ranges = g_12ranges.size();
    ReleaseSRWLockShared(&g_12rangeLock);
    logLine("5s: d3d12: submissions=%llu upload maps=%llu (%llu ranges) upload copies=%llu; constant-buffer addresses noted=%llu tested=%llu "
            "not CPU memory=%llu over budget=%llu; camera rows=%llu",
            static_cast<unsigned long long>(g_12execs.exchange(0)), static_cast<unsigned long long>(g_12maps.exchange(0)),
            static_cast<unsigned long long>(ranges), static_cast<unsigned long long>(g_12copies.exchange(0)),
            static_cast<unsigned long long>(g_12binds.exchange(0)), static_cast<unsigned long long>(g_12tested),
            static_cast<unsigned long long>(g_12unmapped), static_cast<unsigned long long>(g_12overBudget),
            static_cast<unsigned long long>(g_12cameras));
    char text[300];
    size_t used = 0;
    text[0] = 0;
    for (int k = 1; k < 4; ++k)
        for (int i = 0; i < 16; ++i)
            if (g_12unmappedBy[k][i] && used + 40 < sizeof(text))
                used += static_cast<size_t>(std::snprintf(text + used, sizeof(text) - used, " %s%d=%llu", k == 1 ? "gfx" : k == 2 ? "cmp" : "desc", i,
                                                          static_cast<unsigned long long>(g_12unmappedBy[k][i])));
    logLine("  d3d12: views ignored: measured from the cockpit=%llu, not the cockpit's shape or field of view=%llu, leftovers of earlier frames=%llu, carried by a stray buffer=%llu; not CPU memory by route:%s", static_cast<unsigned long long>(g_12atOrigin),
            static_cast<unsigned long long>(g_12otherView), static_cast<unsigned long long>(g_12leftover),
            static_cast<unsigned long long>(g_12minor), text);
    if (g_12otherView >= 500) {
        logLine("  d3d12: oth detail: fy-low=%llu fy-high=%llu aspect=%llu fy-range=[%.2f..%.2f] activeFy=%.2f expectFy=%.2f",
                static_cast<unsigned long long>(g_12rejFyLow), static_cast<unsigned long long>(g_12rejFyHigh),
                static_cast<unsigned long long>(g_12rejAspect), g_12rejFyMin < 900.0f ? g_12rejFyMin : 0.0f,
                g_12rejFyMax, g_12activeFy, g_expectFy);
    }
    std::memset(g_12unmappedBy, 0, sizeof(g_12unmappedBy));
    g_12tested = g_12unmapped = g_12overBudget = g_12cameras = g_12atOrigin = g_12otherView = g_12leftover = g_12minor = 0;
    g_12rejFyLow = g_12rejFyHigh = g_12rejAspect = 0;
    g_12rejFyMin = 999.0f; g_12rejFyMax = 0.0f;
}

// Leftover cameras. A renderer's upload memory is recycled over seconds, and an address may be noted for a list still being recorded,
// before its new contents are written: what is read there is then a camera of seconds ago. Live 2026-12-26 the ship, braking, "went back"
// to points it had passed 1 to 9 s before, which read as speed at a standstill. A camera is a new one every frame while anything moves, so
// one that was seen, then not seen for a while, and is now back is a leftover. (At rest the same camera comes every frame: no gap.)
struct Sighting12 { uint64_t key; double last, backSince, backLast; };
Sighting12 g_12seen[1u << 16] = {};       // under g_probeLock

uint64_t cameraKey12(const fv::Camera& c) {
    uint32_t w[6];
    std::memcpy(w, c.eye, 12);
    std::memcpy(w + 3, c.forward, 12);
    uint64_t h = 1469598103934665603ull;
    for (uint32_t x : w) { h ^= x; h *= 1099511628211ull; h ^= h >> 29; }
    return h ? h : 1;
}

bool leftover12(uint64_t key, double now) {
    Sighting12* slot = nullptr;
    for (uint32_t i = 0; i < 8; ++i) {
        Sighting12& e = g_12seen[(key + i) & 0xFFFFu];
        if (e.key == key) {
            if (now - e.last <= 0.1 || now - e.last > 60.0) { e.last = now; e.backLast = 0; return false; }
            // Back after a gap. If it stays, every frame for a quarter of a second, it is real (the view returned to its exact rest pose).
            if (now - e.backLast > 0.05) e.backSince = now;
            e.backLast = now;
            if (now - e.backSince < 0.25) return true;
            e.last = now;
            return false;
        }
        if (!slot || e.last < slot->last) slot = &e;
    }
    *slot = Sighting12{key, now, 0, 0};
    return false;
}

// A submission's distinct cameras, with how many of its constant buffers carry each.
struct Cluster12 { uint64_t key; int count; uint32_t route; float fy; float rows[6][4]; };

void drain12() {
    if (!TryEnterCriticalSection(&g_probeLock)) return;       // another queue's submission is at it; it or the next one takes ours
    g_12epoch.fetch_add(1, std::memory_order_relaxed);
    const uint32_t head = g_12head.load(std::memory_order_acquire);
    if (head - g_12tail > kRing12) { g_12overBudget += head - g_12tail - kRing12; g_12tail = head - kRing12; }
    const double now = nowSeconds();
    static uint64_t tested[2048];                             // this submission's addresses, by hash (threads repeat each other)
    static uint32_t testedAt[2048];
    static uint32_t stamp = 0;
    ++stamp;
    // Unknown routes get a share of the budget even once the camera is found, at a different place each time, so a changed route is found.
    bool any = false;
    for (const Route12& r : g_12routes) any |= r.cameras && now - r.at < 5.0;
    int goodBudget = 2048, otherBudget = any ? 512 : 1024, descriptorBudget = 512;   // (descriptors are already chosen by size)
    const uint32_t count = head - g_12tail;
    static uint32_t phase = 0;
    phase += 7919;
    alignas(16) static uint8_t scene[fv::kClipEndBytes];      // only its last 96 bytes, the camera's rows, are filled and read
    Cluster12 clusters[48];
    int nClusters = 0;
    // Pass 0: recent camera VA ranges on good routes; Pass 1: remaining good routes; Pass 2: unknown routes.
    for (int pass = 0; pass < 3; ++pass) {
        for (uint32_t k = 0; k < count; ++k) {
            const uint32_t at = pass < 2 ? g_12tail + k : g_12tail + (k + phase) % count;
            const uint64_t e = g_12ring[at % kRing12].load(std::memory_order_acquire);
            const uint64_t va = e & 0xFFFFFFFFFFFFull;
            const uint32_t route = static_cast<uint32_t>(e >> 48);
            if (!va) continue;
            const bool good = goodRoute12(route, now);
            const bool hot = good && isRecentCamVa12(va);
            if (pass == 0 && !hot) continue;
            if (pass == 1 && (!good || hot)) continue;
            if (pass == 2 && good) continue;
            int& budget = pass < 2 ? goodBudget : route == kRouteDescriptor ? descriptorBudget : otherBudget;
            if (budget <= 0) { ++g_12overBudget; continue; }
            const uint32_t h = static_cast<uint32_t>((va >> 8) * 2654435761u >> 16) & 2047u;
            if (testedAt[h] == stamp && tested[h] == va) continue;
            tested[h] = va;
            testedAt[h] = stamp;
            const uint8_t* cpu = cpuOf12(va, now);
            if (!cpu) { ++g_12unmapped; ++g_12unmappedBy[(route >> 8) & 3u][route & 15u]; continue; }
            --budget;
            ++g_12tested;
            if (!streamRows12(scene + fv::kClipFirstRow * 16, cpu + fv::kClipFirstRow * 16)) { forget12(va); continue; }
            fv::Camera c;
            float rows[6][4];
            std::memcpy(rows, scene + fv::kClipFirstRow * 16, sizeof(rows));
            if (!fv::readCamera(rows, c)) continue;
            ++g_12cameras;
            // Views measured from the cockpit, not from the world: the same direction and shape as the ship's camera, with the eye at the
            // origin or a step from it. Live 2026-12-26, opening a side panel at rest: (0,-2,0), (0.5,0,0), (0,0,1.03) in turn with the
            // real eye 12 m away, which read as speed. A ship really passing this close to the world's origin loses a frame or two.
            if (c.eye[0] * c.eye[0] + c.eye[1] * c.eye[1] + c.eye[2] * c.eye[2] < 3.0f * 3.0f) { ++g_12atOrigin; continue; }
            // Every constant buffer is looked at here, so rows that merely look like a camera turn up too. One nearly infinitely wide
            // (live 2026-12-26: scale 0.00) became readSceneCamera's "widest view", and the real one was then refused as a narrower
            // pass. The cockpit's scale is near Elite's own field of view setting.
            static double expectedAt = 0, fovReadAt = 0;
            if (now - expectedAt > 5.0 && now - fovReadAt > 5.0 && std::strcmp(g_cfg.fovFrom, "flight_vector.ini") != 0) {
                fovReadAt = now;                              // none lately: the setting may have been changed in the game's menu
                const double fov = readEliteFov();
                if (fov > 10.0) g_expectFy = fv::fyFromFovDeg(fov);
            }
            // Adaptive cockpit fy tracking: start from Elite's FOV setting, follow live fy smoothly (boost/panel/render-scale shifts),
            // and fall back to a wide physical band if no camera passed for > 1.0 s so FOV changes never starve the stream.
            if (g_12activeFy <= 0.0f && g_expectFy > 0.0f) g_12activeFy = g_expectFy;
            const bool starved = g_12activeFyAt > 0.0 && (now - g_12activeFyAt > 1.0);
            const float refFy = g_12activeFy > 0.0f ? g_12activeFy : g_expectFy;
            const float loFy = (!starved && refFy > 0.0f) ? 0.60f * refFy : 0.4f;
            const float hiFy = (!starved && refFy > 0.0f) ? 1.60f * refFy : 4.0f;
            const bool plausible = c.fy > loFy && c.fy < hiFy;
            if (plausible) {
                expectedAt = now;
            } else {
                ++g_12otherView;
                if (c.fy <= loFy) ++g_12rejFyLow; else ++g_12rejFyHigh;
                if (c.fy < g_12rejFyMin) g_12rejFyMin = c.fy;
                if (c.fy > g_12rejFyMax) g_12rejFyMax = c.fy;
                continue;
            }
            // Only the window's own shape: the square reflection views carry the same rows and may come by another route.
            refreshAspect(now);
            if (!(g_wantAspect > 0 && std::fabs(c.aspect() / g_wantAspect - 1.0f) < 0.03f)) { ++g_12otherView; ++g_12rejAspect; continue; }
            g_12activeFy = g_12activeFy > 0.0f ? (g_12activeFy + 0.1f * (c.fy - g_12activeFy)) : c.fy;
            g_12activeFyAt = now;
            ++g_12totalCameras;
            creditRoute12(route, now);
            recordRecentCamVa12(va);
            const uint64_t key = cameraKey12(c);
            Cluster12* cl = nullptr;
            for (int i = 0; i < nClusters && !cl; ++i) if (clusters[i].key == key) cl = &clusters[i];
            if (!cl && nClusters < 48) {
                cl = &clusters[nClusters++];
                cl->key = key; cl->count = 0; cl->route = route; cl->fy = c.fy;
                std::memcpy(cl->rows, rows, sizeof(rows));
            }
            // The same camera with another scale (a narrower pass of it): the widest is the world's.
            else if (cl && c.fy < cl->fy) { cl->fy = c.fy; std::memcpy(cl->rows, rows, sizeof(rows)); }
            if (cl) ++cl->count;
        }
        if (!count) break;
    }
    // The view most of the submission is drawn with goes first: noteSceneRows keeps one sample a frame. One that only a stray buffer
    // carries, where a frame's own view lately had many, is not it.
    static double typical = 0, typicalAt = 0;
    typical *= std::exp(-(now - typicalAt) / 0.25);
    typicalAt = now;
    std::sort(clusters, clusters + nClusters, [](const Cluster12& x, const Cluster12& y) { return x.count > y.count; });
    int fed = 0;
    for (int i = 0; i < nClusters; ++i) {
        const Cluster12& cl = clusters[i];
        if (leftover12(cl.key, now)) { ++g_12leftover; continue; }
        if (cl.count > typical) typical = cl.count;
        if (cl.count * 8 < typical) { ++g_12minor; continue; }
        // One identity for all of them: the renderer hands out a new address for every write, where D3D11 had one buffer rewritten.
        std::memcpy(scene + fv::kClipFirstRow * 16, cl.rows, sizeof(cl.rows));
        noteSceneRows(&g_12ring, scene, sizeof(scene));
        ++fed;
    }
    if (fed == 0) noteRejected(now);
    g_12tail = head;
    report(now);
    report12(now);
    LeaveCriticalSection(&g_probeLock);
}

// ---- detours -----------------------------------------------------------------------------------------------------------------------------

// As with the D3D11 contexts: one detour per distinct function, each variant with its own way back to the original.
constexpr int kVar12 = 6;
D12MapFn g_12map[kVar12];
D12CbvFn g_12cbv[kVar12];
D12RootCbvFn g_12gfxCbv[kVar12], g_12cmpCbv[kVar12];
D12CopyFn g_12copy[kVar12];
D12ExecFn g_12exec[kVar12];
D12CreateDeviceFn g_12create = nullptr;

template <int V> HRESULT STDMETHODCALLTYPE hook12Map(ID3D12Resource* self, UINT sub, const D3D12_RANGE* read, void** out) {
    const HRESULT hr = g_12map[V](self, sub, read, out);
    if (SUCCEEDED(hr) && out && *out && sub == 0) {
        const D3D12_RESOURCE_DESC d = self->GetDesc();
        D3D12_HEAP_PROPERTIES hp{};
        if (d.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER && d.Width >= k12SceneBytes && SUCCEEDED(self->GetHeapProperties(&hp, nullptr)) &&
            hp.Type != D3D12_HEAP_TYPE_READBACK) {
            g_12maps.fetch_add(1, std::memory_order_relaxed);
            addRange12(self->GetGPUVirtualAddress(), d.Width, static_cast<const uint8_t*>(*out));
        }
    }
    return hr;
}
template <int V> void STDMETHODCALLTYPE hook12Cbv(ID3D12Device* self, const D3D12_CONSTANT_BUFFER_VIEW_DESC* d, D3D12_CPU_DESCRIPTOR_HANDLE h) {
    if (d && d->SizeInBytes >= k12SceneBytes) note12(d->BufferLocation, kRouteDescriptor);
    g_12cbv[V](self, d, h);
}
template <int V> void STDMETHODCALLTYPE hook12GfxCbv(ID3D12GraphicsCommandList* self, UINT i, D3D12_GPU_VIRTUAL_ADDRESS va) {
    note12(va, kRouteGraphics | (i & 0xFFu));
    g_12gfxCbv[V](self, i, va);
}
template <int V> void STDMETHODCALLTYPE hook12CmpCbv(ID3D12GraphicsCommandList* self, UINT i, D3D12_GPU_VIRTUAL_ADDRESS va) {
    note12(va, kRouteCompute | (i & 0xFFu));
    g_12cmpCbv[V](self, i, va);
}
template <int V> void STDMETHODCALLTYPE hook12Copy(ID3D12GraphicsCommandList* self, ID3D12Resource* dst, UINT64 dstAt, ID3D12Resource* src,
                                                   UINT64 srcAt, UINT64 bytes) {
    if (dst && src && bytes >= k12SceneBytes) {
        const uint64_t from = src->GetGPUVirtualAddress() + srcAt, to = dst->GetGPUVirtualAddress() + dstAt;
        AcquireSRWLockExclusive(&g_12rangeLock);
        const Range12* r = rangeOf12(from);
        if (r && from - r->va + bytes <= r->size) {
            g_12alias[g_12aliasNext++ % kAlias12] = Alias12{to, bytes, r->cpu + (from - r->va), nowSeconds()};
            g_12copies.fetch_add(1, std::memory_order_relaxed);
        }
        ReleaseSRWLockExclusive(&g_12rangeLock);
    }
    g_12copy[V](self, dst, dstAt, src, srcAt, bytes);
}
template <int V> void STDMETHODCALLTYPE hook12Exec(ID3D12CommandQueue* self, UINT n, ID3D12CommandList* const* lists) {
    {
        Spent spent;
        g_12execs.fetch_add(1, std::memory_order_relaxed);
        drain12();
    }
    g_12exec[V](self, n, lists);
}

#define FV_TABLE12(name, fn) void* const name[kVar12] = {reinterpret_cast<void*>(&fn<0>), reinterpret_cast<void*>(&fn<1>), \
    reinterpret_cast<void*>(&fn<2>), reinterpret_cast<void*>(&fn<3>), reinterpret_cast<void*>(&fn<4>), reinterpret_cast<void*>(&fn<5>)}
FV_TABLE12(t12Map, hook12Map);
FV_TABLE12(t12Cbv, hook12Cbv);
FV_TABLE12(t12GfxCbv, hook12GfxCbv);
FV_TABLE12(t12CmpCbv, hook12CmpCbv);
FV_TABLE12(t12Copy, hook12Copy);
FV_TABLE12(t12Exec, hook12Exec);

// Detours target with the next free variant of one method (each method counts its own).
template <class Fn> void detour12(void* target, void* const* hooks, Fn* originals, int& used, const char* what, const char* kind) {
    for (void* t : g_targets) if (t == target) return;
    if (used >= kVar12) { logLine("d3d12: %s %s: more variants than expected; this one is not watched", kind, what); return; }
    if (detour(target, hooks[used], reinterpret_cast<void**>(&originals[used]), what, kind)) ++used;
}
int g_12used[6] = {};

void detourList12(ID3D12GraphicsCommandList* list, const char* kind) {
    void** vt = *reinterpret_cast<void***>(list);
    detour12(vt[k12GraphicsRootCbv], t12GfxCbv, g_12gfxCbv, g_12used[2], "SetGraphicsRootConstantBufferView", kind);
    detour12(vt[k12ComputeRootCbv], t12CmpCbv, g_12cmpCbv, g_12used[3], "SetComputeRootConstantBufferView", kind);
    detour12(vt[k12CopyRegion], t12Copy, g_12copy, g_12used[4], "CopyBufferRegion", kind);
}

// A fresh device, before its maker has used it: small throwaway objects on it name the runtime's code for each method.
void detourDevice12(ID3D12Device* dev) {
    EnterCriticalSection(&g_hookLock);
    void** vt = *reinterpret_cast<void***>(dev);
    detour12(vt[k12Cbv], t12Cbv, g_12cbv, g_12used[1], "CreateConstantBufferView", "d3d12 device");
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = 256;
    rd.Height = rd.DepthOrArraySize = rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ID3D12Resource* res = nullptr;
    if (SUCCEEDED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&res)))) {
        detour12((*reinterpret_cast<void***>(res))[k12Map], t12Map, g_12map, g_12used[0], "Map", "d3d12 resource");
        res->Release();
    }
    const D3D12_COMMAND_LIST_TYPE types[3] = {D3D12_COMMAND_LIST_TYPE_DIRECT, D3D12_COMMAND_LIST_TYPE_COMPUTE, D3D12_COMMAND_LIST_TYPE_COPY};
    const char* names[3] = {"d3d12 direct", "d3d12 compute", "d3d12 copy"};
    for (int i = 0; i < 3; ++i) {
        ID3D12CommandAllocator* alloc = nullptr;
        ID3D12GraphicsCommandList* list = nullptr;
        if (SUCCEEDED(dev->CreateCommandAllocator(types[i], IID_PPV_ARGS(&alloc))) &&
            SUCCEEDED(dev->CreateCommandList(0, types[i], alloc, nullptr, IID_PPV_ARGS(&list)))) {
            detourList12(list, names[i]);
            // The runtime may give a list another function table once it has been closed and reset.
            if (SUCCEEDED(list->Close()) && SUCCEEDED(alloc->Reset()) && SUCCEEDED(list->Reset(alloc, nullptr))) {
                detourList12(list, names[i]);
                list->Close();
            }
        }
        if (list) list->Release();
        if (alloc) alloc->Release();
        D3D12_COMMAND_QUEUE_DESC qd{};
        qd.Type = types[i];
        ID3D12CommandQueue* queue = nullptr;
        if (i < 2 && SUCCEEDED(dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue)))) {
            detour12((*reinterpret_cast<void***>(queue))[k12Exec], t12Exec, g_12exec, g_12used[5], "ExecuteCommandLists", names[i]);
            queue->Release();
        }
    }
    g_12active.store(true);
    LeaveCriticalSection(&g_hookLock);
}

HRESULT WINAPI hook12CreateDevice(IUnknown* adapter, D3D_FEATURE_LEVEL level, REFIID iid, void** out) {
    const HRESULT hr = g_12create(adapter, level, iid, out);
    if (SUCCEEDED(hr) && out && *out) {                       // (a null `out` only asks whether a device could be made)
        ID3D12Device* dev = nullptr;
        if (SUCCEEDED(static_cast<IUnknown*>(*out)->QueryInterface(IID_PPV_ARGS(&dev))) && dev) {
            logLine("d3d12: a device was made (feature level 0x%X)", static_cast<unsigned>(level));
            detourDevice12(dev);
            dev->Release();
        }
    }
    return hr;
}

// ---- start-up ------------------------------------------------------------------------------------------------------------------------------

bool fileExists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// Is edup-next going to draw this session with D3D12? Asked as the process starts: it writes its .failed marker for itself later on.
bool edupNextWillRun() {
    return fileExists(g_dir + L"\\XINPUT9_1_0.dll") && fileExists(g_dir + L"\\edup-next-dxil") && !fileExists(g_dir + L"\\edup-next.disable") &&
           !fileExists(g_dir + L"\\edup-next.backend12.failed");
}
bool g_nextRuns = false;

DWORD WINAPI start12(LPVOID) {
    HMODULE pinned = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&start12), &pinned);
    ensureInit();
    // Passes of one frame come within it; a view narrowing because a panel is looked at must not be refused for 2 s (live 2026-12-27).
    g_widestKeep = 0.1;
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    HMODULE m = LoadLibraryW((std::wstring(sys) + L"\\d3d12.dll").c_str());
    void* create = m ? reinterpret_cast<void*>(GetProcAddress(m, "D3D12CreateDevice")) : nullptr;
    const MH_STATUS init = MH_Initialize();
    if (!create || (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED)) { logLine("d3d12: could not start (no D3D12CreateDevice, or MinHook)"); return 0; }
    EnterCriticalSection(&g_hookLock);
    detour(create, reinterpret_cast<void*>(&hook12CreateDevice), reinterpret_cast<void**>(&g_12create), "D3D12CreateDevice", "d3d12.dll");
    LeaveCriticalSection(&g_hookLock);
    logLine("d3d12: edup-next draws this session; waiting for its device");
    for (int i = 0; i < 30; ++i) {                            // five minutes of saying what is missing, while nothing is found
        Sleep(10000);
        EnterCriticalSection(&g_probeLock);
        const bool found = g_12totalCameras != 0;
        LeaveCriticalSection(&g_probeLock);
        if (found) break;
        logLine("d3d12: no camera yet after %d s (device seen: %s, submissions in this window: %llu)", (i + 1) * 10, g_12active.load() ? "yes" : "NO",
                static_cast<unsigned long long>(g_12execs.load()));
    }
    return 0;
}
