// Flight Vector exporter: a d3d11 proxy that sits in a chain (ED-UP -> this -> EDHM or the system d3d11.dll),
// reads the data the game hands to D3D11, and publishes the same EIV1 frame (version 2) ED-UP's patched exporter did, so the EDMC
// plugin draws the arrow, its colours and the hologram lock from it with no ED-UP code at all:
//   * the camera and the velocity from the scene constants' rows 270..275 (fv::readCamera, fv::Velocity: row 275's eye over 0.5 s);
//   * the ship's rotation from the instance pool (fv::pickShip: the quaternion the ship's rigid parts near the eye share).
// It changes nothing the game draws. [publish] enabled = 0 in flight_vector.ini makes it a pure probe again.
//
// LOADING. ED-UP's advanced.real_dll names this file (d3d11_flightvector.dll); ED-UP loads it after its own start-up and takes
// D3D11CreateDevice / D3D11CreateDeviceAndSwapChain from it, every other export from the system d3d11.dll (d3d11_proxy.cpp
// resolveProcsChained). Those two calls forward to flight_vector.ini's [chain] next_dll (EDHM's renamed d3d11_edhm.dll here), or to
// the system d3d11.dll when it is empty. Without ED-UP it can be the game's d3d11.dll itself; then the game takes those two exports
// from it and nothing else (the probe build exports only those two).
//
// WHAT IT WATCHES (MinHook detours on the system d3d11.dll's own code for Map, Unmap, UpdateSubresource, CopyResource and
// CopySubresourceRegion, found through throwaway devices; see installSystemHooks for why not the chain's context). It calls the original
// every time, changes no argument and no result, and reads only:
//   * constant buffers big enough to hold rows 270..275: at Unmap or UpdateSubresource, the 96 bytes of those rows (fv_core.h);
//   * the instance pool (a dynamic structured buffer of 336-byte records): at Unmap, the records nearest the camera's eye, to find
//     the ship's own parts and so its rotation.
// Reads go through SEH guards. All of it is logged under flight_vector_logs beside this DLL.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <d3d12.h>
#include <smmintrin.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "fv_core.h"
#include "third_party/minhook/include/MinHook.h"

#ifdef _MSC_VER
#define FV_TRY __try
#define FV_EXCEPT __except (EXCEPTION_EXECUTE_HANDLER)
#else   // the mingw syntax check has no SEH; the MSVC build is the one that runs
#define FV_TRY if (true)
#define FV_EXCEPT else
#endif

namespace {

HMODULE g_self = nullptr;
std::wstring g_dir;

// ---- log --------------------------------------------------------------------------------------------------------------------------

CRITICAL_SECTION g_logLock;
FILE* g_log = nullptr;

void logLine(const char* fmt, ...) {
    if (!g_log) return;
    char buf[2048];
    SYSTEMTIME st;
    GetLocalTime(&st);
    int n = std::snprintf(buf, sizeof(buf), "[%02u:%02u:%02u.%03u] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf + n, sizeof(buf) - n, fmt, ap);
    va_end(ap);
    EnterCriticalSection(&g_logLock);
    std::fputs(buf, g_log);
    std::fputc('\n', g_log);
    std::fflush(g_log);
    LeaveCriticalSection(&g_logLock);
}

#ifndef FV_VERSION
#define FV_VERSION "0.2.2-test"
#endif

// Keep the newest `keep` files matching pattern in dir (by name: they start with a timestamp), delete the rest.
void pruneLogs(const std::wstring& dir, const wchar_t* pattern, size_t keep) {
    std::vector<std::wstring> names;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\" + pattern).c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) names.push_back(fd.cFileName);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (names.size() <= keep) return;
    std::sort(names.begin(), names.end());
    for (size_t i = 0; i + keep < names.size(); ++i) DeleteFileW((dir + L"\\" + names[i]).c_str());
}

void openLog() {
    const std::wstring dir = g_dir + L"\\flight_vector_logs";
    CreateDirectoryW(dir.c_str(), nullptr);
    pruneLogs(dir, L"fv_2*.log", 9);          // this session's makes ten
    pruneLogs(dir, L"fv_trace_*.csv", 2);
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t path[MAX_PATH];
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\fv_%04u%02u%02u_%02u%02u%02u_%lu.log", dir.c_str(), st.wYear, st.wMonth, st.wDay,
                 st.wHour, st.wMinute, st.wSecond, GetCurrentProcessId());
    g_log = _wfopen(path, L"wb");
}

// The flight trace (flight_vector_logs\fv_trace_*.csv): one row per published camera sample ("C") and per accepted pool frame ("P")
// while flying faster than 30 m/s, up to 30000 rows a session, for working out offline what the camera does against the ship.
FILE* g_trace = nullptr;
uint64_t g_traceRows = 0;
void openTrace() {
    const std::wstring dir = g_dir + L"\\flight_vector_logs";
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t path[MAX_PATH];
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\fv_trace_%04u%02u%02u_%02u%02u%02u_%lu.csv", dir.c_str(), st.wYear, st.wMonth, st.wDay,
                 st.wHour, st.wMinute, st.wSecond, GetCurrentProcessId());
    g_trace = _wfopen(path, L"wb");
    if (g_trace)
        std::fputs("kind,t,fx,fy,fz,ux,uy,uz,qx,qy,qz,qw,members,nearest,pick,swing,speed,pool_age_ms,"
                                    "vx,vy,vz,pro_u,pro_v,ret_u,ret_v,view_x,view_y,view_z,ship_x,ship_y,ship_z,"
                                    "cam_fx,cam_fy,cam_cx,cam_cy,step_mps,sample_fy,eye_x,eye_y,eye_z\n", g_trace);
}

double nowSeconds() {
    static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) / static_cast<double>(freq.QuadPart);
}

// ---- config and the next module ---------------------------------------------------------------------------------------------------

struct Config {
    std::wstring nextDll;
    std::wstring mapping;             // [publish] mapping: another name for the shared frame (tests)
    bool publish = true;              // [publish] enabled: write the EIV1 frame the EDMC plugin reads
    bool useCentre = false;           // [probe] use_turning_centre: 1 = velocity from the fitted centre (experimental); 0 = the eye's own motion
    double scanSeconds = 2.0;
    float maxDistance = 40.0f;        // [probe] max_distance: how far from the eye the ship's parts are looked for
    double maxSwing = 30.0;           // [probe] max_swing: a group that puts the camera further than this from its usual place is not the ship
    double maxSwingStep = 3.0;        // [probe] max_swing_step: a group that moves the camera's swing more than this in a frame is not taken
    bool trace = false;               // [probe] trace: write fv_trace_*.csv (a per-frame record for troubleshooting; off by default)
    bool cameraAsShip = true;         // [probe] camera_as_ship: the cockpit camera's own axes stand in for the ship's rotation
    bool clipRows = true;             // [probe] camera_rows: clip (rows 269..274, build 337337's clip matrix) or axes (rows 274..278, the old reader)
    double fovDeg = 0.0;              // [probe] fov: the cockpit's vertical field of view in degrees; 0 = read Elite's Settings.xml <FOV>
    const char* fovFrom = "none";
} g_cfg;
float g_expectFy = 0.0f;              // 1 / tan(fov / 2) for the cockpit camera; 0 when no FOV is known
uint64_t g_fovRejected = 0, g_fovUnknown = 0;   // per 5 s: draws refused for another view's scale; accepted with no scale of their own
// The vertical scales the camera rows carried in the last 5 s (0 = none), for telling the cockpit's from the reflection passes'.
struct FyBin { float fy; uint64_t n; };
FyBin g_fyBins[8] = {};
void noteFyScale(float fy) {
    const float key = std::round(fy * 100.0f) / 100.0f;
    for (FyBin& b : g_fyBins) if (b.n && b.fy == key) { ++b.n; return; }
    for (FyBin& b : g_fyBins) if (!b.n) { b.fy = key; b.n = 1; return; }
}

// Elite's own FOV setting: %LOCALAPPDATA%\Frontier Developments\Elite Dangerous\Options\Graphics\Settings.xml, <FOV>67.000000</FOV>.
double readEliteFov() {
    wchar_t base[MAX_PATH] = {};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH)) return 0.0;
    const std::wstring path = std::wstring(base) + L"\\Frontier Developments\\Elite Dangerous\\Options\\Graphics\\Settings.xml";
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return 0.0;
    char buf[16384] = {};
    const size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    const char* p = std::strstr(buf, "<FOV>");
    return p ? std::atof(p + 5) : 0.0;
}

using CreateDeviceFn = decltype(&D3D11CreateDevice);
using CreateDeviceAndSwapChainFn = decltype(&D3D11CreateDeviceAndSwapChain);
CreateDeviceFn g_nextCreateDevice = nullptr;
CreateDeviceAndSwapChainFn g_nextCreateDeviceAndSwapChain = nullptr;

void readConfig() {
    const std::wstring ini = g_dir + L"\\flight_vector.ini";
    wchar_t v[MAX_PATH] = {};
    GetPrivateProfileStringW(L"chain", L"next_dll", L"", v, MAX_PATH, ini.c_str());
    g_cfg.nextDll = v;
    GetPrivateProfileStringW(L"publish", L"mapping", L"Local\\ED_InertialVector_SHM", v, MAX_PATH, ini.c_str());
    g_cfg.mapping = v;
    g_cfg.publish = GetPrivateProfileIntW(L"publish", L"enabled", 1, ini.c_str()) != 0;
#ifdef FV_STANDALONE_PAYLOAD
    g_cfg.useCentre = GetPrivateProfileIntW(L"probe", L"use_turning_centre", 1, ini.c_str()) != 0;
#else
    g_cfg.useCentre = GetPrivateProfileIntW(L"probe", L"use_turning_centre", 1, ini.c_str()) != 0;
#endif
    GetPrivateProfileStringW(L"probe", L"scan_seconds", L"2", v, MAX_PATH, ini.c_str());
    g_cfg.scanSeconds = _wtof(v) > 0.2 ? _wtof(v) : 2.0;
    GetPrivateProfileStringW(L"probe", L"max_distance", L"40", v, MAX_PATH, ini.c_str());
    g_cfg.maxDistance = _wtof(v) > 0.1 ? static_cast<float>(_wtof(v)) : 40.0f;
    GetPrivateProfileStringW(L"probe", L"max_swing", L"30", v, MAX_PATH, ini.c_str());
    g_cfg.maxSwing = _wtof(v) > 1.0 ? _wtof(v) : 30.0;
    GetPrivateProfileStringW(L"probe", L"max_swing_step", L"3", v, MAX_PATH, ini.c_str());
    g_cfg.maxSwingStep = _wtof(v) > 0.2 ? _wtof(v) : 3.0;
    g_cfg.trace = GetPrivateProfileIntW(L"probe", L"trace", 0, ini.c_str()) != 0;
    g_cfg.cameraAsShip = GetPrivateProfileIntW(L"probe", L"camera_as_ship", 1, ini.c_str()) != 0;
    GetPrivateProfileStringW(L"probe", L"camera_rows", L"clip", v, MAX_PATH, ini.c_str());
    g_cfg.clipRows = _wcsicmp(v, L"axes") != 0;
    GetPrivateProfileStringW(L"probe", L"fov", L"0", v, MAX_PATH, ini.c_str());
    g_cfg.fovDeg = _wtof(v);
    g_cfg.fovFrom = "flight_vector.ini";
    if (!(g_cfg.fovDeg > 10.0)) {
        g_cfg.fovDeg = readEliteFov();
        g_cfg.fovFrom = g_cfg.fovDeg > 10.0 ? "Elite Settings.xml" : "none";
    }
    g_expectFy = fv::fyFromFovDeg(g_cfg.fovDeg);
}

bool samePath(const std::wstring& a, const std::wstring& b) {
    wchar_t fa[MAX_PATH], fb[MAX_PATH];
    if (!GetFullPathNameW(a.c_str(), MAX_PATH, fa, nullptr) || !GetFullPathNameW(b.c_str(), MAX_PATH, fb, nullptr)) return false;
    return _wcsicmp(fa, fb) == 0;
}

void loadNext() {
    std::wstring path;
    if (!g_cfg.nextDll.empty()) {
        path = g_cfg.nextDll;
        if (path.find(L':') == std::wstring::npos && path.find(L'\\') == std::wstring::npos) path = g_dir + L"\\" + path;
    } else {
        wchar_t sys[MAX_PATH];
        GetSystemDirectoryW(sys, MAX_PATH);
        path = std::wstring(sys) + L"\\d3d11.dll";
    }
    wchar_t self[MAX_PATH] = {};
    GetModuleFileNameW(g_self, self, MAX_PATH);
    // Never ourselves, and never the game folder's d3d11.dll (ED-UP, which loaded us: the chain would loop).
    if (samePath(path, self) || samePath(path, g_dir + L"\\d3d11.dll")) {
        logLine("chain: next_dll %S would loop (it is this DLL or the game's d3d11.dll); using the system d3d11.dll", path.c_str());
        wchar_t sys[MAX_PATH];
        GetSystemDirectoryW(sys, MAX_PATH);
        path = std::wstring(sys) + L"\\d3d11.dll";
    }
    HMODULE next = LoadLibraryW(path.c_str());
    if (!next) {
        logLine("chain: could not load %S (error %lu); using the system d3d11.dll", path.c_str(), GetLastError());
        wchar_t sys[MAX_PATH];
        GetSystemDirectoryW(sys, MAX_PATH);
        path = std::wstring(sys) + L"\\d3d11.dll";
        next = LoadLibraryW(path.c_str());
    }
    if (next) {
        g_nextCreateDevice = reinterpret_cast<CreateDeviceFn>(GetProcAddress(next, "D3D11CreateDevice"));
        g_nextCreateDeviceAndSwapChain = reinterpret_cast<CreateDeviceAndSwapChainFn>(GetProcAddress(next, "D3D11CreateDeviceAndSwapChain"));
    }
    logLine("chain: next %S: CreateDevice=%s CreateDeviceAndSwapChain=%s", path.c_str(), g_nextCreateDevice ? "yes" : "NO",
            g_nextCreateDeviceAndSwapChain ? "yes" : "NO");
}

INIT_ONCE g_initOnce = INIT_ONCE_STATIC_INIT;
CRITICAL_SECTION g_probeLock;
CRITICAL_SECTION g_hookLock;

BOOL CALLBACK initOnce(PINIT_ONCE, PVOID, PVOID*) {
    InitializeCriticalSection(&g_logLock);
    InitializeCriticalSection(&g_probeLock);
    InitializeCriticalSection(&g_hookLock);
    readConfig();
    openLog();
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    logLine("Flight Vector %s started in %S (dir %S); publish=%s; ship parts looked for within %.1f m of the eye", FV_VERSION,
            exe, g_dir.c_str(), g_cfg.publish ? "on" : "off", g_cfg.maxDistance);
    if (g_cfg.clipRows)
        logLine("camera: clip matrix rows 269..274 (build 337337); a draw whose aspect is not the window's (over 3%% off) is not the cockpit "
                "camera; Elite's FOV setting %.2f deg (%s) is logged for comparison only", g_cfg.fovDeg, g_cfg.fovFrom);
    else
        logLine("camera: axes rows 274..278; field of view %.2f deg vertical from %s, scale %.4f; draws whose own scale differs by over 5%% "
                "are not the cockpit camera", g_cfg.fovDeg, g_cfg.fovFrom, g_expectFy);
    loadNext();
    return TRUE;
}
void ensureInit() { InitOnceExecuteOnce(&g_initOnce, initOnce, nullptr, nullptr); }

// ---- resource classes ----------------------------------------------------------------------------------------------------------------

enum class Kind : uint8_t { Other, Scene, Pool, Big };   // Big: any other buffer of 1 MB or more, logged only
struct ResInfo {
    Kind kind = Kind::Other;
    D3D11_BUFFER_DESC desc{};
};
SRWLOCK g_resLock = SRWLOCK_INIT;
std::unordered_map<const void*, ResInfo> g_res;
double g_resClearedAt = 0;

// The instance pool as the shaders read it: a shader-resource buffer the CPU writes (dynamic, or default and filled by copy),
// megabytes long (19,456 records of 320 bytes in ED-UP's notes, about 6 MB; its own copy of the pool is 6.5 MB), structured with a
// 320-byte stride or raw. Flown 2026-12-05, the first rule (any buffer a whole number of 320-byte records long) caught only
// 288,000-byte dynamic VERTEX buffers and CPU-read staging copies, so vertex, index, constant and staging buffers are now left out.
bool isPoolShaped(const D3D11_BUFFER_DESC& d) {
    if (d.Usage == D3D11_USAGE_STAGING) return false;
    if (d.BindFlags & (D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_INDEX_BUFFER | D3D11_BIND_CONSTANT_BUFFER)) return false;
    if (!(d.BindFlags & D3D11_BIND_SHADER_RESOURCE)) return false;
    if (d.StructureByteStride == fv::kRecordBytes || d.StructureByteStride == fv::kPoolStride) return d.ByteWidth >= 64u * d.StructureByteStride;
    return d.StructureByteStride == 0 && d.ByteWidth >= (1u << 20);
}

ResInfo classify(ID3D11Resource* r) {
    {
        AcquireSRWLockShared(&g_resLock);
        auto it = g_res.find(r);
        if (it != g_res.end()) { ResInfo i = it->second; ReleaseSRWLockShared(&g_resLock); return i; }
        ReleaseSRWLockShared(&g_resLock);
    }
    ResInfo info;
    D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
    r->GetType(&dim);
    if (dim == D3D11_RESOURCE_DIMENSION_BUFFER) {
        static_cast<ID3D11Buffer*>(r)->GetDesc(&info.desc);
        const D3D11_BUFFER_DESC& d = info.desc;
        if (d.BindFlags & D3D11_BIND_CONSTANT_BUFFER) info.kind = Kind::Scene;
        // The scene camera block is also written by the CPU into a staging buffer (ED-UP's mapped read probe names it: 5360 bytes,
        // usage STAGING, write-combined), which is the authoritative source the constant buffer is copied from.
        else if (d.Usage == D3D11_USAGE_STAGING && (d.CPUAccessFlags & D3D11_CPU_ACCESS_WRITE) && d.ByteWidth >= 4096 &&
                 d.ByteWidth <= 8192)
            info.kind = Kind::Scene;
        else if (isPoolShaped(d)) info.kind = Kind::Pool;
        else if (d.ByteWidth >= (1u << 20)) info.kind = Kind::Big;
    }
    AcquireSRWLockExclusive(&g_resLock);
    const double now = nowSeconds();
    if (now - g_resClearedAt > 30.0) { g_res.clear(); g_resClearedAt = now; }   // pointers get reused; forget now and then
    g_res[r] = info;
    ReleaseSRWLockExclusive(&g_resLock);
    return info;
}

// ---- probe state (one lock for all of it) ----------------------------------------------------------------------------------------------

// Maps still open, per thread: a context is used by one thread at a time, and Map and its Unmap come on the same one, so no lock.
struct ActiveMap { ID3D11Resource* res; void* data; ResInfo info; };
constexpr int kActiveMax = 32;
thread_local ActiveMap t_active[kActiveMax];
thread_local int t_activeCount = 0;
// Pool maps are few (about one a frame) and may be unmapped on another thread than mapped them (flown 2026-12-05: 300 maps, 0
// unmaps found through the per-thread list), so they are kept in one locked list instead.
std::vector<ActiveMap> g_poolActive;
std::atomic<int> g_poolCount{0};

// Cheap counters for every hooked call (atomics: the hooks run on the render thread and the game's job threads at once).
enum Counter { cMapScene, cMapPool, cUnmapScene, cUnmapPool, cUpdateScene, cUpdatePool, cCopyPoolDst, cCopyPoolSrc, cRowsBad, cRowsGood,
               cAspectOther, cCalls, cCount };
std::atomic<uint64_t> g_counters[cCount];
std::atomic<int64_t> g_hookTicks{0};          // QPC ticks spent in our own code inside the hooks (not the originals)
std::atomic<int64_t> g_nextReportTick{0};

float g_wantAspect = 0;
double g_aspectAt = 0;
fv::Camera g_cam{};
bool g_haveCam = false;
double g_camAt = 0;
float g_lastRows[24] = {};
fv::EyeSpeed g_speed;

// Every constant buffer that passes the camera test is a candidate, and the one whose eye has moved most lately is the camera (a
// constant buffer that never moves holds a fixed eye, however it is shaped). Flown 2026-12-10: a fixed one was taken at 210 m/s.
struct CamCandidate {
    const void* buffer = nullptr;
    float eye[3] = {0, 0, 0};
    double moved = 0, at = 0;
};
CamCandidate g_camCands[8];

struct BufferStats {
    D3D11_BUFFER_DESC desc{};
    uint64_t maps[6] = {}, unmaps = 0, updates = 0, copyDst = 0, copySrc = 0, cameras = 0, matched = 0;
    float lastAspect = 0;
};
std::unordered_map<const void*, BufferStats> g_stats;

// The ship's rotation, tracked from the pool (fv::pickShip): the indices of its group's records, re-read every pool write; a full scan
// (rate-limited) when they stop agreeing. Flown 2026-12-05: the pool's record order changes as the scene does.
struct ShipTrack {
    const void* buffer = nullptr;
    float lastQ[4] = {0, 0, 0, 1}, prevQ[4] = {0, 0, 0, 1};   // the last two accepted rotations, for predicting through gaps
    double prevAt = 0;
    bool havePrevQ = false;
    uint64_t held = 0;                 // pool writes where no group matched the expected rotation (the last one was carried on)
    fv::Snapshot cur{}, prev{};        // this pool frame's and the last one's: the ship's quaternion and the reference part's position
    bool havePrev = false;
    uint32_t refIndex = 0;             // the reference part (fv::OffsetChooser): the group's member nearest the eye when picked
    bool refValid = false;
    uint32_t idx[32];
    int count = 0;
    bool valid = false;
    uint32_t quat[2] = {0, 0};
    double at = 0, lastFull = 0;
    int members = 0;
    float nearest = 0;
    uint64_t fast = 0, full = 0, misses = 0, jumps = 0;
    double fullMs = 0;
    fv::Steadiness steady;            // the camera's forward in the ship's frame against the world, for the log
    double steadySince = 0;
} g_ship;
fv::NearRecord g_near[512];
fv::Velocity g_velocity;
fv::DirectionFilter g_dirFilter;     // a short low-pass on the velocity's direction (the eye's noise, not the ship's)
fv::VelocityHold g_velHold;          // repeats the last believable velocity through one bad frame, not through a real stop
uint64_t g_collapseFrames = 0;       // frames whose step-median said "stopped" while the position fit said the ship was moving
float g_prevEyePos[3] = {0, 0, 0};    // the sample before, for the raw step speed in the trace
double g_prevEyeAt = 0;
bool g_havePrevEye = false;
fv::OffsetChooser g_offset;
fv::CenterFit g_center;
// Recent eye positions, to know whether the eye itself is nearly still when the turning-centre offset changes.
float g_paceEye[32][3] = {};
double g_paceAt[32] = {};
int g_paceHead = 0, g_paceCount = 0;
uint64_t g_centreHeld = 0;            // large offset changes refused because the eye was nearly still
fv::CameraInShip g_cis;               // the camera's learned place in the ship: picks the ship's group (fv::pickShipByCamera)
double g_cisMissSince = 0;
uint64_t g_predictedFrames = 0;
// The swing guard (noteSceneRows): the camera's axes in the ship's frame as last published, and what the guard did.
float g_lastSwayF[3] = {0, 0, 1}, g_lastSwayU[3] = {0, 1, 0};
double g_lastSwayAt = 0;
double g_prevCamAt = 0, g_camInterval = 0.0167;
fv::Group g_cands[16];                // the latest pool write's groups near the eye, chosen from at the camera's time
uint32_t g_candIdx[16][32];
int g_candCount[16] = {};
int g_nCands = 0;
bool g_needFull = true;               // the last camera sample chose no group: scan the whole pool at the next write
double g_candsAt = 0;
uint64_t g_heldFrames = 0;
uint64_t g_guardSwing = 0, g_guardStep = 0, g_guardReplaced = 0, g_traceLines = 0;
double g_maxSwingSeen = 0;
double g_traceSecond = 0;
int g_traceThisSecond = 0;
// Detail lines for odd moments (a refused rotation, a group change): at most 10 a second and 4000 a session.
bool traceOk(double now) {
    if (g_traceLines >= 4000) return false;
    if (now - g_traceSecond >= 1.0) { g_traceSecond = now; g_traceThisSecond = 0; }
    if (g_traceThisSecond >= 10) return false;
    ++g_traceThisSecond;
    ++g_traceLines;
    return true;
}
// The world camera only: the game also writes the same camera with the cockpit pass's projection (ED-UP's notes: near 0.025 -> 0.0675,
// x and y scaled 1.23, the same aspect), several times a frame. Flown 2026-12-05 the two alternating shook the hologram lock, so only
// samples with the smallest near term seen lately count, and one a frame (a new eye, or 20 ms since the last).
float g_mainNear = 0;
double g_mainNearAt = 0, g_lastPubAt = 0;
float g_lastPubEye[3] = {0, 0, 0};
fv::EyeTrack g_eyeTrack;
fv::TravelViews g_views;
double g_widestKeep = 2.0;             // seconds the widest view shape seen rules out narrower ones (the D3D12 reader sets it shorter)
fv::OrientLock g_orientLock;
uint64_t g_otherNear = 0, g_sameFrame = 0;
// Per-reason rejection counts for the periodic log (0.2.1-test), so a dropout says which check dropped the samples.
uint64_t g_rejRead = 0;        // rows unreadable or not a camera
uint64_t g_rejAspect = 0;      // not the window's aspect / field of view
uint64_t g_rejNarrow = 0;      // narrower cockpit pass
uint64_t g_rejBuffer = 0;      // another buffer's camera moved more
uint64_t g_rejEye = 0;         // eye not continuous with the followed camera and no candidate run ready yet
uint64_t g_rejShiftWait = 0;   // candidate run waiting to see whether it is an origin shift
uint64_t g_rejStationary = 0;  // candidate run sits still while the ship was moving
uint64_t g_rejPreferred = 0;   // another ready candidate run continues the flight better
uint64_t g_rejBadTime = 0;     // sample not newer than the last accepted one
uint64_t g_rejOrient = 0;      // orientation lock refused it
uint64_t g_rejTravel = 0;      // a view that travels less than another
uint64_t g_keepalives = 0;
double g_longestSilence = 0;           // between two published camera frames, since the last report

// The shared frame (Local\ED_InertialVector_SHM, 4 KB, the EDMC plugin's telemetry.py reads it).
HANDLE g_mapping = nullptr;
fv::Frame* g_view = nullptr;
uint32_t g_stable = 0;
uint64_t g_frameNo = 0, g_published = 0;
bool g_mapTried = false;

void openShared() {
    if (g_mapTried) return;
    g_mapTried = true;
    g_mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 4096, g_cfg.mapping.c_str());
    const bool existed = g_mapping && GetLastError() == ERROR_ALREADY_EXISTS;
    if (g_mapping) g_view = static_cast<fv::Frame*>(MapViewOfFile(g_mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(fv::Frame)));
    if (g_view) g_stable = existed ? (g_view->sequence + 2u) & ~1u : 0u;
    logLine("publish: %s %S (%s)", g_view ? "writing to" : "COULD NOT open", g_cfg.mapping.c_str(),
            existed ? "it existed already: if ED-UP's own exporter still publishes, turn its diag.inertial_vector_telemetry off" : "created");
}

fv::Frame g_lastFrame{};
bool g_haveFrame = false;
double g_lastKeepAt = 0;

void publish(const fv::Frame& f) {
    if (!g_view) return;
    const uint32_t next = g_stable + 2u;
    InterlockedExchange(reinterpret_cast<volatile LONG*>(&g_view->sequence), static_cast<LONG>(next - 1u));
    uint8_t* d = reinterpret_cast<uint8_t*>(g_view);
    const uint8_t* src = reinterpret_cast<const uint8_t*>(&f);
    std::memcpy(d, src, offsetof(fv::Frame, sequence));
    std::memcpy(d + offsetof(fv::Frame, frame), src + offsetof(fv::Frame, frame), sizeof(fv::Frame) - offsetof(fv::Frame, frame));
    InterlockedExchange(reinterpret_cast<volatile LONG*>(&g_view->sequence), static_cast<LONG>(next));
    g_stable = next;
    g_lastFrame = f;
    g_haveFrame = true;
    ++g_published;
}

// The plugin hides when nothing new arrives for 0.5 s. A rejected camera used to publish nothing for that long (flight
// 2026-12-13: no-frame gaps of 40 ticks, and some of about a second). Repeat the last frame often enough to stay inside
// that window, and stop after 2 s so a real loss of the camera still hides the indicator.
void noteRejected(double now) {
    if (!g_haveFrame || g_lastPubAt <= 0 || now - g_lastPubAt < 0.25 || now - g_lastPubAt > 2.0) return;
    if (g_lastKeepAt > 0 && now - g_lastKeepAt < 0.15) return;
    fv::Frame f = g_lastFrame;
    f.frame = ++g_frameNo;
    f.timestampUs = GetTickCount64() * 1000ull;
    publish(f);
    g_lastKeepAt = now;
    ++g_keepalives;
}

double g_lastReport = 0;
uint64_t g_scans = 0, g_scannedRecords = 0, g_faults = 0, g_sceneSamples = 0, g_sceneRejected = 0, g_dupes = 0;

// This process's largest visible window: the game's, whatever its class or title.
BOOL CALLBACK ownWindow(HWND w, LPARAM out) {
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    RECT rc, best;
    HWND& have = *reinterpret_cast<HWND*>(out);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(w) || !GetClientRect(w, &rc)) return TRUE;
    if (!have || (GetClientRect(have, &best) && static_cast<int64_t>(rc.right) * rc.bottom > static_cast<int64_t>(best.right) * best.bottom)) have = w;
    return TRUE;
}

void refreshAspect(double now) {
    if (now - g_aspectAt < 2.0) return;
    g_aspectAt = now;
    HWND w = FindWindowW(L"FrontierDevelopmentsAppWinClass", nullptr);
    if (!w) w = FindWindowW(nullptr, L"Elite - Dangerous (CLIENT)");
    DWORD pid = 0;
    if (w) GetWindowThreadProcessId(w, &pid);
    if (pid != GetCurrentProcessId()) { w = nullptr; EnumWindows(ownWindow, reinterpret_cast<LPARAM>(&w)); }
    RECT rc;
    if (w && GetClientRect(w, &rc) && rc.right > 0 && rc.bottom > 0)
        g_wantAspect = static_cast<float>(rc.right) / static_cast<float>(rc.bottom);
}

void report(double now) {
    if (now - g_lastReport < 5.0) return;
    const double span = g_lastReport > 0 ? now - g_lastReport : 5.0;
    g_lastReport = now;
    uint64_t c[cCount];
    for (int i = 0; i < cCount; ++i) c[i] = g_counters[i].exchange(0, std::memory_order_relaxed);
    static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    const double hookMs = static_cast<double>(g_hookTicks.exchange(0, std::memory_order_relaxed)) * 1000.0 / static_cast<double>(freq.QuadPart);
    logLine("5s: hooked calls=%llu, our own time in them %.1f ms (%.2f %% of the %.1f s); scene-sized constant buffers: maps=%llu unmaps=%llu "
            "updates=%llu rows[camera,not]=%llu,%llu other-aspect=%llu; pool-shaped buffers: maps=%llu unmaps=%llu updates=%llu copies[dst,src]=%llu,%llu",
            static_cast<unsigned long long>(c[cCalls]), hookMs, hookMs / (span * 10.0), span, static_cast<unsigned long long>(c[cMapScene]),
            static_cast<unsigned long long>(c[cUnmapScene]), static_cast<unsigned long long>(c[cUpdateScene]), static_cast<unsigned long long>(c[cRowsGood]),
            static_cast<unsigned long long>(c[cRowsBad]), static_cast<unsigned long long>(c[cAspectOther]), static_cast<unsigned long long>(c[cMapPool]),
            static_cast<unsigned long long>(c[cUnmapPool]), static_cast<unsigned long long>(c[cUpdatePool]), static_cast<unsigned long long>(c[cCopyPoolDst]),
            static_cast<unsigned long long>(c[cCopyPoolSrc]));
    logLine("5s: scene samples=%llu rejected=%llu duplicates=%llu window-aspect=%.3f camera-only speed=%.2f m/s over %.2f s steps=%llu jumps=%llu "
            "eye=(%.2f,%.2f,%.2f) faults=%llu", static_cast<unsigned long long>(g_sceneSamples), static_cast<unsigned long long>(g_sceneRejected),
            static_cast<unsigned long long>(g_dupes), g_wantAspect, g_speed.speed(), g_speed.seconds, static_cast<unsigned long long>(g_speed.steps),
            static_cast<unsigned long long>(g_speed.jumps), g_haveCam ? g_cam.eye[0] : 0.f, g_haveCam ? g_cam.eye[1] : 0.f,
            g_haveCam ? g_cam.eye[2] : 0.f, static_cast<unsigned long long>(g_faults));
    logLine("5s: velocity step-median read as stopped while the ship was moving: %llu frames (published from the position fit, so the "
            "indicator stayed up); held the last good velocity through a glitch: %llu frames",
            static_cast<unsigned long long>(g_collapseFrames), static_cast<unsigned long long>(g_velHold.held));
    logLine("5s: camera reacquire: eye-switches=%llu origin-shifts=%llu longest-silence=%.0f ms orient-switches=%llu keepalive-frames=%llu (a keepalive repeats the last frame so a "
            "short gap does not look like a dead feed)",
            static_cast<unsigned long long>(g_eyeTrack.switches), static_cast<unsigned long long>(g_eyeTrack.shifts), g_longestSilence * 1000.0, static_cast<unsigned long long>(g_orientLock.switches),
            static_cast<unsigned long long>(g_keepalives));
    g_collapseFrames = 0;
    g_velHold.held = 0;
    g_eyeTrack.switches = g_eyeTrack.shifts = 0;
    g_longestSilence = 0;
    g_orientLock.switches = 0;
    g_keepalives = 0;
    for (auto& kv : g_stats) {
        BufferStats& b = kv.second;
        const uint64_t mapsTotal = b.maps[0] + b.maps[1] + b.maps[2] + b.maps[3] + b.maps[4] + b.maps[5];
        if (!mapsTotal && !b.updates && !b.copyDst && !b.copySrc) continue;
        logLine("  buffer %p bytes=%u usage=%u bind=0x%X cpu=0x%X misc=0x%X stride=%u: maps[r,w,rw,discard,nooverwrite]=%llu,%llu,%llu,%llu,%llu "
                "unmaps=%llu updates=%llu copy[dst,src]=%llu,%llu cameras=%llu aspect-matched=%llu last-aspect=%.3f", kv.first, b.desc.ByteWidth,
                b.desc.Usage, b.desc.BindFlags, b.desc.CPUAccessFlags, b.desc.MiscFlags, b.desc.StructureByteStride,
                static_cast<unsigned long long>(b.maps[1]), static_cast<unsigned long long>(b.maps[2]), static_cast<unsigned long long>(b.maps[3]),
                static_cast<unsigned long long>(b.maps[4]), static_cast<unsigned long long>(b.maps[5]), static_cast<unsigned long long>(b.unmaps),
                static_cast<unsigned long long>(b.updates), static_cast<unsigned long long>(b.copyDst), static_cast<unsigned long long>(b.copySrc),
                static_cast<unsigned long long>(b.cameras), static_cast<unsigned long long>(b.matched), b.lastAspect);
        b = BufferStats{b.desc};
    }
    float q[4];
    fv::unpackQuat(g_ship.quat, q);
    logLine("  ship rotation: %s quat=(%.4f,%.4f,%.4f,%.4f) members=%d nearest=%.2f m tracked=%d reads[fast,full-scans,misses,jumps]=%llu,%llu,%llu,%llu "
            "full-scan-ms=%.2f; camera-in-ship max-deg=%.2f (other convention %.2f) while the world turned %.2f deg over %llu samples: %s; published=%llu",
            g_ship.valid ? "found" : "NONE", q[0], q[1], q[2], q[3], g_ship.members, g_ship.nearest, g_ship.count,
            static_cast<unsigned long long>(g_ship.fast), static_cast<unsigned long long>(g_ship.full), static_cast<unsigned long long>(g_ship.misses),
            static_cast<unsigned long long>(g_ship.jumps), g_ship.fullMs, g_ship.steady.maxUndo, g_ship.steady.maxApply, g_ship.steady.maxWorld,
            static_cast<unsigned long long>(g_ship.steady.samples), g_ship.steady.verdict(), static_cast<unsigned long long>(g_published));
    logLine("  camera: world-camera near=%.4f, cockpit-pass samples skipped=%llu, repeats in a frame skipped=%llu; pool frame by offset [latest,previous]=%llu,%llu",
            g_mainNear, static_cast<unsigned long long>(g_otherNear), static_cast<unsigned long long>(g_sameFrame),
            static_cast<unsigned long long>(g_offset.picks[0]), static_cast<unsigned long long>(g_offset.picks[1]));
    logLine("  turning centre (logged, %s): %s eye-from-centre[ship]=(%.2f,%.2f,%.2f) m fits=%llu rejected=%llu", g_cfg.useCentre ? "applied" : "not applied", g_center.haveR ? "known" : "not yet",
            g_center.r[0], g_center.r[1], g_center.r[2], static_cast<unsigned long long>(g_center.fits), static_cast<unsigned long long>(g_center.rejected));
    logLine("  centre fit reasons: few=%llu turn=%llu solve=%llu r=%llu accel=%llu locked=%d trustworthy=%d", static_cast<unsigned long long>(g_center.rejectedFew),
            static_cast<unsigned long long>(g_center.rejectedTurn), static_cast<unsigned long long>(g_center.rejectedSolve),
            static_cast<unsigned long long>(g_center.rejectedR), static_cast<unsigned long long>(g_center.rejectedAccel),
            g_center.locked ? 1 : 0, g_center.trustworthy() ? 1 : 0);
    g_center.fits = g_center.rejected = g_center.rejectedFew = g_center.rejectedTurn = g_center.rejectedSolve = g_center.rejectedR = 0;
    {
        char text[400];
        size_t used = 0;
        text[0] = 0;
        for (const FyBin& b : g_fyBins) {
            if (!b.n || used + 1 >= sizeof(text)) continue;
            const int w = std::snprintf(text + used, sizeof(text) - used, " %.2f(%.0fdeg)x%llu", b.fy,
                                        b.fy > 0 ? 2.0 * std::atan(1.0 / b.fy) * 57.29577951308232 : 0.0, static_cast<unsigned long long>(b.n));
            if (w > 0) used += static_cast<size_t>(w);
        }
        if (g_cfg.clipRows)
            logLine("  view shape: refused (not the window's aspect)=%llu, refused (narrower cockpit pass)=%llu; vertical scales seen:%s",
                    static_cast<unsigned long long>(g_fovRejected), static_cast<unsigned long long>(g_fovUnknown), text);
        else
            logLine("  field of view: refused (another view's scale)=%llu, accepted with no scale of their own=%llu; scales seen:%s",
                    static_cast<unsigned long long>(g_fovRejected), static_cast<unsigned long long>(g_fovUnknown), text);
        g_fovRejected = g_fovUnknown = 0;
        for (FyBin& b : g_fyBins) b = FyBin{};
    }
    logLine("  camera rejections by reason: unreadable=%llu aspect/FOV=%llu narrower cockpit pass=%llu other buffer=%llu "
            "eye jump/re-acquire run=%llu origin-shift wait=%llu stationary view=%llu other run preferred=%llu bad time=%llu "
            "orientation=%llu less-travelled view=%llu; identical rows dropped=%llu",
            static_cast<unsigned long long>(g_rejRead), static_cast<unsigned long long>(g_rejAspect), static_cast<unsigned long long>(g_rejNarrow),
            static_cast<unsigned long long>(g_rejBuffer), static_cast<unsigned long long>(g_rejEye), static_cast<unsigned long long>(g_rejShiftWait),
            static_cast<unsigned long long>(g_rejStationary), static_cast<unsigned long long>(g_rejPreferred), static_cast<unsigned long long>(g_rejBadTime),
            static_cast<unsigned long long>(g_rejOrient), static_cast<unsigned long long>(g_rejTravel), static_cast<unsigned long long>(g_dupes));
    g_rejRead = g_rejAspect = g_rejNarrow = g_rejBuffer = g_rejEye = g_rejShiftWait = 0;
    g_rejStationary = g_rejPreferred = g_rejBadTime = g_rejOrient = g_rejTravel = 0;
    g_otherNear = g_sameFrame = 0;
    g_offset.picks[0] = g_offset.picks[1] = 0;
    logLine("  camera's place in the ship: %s fwd=(%.3f,%.3f,%.3f) up=(%.3f,%.3f,%.3f)", g_cis.have ? "learned" : "not yet",
            g_cis.fwd[0], g_cis.fwd[1], g_cis.fwd[2], g_cis.up[0], g_cis.up[1], g_cis.up[2]);
    logLine("  through gaps: frames published with the predicted rotation=%llu, with the held swing (pool not yet written for the frame)=%llu, "
            "pool writes with no matching group=%llu; camera frame interval=%.1f ms",
            static_cast<unsigned long long>(g_predictedFrames), static_cast<unsigned long long>(g_heldFrames),
            static_cast<unsigned long long>(g_ship.held), g_camInterval * 1000.0);
    g_heldFrames = 0;
    logLine("  swing: largest published=%.1f deg; camera samples where no group kept the recent swing within %.1f deg (held instead)=%llu; "
            "detail lines so far=%llu", g_maxSwingSeen, g_cfg.maxSwingStep, static_cast<unsigned long long>(g_guardStep),
            static_cast<unsigned long long>(g_traceLines));
    g_maxSwingSeen = 0;
    g_guardSwing = g_guardStep = g_guardReplaced = 0;
    g_predictedFrames = 0;
    g_ship.held = 0;
    g_ship.fast = g_ship.full = g_ship.misses = g_ship.jumps = 0;
    g_published = 0;
    if (now - g_ship.steadySince > 20.0) { g_ship.steady.reset(); g_ship.steadySince = now; }   // a fresh 20 s verdict window
    g_speed.resetWindow();
    g_scans = g_scannedRecords = g_sceneSamples = g_sceneRejected = g_dupes = 0;
}

// Guarded reads: each in its own function with no C++ objects, as MSVC's __try requires.
bool safeCopy(void* dst, const void* src, size_t n) {
    bool ok = false;
    FV_TRY { std::memcpy(dst, src, n); ok = true; }
    FV_EXCEPT { ++g_faults; }
    return ok;
}
bool expectedShip(double now, float out[4]);

// A constant buffer's rows 270..275 as they leave the CPU. Called under g_probeLock.
void cameraQuat(const fv::Camera& c, float q[4]);

void logAxis(const char* name, float x, float y, float z) { logLine("  %s=(%.4f,%.4f,%.4f)", name, x, y, z); }

// The camera from a scene buffer. aspect > 0 (the window's): also refuse a view of another shape (the square 90 degree reflection
// passes around the ship share its eye). Counts what it refuses; true for the cockpit camera.
bool readSceneCamera(const uint8_t* base, size_t available, float aspect, fv::Camera& c) {
    if (g_cfg.clipRows) {
        float r6[6][4];
        if (available < fv::kClipEndBytes || !safeCopy(r6, base + fv::kClipFirstRow * 16, sizeof(r6))) { ++g_rejRead; return false; }
        if (!fv::readCamera(r6, c)) {
            ++g_rejRead;
            if (aspect > 0.0f) ++g_sceneRejected;          // (the pre-check outside the lock only touches the atomic counters)
            g_counters[cRowsBad].fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        g_counters[cRowsGood].fetch_add(1, std::memory_order_relaxed);
        if (aspect > 0.0f) {
            noteFyScale(c.fy);
            if (!(std::fabs(c.aspect() / aspect - 1.0f) < 0.03f)) { ++g_fovRejected; ++g_rejAspect; return false; }
            // The cockpit pass draws the same camera again with x and y scaled about 1.23 (ED-UP's notes): same eye, same axes, a
            // narrower view. Keep the widest scale seen in the last 2 s (the world camera's), so the markers do not jump between two.
            static float widest = 0.0f;
            static double widestAt = 0.0;
            const double now = nowSeconds();
            if (widest == 0.0f || now - widestAt > g_widestKeep || c.fy < widest * 0.98f) { widest = c.fy; widestAt = now; }
            else if (c.fy <= widest * 1.02f) widestAt = now;
            if (c.fy > widest * 1.1f) { ++g_fovUnknown; ++g_rejNarrow; return false; }
        }
        return true;
    }
    float v[fv::kViewRows][4];
    if (available < fv::kViewEndBytes || !safeCopy(v, base + fv::kViewFirstRow * 16, sizeof(v))) { ++g_rejRead; return false; }
    if (!fv::readCameraView(v, aspect > 0.0f ? aspect : 1.0f, c, g_expectFy)) {
        ++g_rejRead;
        if (aspect > 0.0f) ++g_sceneRejected;
        g_counters[cRowsBad].fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    g_counters[cRowsGood].fetch_add(1, std::memory_order_relaxed);
    if (aspect > 0.0f) {
        noteFyScale(c.sampleFy);
        if (g_expectFy > 0.0f && c.sampleFy > 0.0f && std::fabs(c.sampleFy / g_expectFy - 1.0f) > 0.05f) { ++g_fovRejected; ++g_rejAspect; return false; }
        if (c.sampleFy == 0.0f) ++g_fovUnknown;
    }
    return true;
}

void noteSceneRows(const void* buffer, const uint8_t* base, size_t available) {
    const double now = nowSeconds();
    refreshAspect(now);
    fv::Camera c;
    if (!readSceneCamera(base, available, g_wantAspect, c)) { noteRejected(now); return; }
    // Axis mapping, re-read live from flight_vector.ini [probe] every 2 s, so which way is which can be settled without restarting.
    static int liveMap[4] = {-1, -1, -1, -1};
    static double mapAt = 0;
    if (now - mapAt > 2.0) {
        mapAt = now;
        const std::wstring ini = g_dir + L"\\flight_vector.ini";
        liveMap[0] = GetPrivateProfileIntW(L"probe", L"flip_right", 0, ini.c_str());
        liveMap[1] = GetPrivateProfileIntW(L"probe", L"flip_up", 0, ini.c_str());
        liveMap[2] = GetPrivateProfileIntW(L"probe", L"swap_right_up", 0, ini.c_str());
        liveMap[3] = GetPrivateProfileIntW(L"probe", L"view_map", 0, ini.c_str());
    }
    if (liveMap[2]) { float t[3]; std::memcpy(t, c.right, sizeof(t)); std::memcpy(c.right, c.up, sizeof(t)); std::memcpy(c.up, t, sizeof(t)); }
    if (liveMap[0]) for (float& x : c.right) x = -x;
    if (liveMap[1]) for (float& x : c.up) x = -x;
    BufferStats& st = g_stats[buffer];
    ++st.cameras;
    st.lastAspect = c.aspect();
    ++st.matched;
    CamCandidate* cand = nullptr;
    for (CamCandidate& k : g_camCands) if (k.buffer == buffer) { cand = &k; break; }
    if (!cand) {
        cand = &g_camCands[0];
        for (CamCandidate& k : g_camCands) if (k.at < cand->at) cand = &k;
        *cand = CamCandidate{};
        cand->buffer = buffer;
    } else {
        cand->moved *= std::exp(-(now - cand->at) / 2.0);
        cand->moved += fv::cameraMotionAdd(fv::distance(c.eye, cand->eye));
    }
    std::memcpy(cand->eye, c.eye, sizeof(cand->eye));
    cand->at = now;
    CamCandidate* best = nullptr;
    for (CamCandidate& k : g_camCands)
        if (k.buffer && now - k.at < 1.0 && (!best || k.moved > best->moved)) best = &k;
    if (best != cand) { ++g_otherNear; ++g_rejBuffer; noteRejected(now); return; }
    // Two draws of one present frame can arrive a few ms apart with different rows (the trace of 2026-12-11 had pairs 3 ms
    // apart whose markers differed by half the screen while the ship's quaternion was identical). A real frame is at least
    // 8 ms at 120 fps, so anything closer is the same frame: keep the first, whatever its eye.
    if (g_lastPubAt > 0 && now - g_lastPubAt < 0.005) { ++g_sameFrame; return; }
    const bool sameEye = std::memcmp(c.eye, g_lastPubEye, sizeof(c.eye)) == 0;
    if (sameEye && now - g_lastPubAt < 0.02) { ++g_sameFrame; return; }
    // One view only: the buffer is reused for several cameras (the ship's, a panel's, shadow and reflection passes), so a sample that
    // jumps far from the last accepted eye is another view and would reset the velocity window every frame (flown 2026-12-10: 2696
    // jumps in 5 s). The ship's camera moves continuously. A run of samples that agree with each other, though not with the eye we
    // had latched, is taken after a few frames (fv::EyeTrack) instead of publishing nothing for a second.
    bool reanchor = false;
    {
        const float* sailing = g_velHold.have && now - g_velHold.lastAt < 0.5 ? g_velHold.last : nullptr;
        const fv::EyeTrack::Result eye = g_eyeTrack.propose(c.eye, now, sailing, c.fy > 0.0f ? c.fy : c.sampleFy);
        if (eye == fv::EyeTrack::Reject) {
            ++g_otherNear;
            switch (g_eyeTrack.lastWhy) {
            case fv::EyeTrack::WhyBadTime: ++g_rejBadTime; break;
            case fv::EyeTrack::WhyShiftWait: ++g_rejShiftWait; break;
            case fv::EyeTrack::WhyStationary: ++g_rejStationary; break;
            case fv::EyeTrack::WhyNotPreferred: ++g_rejPreferred; break;
            default: ++g_rejEye; break;
            }
            noteRejected(now);
            return;
        }
        reanchor = eye == fv::EyeTrack::Reanchor;
        if (reanchor) { g_orientLock.take(c.forward, c.up, now); g_views.reset(); }
        else if (!g_orientLock.accept(c.forward, c.up, now)) { ++g_otherNear; ++g_rejOrient; noteRejected(now); return; }
    }
    if (g_eyeTrack.pending == fv::EyeTrack::Shift) g_views.shift(g_eyeTrack.shiftBy);
    if (!g_views.keep(c.eye, now) && !reanchor && g_lastPubAt > 0 && now - g_lastPubAt < 1.0) { ++g_otherNear; ++g_rejTravel; noteRejected(now); return; }
    const bool shifted = g_eyeTrack.pending == fv::EyeTrack::Shift;
    g_eyeTrack.commit();
    if (shifted) {                                            // the same flight in new coordinates: everything measured goes with it
        g_velocity.shift(g_eyeTrack.shiftBy);
        for (int i = 0; i < 3; ++i) g_prevEyePos[i] += g_eyeTrack.shiftBy[i];
        g_center.reset();
    }
    float rows[6][4];
    fv::rowsFromCamera(c, rows);
    if (std::memcmp(rows, g_lastRows, sizeof(rows)) == 0) { ++g_dupes; return; }
    std::memcpy(g_lastRows, rows, sizeof(rows));
    std::memcpy(g_lastPubEye, c.eye, sizeof(c.eye));
    if (g_lastPubAt > 0) g_longestSilence = std::max(g_longestSilence, now - g_lastPubAt);
    g_lastPubAt = now;
    g_cam = c;
    g_haveCam = true;
    g_camAt = now;
    ++g_sceneSamples;
    g_speed.note(c.eye, now);
    const float stepSpeed = g_havePrevEye && now > g_prevEyeAt ? fv::distance(c.eye, g_prevEyePos) / static_cast<float>(now - g_prevEyeAt) : 0.0f;
    for (int i = 0; i < 3; ++i) g_prevEyePos[i] = c.eye[i];
    g_prevEyeAt = now;
    g_havePrevEye = true;
    if (reanchor) {
        // The jump itself is not a velocity. The next samples rebuild it; the hold repeats the last good one meanwhile.
        g_velocity.reset();
        g_dirFilter.reset();
    }
    // The camera's frame interval (for telling this frame's pool write from the frame before's).
    if (g_prevCamAt > 0) {
        const double dtc = now - g_prevCamAt;
        if (dtc > 0.002 && dtc < 0.1) g_camInterval += 0.05 * (dtc - g_camInterval);
    }
    // A gap (alt-tab, a menu, a stalled frame): the pool, the sway and the velocity window all predate it, and carrying the rotation
    // on across it put the arrow in the wrong place when the game came back (trace 2026-12-11: pool ages of seconds to 25 s). Forget
    // them and re-learn from the next real frame; the camera's learned place in the ship is a property of the ship and stays.
    if (g_prevCamAt > 0 && now - g_prevCamAt > 3.0) {
        const double gap = now - g_prevCamAt;
        g_ship.valid = false;
        g_ship.havePrevQ = false;
        g_ship.havePrev = false;
        g_ship.count = 0;
        g_offset.reset();
        g_center.reset();
        // Keep the held velocity: a brief camera stall while flying fast (log 2026-12-12: five one-second gaps in a row)
        // is not a stop, and clearing it here made the plugin hide the arrow at speed. The window itself is stale and goes.
        g_velocity.reset();
        g_dirFilter.reset();
        g_havePrevEye = false;
        g_lastSwayAt = 0;
        g_nCands = 0;
        g_candsAt = 0;
        g_needFull = true;
        if (traceOk(now)) logLine("  resync after a %.0f ms gap: ship track, sway and velocity forgotten", gap * 1000.0);
    }
    g_prevCamAt = now;
    // Is the pool's latest rotation this frame's? Trace flown 2026-12-05: normally the pool is written 2-3 ms before the camera, but on
    // some frames the camera comes first and the latest rotation is the frame before's (17-19 ms old). In a 350 deg/s roll that one
    // frame put the camera 5-7 degrees off its place in the ship and back the next frame: the jitter in fast rolls.
    const double poolAge = now - g_candsAt;
    const double staleAfter = std::min(0.03, std::max(0.004, 0.5 * g_camInterval));
    const bool candsFresh = g_nCands > 0 && poolAge < staleAfter;
    const bool haveSwing = g_lastSwayAt > 0 && now - g_lastSwayAt < 0.3;   // a swing from a real (not held) frame lately
    int pick = -1;
    const uint32_t* q = g_ship.cur.quat;
    uint32_t predicted[2];
    float pq[4];
    double dev = 0;
    // The ship's group, chosen here with this sample's own camera (the pool's groups are kept for the camera: judged against the
    // camera of the frame before, a fast roll put every group 5+ degrees off). With a recent swing, the group that keeps it (within
    // max_swing_step, default 3 degrees); without one, the largest nearby group within max_swing of the usual place.
    if (candsFresh) {
        const int i = fv::chooseGroup(g_cands, g_nCands, g_cis, c.forward, c.up, haveSwing ? g_lastSwayF : nullptr, haveSwing ? g_lastSwayU : nullptr,
                                      g_cfg.maxSwingStep, g_cfg.maxSwing, &dev);
        if (i >= 0) {
            q = g_cands[i].quat;
            pick = 0;
            g_ship.members = g_cands[i].members;
            g_ship.nearest = g_cands[i].nearest;
            // The pool's tracking follows the chosen group's records from now on.
            g_ship.count = g_candCount[i];
            std::memcpy(g_ship.idx, g_candIdx[i], sizeof(uint32_t) * static_cast<size_t>(g_candCount[i]));
        }
        if (i < 0) g_needFull = true;
        if (i < 0 && haveSwing) {
            ++g_guardStep;
            if (traceOk(now)) {
                char text[700];
                size_t used = 0;
                text[0] = 0;
                for (int k = 0; k < g_nCands && k < 8 && used + 1 < sizeof(text); ++k) {
                    float f[3], u[3];
                    fv::CameraInShip::axesIn(g_cands[k].quat, c.forward, c.up, f, u);
                    const double da = fv::angleDeg(f, g_lastSwayF), db = fv::angleDeg(u, g_lastSwayU);
                    const int w = std::snprintf(text + used, sizeof(text) - used, " [m=%d d=%.1f step=%.1f]", g_cands[k].members,
                                                g_cands[k].nearest, da > db ? da : db);
                    if (w < 0) break;
                    used += static_cast<size_t>(w);
                }
                logLine("  choose: no group keeps the recent swing within %.1f deg; holding the swing:%s", g_cfg.maxSwingStep, text);
            }
        }
    }
    // No rotation for this frame (the pool not yet written for it, trace flown 2026-12-05: 2% of frames; or no group kept the swing):
    // the camera's swing in the ship changes smoothly, under 0.1 degree a frame, so hold the last real swing and turn the ship with the
    // camera, for up to 0.3 s.
    if (!candsFresh) g_needFull = g_needFull || g_nCands == 0;
    // The pool not fresh for this sample: carry the rotation on at its last rate, or else reuse the last accepted one. The old held
    // swing rebuilt it from a stale reference and came out about 5 degrees behind the real pick, so at ~3 ms sample spacing the arrow
    // alternated between the two every frame (trace 2026-12-11): a steady answer, even a late one, beats that.
    if (pick < 0 && expectedShip(now, pq)) {
        fv::packQuat(pq, predicted);
        q = predicted;
        pick = 2;
    } else if (pick < 0 && g_ship.valid && now - g_ship.at < 0.3) {
        q = g_ship.quat;
        pick = 3;
        ++g_heldFrames;
    }
    // A predicted or held rotation that puts the camera far from its learned place is not the ship: publish no rotation for this frame
    // (the plugin then hides the arrow) rather than a wrong one. Real picks are already limited by max_swing in chooseGroup; these two
    // paths were not, and the trace of 2026-12-11 shows 90 and 145 degree swings published through them.
    if (pick == 2 || pick == 3) {
        const double sw = g_cis.swing(q, c.forward, c.up);
        if (sw > g_cfg.maxSwing) {
            if (traceOk(now)) logLine("  refused a %s rotation: swing %.1f deg is past %.1f", pick == 2 ? "predicted" : "held", sw, g_cfg.maxSwing);
            q = g_ship.cur.quat;
            pick = -1;
        }
    }
    if (pick == 0) {   // only a real swing is the reference for the next frames (a predicted or held one would drift)
        float f[3], u[3];
        fv::CameraInShip::axesIn(q, c.forward, c.up, f, u);
        std::memcpy(g_lastSwayF, f, sizeof(f));
        std::memcpy(g_lastSwayU, u, sizeof(u));
        g_lastSwayAt = now;
        const double sw = g_cis.swing(q, c.forward, c.up);
        if (sw > g_maxSwingSeen) g_maxSwingSeen = sw;
    }
    // The velocity is the ship's centre's, not the eye's: in a fast pitch the eye swings on an arc about the centre (fv::CenterFit).
    float track[3] = {c.eye[0], c.eye[1], c.eye[2]};
    // The camera's place in the ship is refined from confident frames only: the paired pool frame (not a prediction) of a group of
    // four records or more, already within 3 degrees of the usual place, so a wrong group cannot drag it.
    if (pick == 0 && g_ship.members >= 4) g_cis.learnIfClose(q, c.forward, c.up, 3.0);
    if (pick >= 0) {
        g_ship.steady.note(c.forward, q);
        if (pick == 2) ++g_predictedFrames;   // pick 3 (held swing) is counted where it is made
    }
    // The centre fit only needs the ship's rotation. The camera is rigidly attached (flown 2026-12-11: ship forward and camera
    // forward within 0.3 deg median, 8 deg p99), and its axes are present on every camera sample, unlike the pool's quaternion
    // which can be missing for minutes (a settlement, supercruise, or before the pool group is learned).
    //
    // Always the camera's rotation, never the pool's: the offset r is only meaningful in the frame it was learned in. Switching
    // between the two per frame (the pool's when a group was picked, the camera's otherwise) mixed two frames inside one fit
    // window, and applied an r learned against one to the other: on ED-UP 0.24.3 RC1 (log 2026-12-12) the picked "ship" was a
    // 2-3 part group 17-19 m away with the camera 39 deg off its place, so each time that group came or went eye - R r jumped by
    // up to 2|r| (about 30 m for r = 15 m) in one frame, and the 0.15 s direction slope read that as the ship flying sideways:
    // the arrow forgetting which way the ship was going, only on the frames the pool happened to find a group.
    uint32_t fitQ[2];
    {
        float cq[4];
        cameraQuat(c, cq);
        fv::packQuat(cq, fitQ);
    }
    g_paceEye[g_paceHead][0] = c.eye[0]; g_paceEye[g_paceHead][1] = c.eye[1]; g_paceEye[g_paceHead][2] = c.eye[2];
    g_paceAt[g_paceHead] = now;
    g_paceHead = (g_paceHead + 1) % 32;
    if (g_paceCount < 32) ++g_paceCount;
    float eyePace = stepSpeed;
    {
        int oldest = -1;
        for (int k = 1; k <= g_paceCount; ++k) {
            const int i = (g_paceHead + 32 - k) % 32;
            if (now - g_paceAt[i] > 0.45) break;
            oldest = i;
        }
        if (oldest >= 0) {
            const int newest = (g_paceHead + 31) % 32;
            const double dt = g_paceAt[newest] - g_paceAt[oldest];
            if (dt > 0.08) eyePace = fv::distance(g_paceEye[newest], g_paceEye[oldest]) / static_cast<float>(dt);
        }
    }
    const bool hadCentre = g_center.haveR;
    const double oldR[3] = {g_center.r[0], g_center.r[1], g_center.r[2]};
    const bool oldLocked = g_center.locked;
    const int oldGood = g_center.goodFits;
    g_center.add(now, c.eye, fitQ);
    g_center.fit();
    if (hadCentre && g_center.haveR) {
        const double dr[3] = {g_center.r[0] - oldR[0], g_center.r[1] - oldR[1], g_center.r[2] - oldR[2]};
        const double jump = std::sqrt(dr[0] * dr[0] + dr[1] * dr[1] + dr[2] * dr[2]);
        if (!fv::centreOffsetJumpAllowed(eyePace, jump)) {
            for (int i = 0; i < 3; ++i) g_center.r[i] = oldR[i];
            g_center.locked = oldLocked;
            g_center.goodFits = oldGood;
            ++g_centreHeld;
        } else if (jump > 0.75 && g_cfg.useCentre) {
            // The offset changed while the eye was moving. Re-express the stored centres with the new offset so the
            // change itself is not a velocity step. centre_new - centre_old = -R (r_new - r_old).
            float qq[4], delta[3], rr[3] = {static_cast<float>(dr[0]), static_cast<float>(dr[1]), static_cast<float>(dr[2])};
            fv::unpackQuat(fitQ, qq);
            fv::turn(qq, rr, delta);
            const float by[3] = {-delta[0], -delta[1], -delta[2]};
            g_velocity.shift(by);
            g_dirFilter.reset();
        }
    }
    if (g_cfg.useCentre) g_center.center(c.eye, fitQ, track);
    else g_offset.reset();
    g_velocity.add(track, now);
    if (g_cfg.publish) {
        openShared();
        // Speed from the position fit, direction from its last 0.15 s (fv::readVelocity). The old combination took the
        // median of the per-frame steps as the speed: while boosting or braking, most of those steps are near-zero repeats
        // of a jittering eye, the median collapses to 0, and the plugin's deadzone hides the indicator until the speed settles.
        static bool havePrevRot = false;
        static float prevRotF[3] = {0, 0, 1}, prevRotU[3] = {0, 1, 0};
        static double prevRotAt = 0.0;
        float camAngularRate = 0.0f;
        if (havePrevRot && now > prevRotAt && now - prevRotAt < 0.25) {
            const double dtRot = now - prevRotAt;
            const double dAng = std::max(fv::angleDeg(c.forward, prevRotF), fv::angleDeg(c.up, prevRotU));
            camAngularRate = static_cast<float>(dAng / dtRot);
        }
        for (int i = 0; i < 3; ++i) { prevRotF[i] = c.forward[i]; prevRotU[i] = c.up[i]; }
        prevRotAt = now;
        havePrevRot = true;
        float v[3], med[3];
        bool haveVel = fv::readVelocity(g_velocity, v, camAngularRate);
        if (haveVel && g_velocity.get(med)) {
            const float published = std::sqrt(fv::dot3(v, v)), median = std::sqrt(fv::dot3(med, med));
            if (median < 15.0f && published > 40.0f) ++g_collapseFrames;
        }
        float vd[3];
        if (haveVel && g_dirFilter.update(v, now, vd)) {
            const float sl = std::sqrt(fv::dot3(v, v));
            for (int i = 0; i < 3; ++i) v[i] = vd[i] * sl;
        }
        // A reset empties the window for a few frames, and a single nonsense sample used to publish speed 0, which the
        // plugin's deadzone hides as a lost ship. Repeat the last believable velocity through that. A real stop is a slope
        // that falls frame by frame, and that is published, so the deadzone still hides the indicator once the ship is slow.
        // stepSpeed is this sample's eye step. A fit that says "stopped" while the eye is still moving is not a stop.
        haveVel = g_velHold.apply(v, haveVel, now, v, stepSpeed);
        if (!haveVel) v[0] = v[1] = v[2] = 0.0f;   // the trace must not print an uninitialized velocity
        float r6[6][4];
        std::memcpy(r6, rows, sizeof(r6));
        uint32_t camQ[2];
        if (g_cfg.cameraAsShip) {
            float qq[4];
            cameraQuat(c, qq);
            fv::packQuat(qq, camQ);
        }
        fv::Frame out = fv::buildFrame(r6, c, haveVel, v, g_cfg.cameraAsShip || pick >= 0, g_cfg.cameraAsShip ? camQ : q,
                                       ++g_frameNo, GetTickCount64() * 1000ull);
        if (liveMap[3]) {
            // view_map = 1: the scene reads the tuple as (right, forward, -up), so send (x, -z, y).
            const float vx = out.view[0], vy = out.view[1], vz = out.view[2];
            out.view[0] = vx; out.view[1] = -vz; out.view[2] = vy;
            const float sx = out.shipDirection[0], sy = out.shipDirection[1], sz = out.shipDirection[2];
            out.shipDirection[0] = sx; out.shipDirection[1] = -sz; out.shipDirection[2] = sy;
        }
        // The trace as the plugin sees it: the published markers, view and ship direction beside the velocity and the picked rotation,
        // so a jitter can be pinned on the velocity, the projection or the quaternion instead of guessed at.
        if (g_cfg.trace && g_traceRows < 30000 && g_speed.speed() > 30.0) {
            if (!g_trace) openTrace();
            if (g_trace) {
                float qq[4] = {0, 0, 0, 0};
                if (pick >= 0) fv::unpackQuat(q, qq);
                std::fprintf(g_trace, "C,%.4f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%d,%.2f,%d,%.2f,%.1f,%.1f,%.2f,%.2f,%.2f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.5f,%.5f,%.5f,%.5f,%.1f,%.5f,%.3f,%.3f,%.3f\n", now,
                             c.forward[0], c.forward[1], c.forward[2], c.up[0], c.up[1], c.up[2], qq[0], qq[1], qq[2], qq[3], g_ship.members,
                             g_ship.nearest, pick, pick >= 0 ? g_cis.swing(q, c.forward, c.up) : -1.0, g_speed.speed(),
                             g_ship.valid ? (now - g_ship.at) * 1000.0 : -1.0, v[0], v[1], v[2], out.progradeU, out.progradeV,
                             out.retrogradeU, out.retrogradeV, out.view[0], out.view[1], out.view[2], out.shipDirection[0],
                             out.shipDirection[1], out.shipDirection[2], c.fx, c.fy, c.cx, c.cy, stepSpeed, c.sampleFy, c.eye[0], c.eye[1], c.eye[2]);
                ++g_traceRows;
            }
        }
        publish(out);
        static double viewLogAt = 0;
        if (now - viewLogAt > 1.0) {
            viewLogAt = now;
            logAxis("view", out.view[0], out.view[1], out.view[2]);
            logAxis("shipDir", out.shipDirection[0], out.shipDirection[1], out.shipDirection[2]);
            logAxis("forward", c.forward[0], c.forward[1], c.forward[2]);
            logAxis("up", c.up[0], c.up[1], c.up[2]);
            logAxis("right", c.right[0], c.right[1], c.right[2]);
            logAxis("eye", c.eye[0], c.eye[1], c.eye[2]);
        }
    }
}

// The camera's basis (right, up, forward in world axes) as a quaternion, camera -> world, for standing in for the ship's rotation
// (the cockpit camera is fixed in the ship but for a few degrees of sway).
void cameraQuat(const fv::Camera& c, float q[4]) {
    const float m00 = c.right[0], m01 = c.up[0], m02 = c.forward[0];
    const float m10 = c.right[1], m11 = c.up[1], m12 = c.forward[1];
    const float m20 = c.right[2], m21 = c.up[2], m22 = c.forward[2];
    const float tr = m00 + m11 + m22;
    if (tr > 0) {
        const float s = std::sqrt(tr + 1.0f) * 2.0f;
        q[3] = 0.25f * s; q[0] = (m21 - m12) / s; q[1] = (m02 - m20) / s; q[2] = (m10 - m01) / s;
    } else if (m00 > m11 && m00 > m22) {
        const float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
        q[3] = (m21 - m12) / s; q[0] = 0.25f * s; q[1] = (m01 + m10) / s; q[2] = (m02 + m20) / s;
    } else if (m11 > m22) {
        const float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
        q[3] = (m02 - m20) / s; q[0] = (m01 + m10) / s; q[1] = 0.25f * s; q[2] = (m12 + m21) / s;
    } else {
        const float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
        q[3] = (m10 - m01) / s; q[0] = (m02 + m20) / s; q[1] = (m12 + m21) / s; q[2] = 0.25f * s;
    }
}

unsigned strideOf(const ResInfo& info) {
    return info.desc.StructureByteStride ? info.desc.StructureByteStride : fv::kRecordBytes;
}

bool safeCollect(const uint8_t* bytes, size_t byteCount, unsigned stride, uint32_t from, uint32_t to, const float eye[3], float maxDistance,
                 int* count) {
    bool ok = false;
    FV_TRY { *count = fv::collectNear(bytes, byteCount, stride, from, to, eye, maxDistance, g_near, 512); ok = true; }
    FV_EXCEPT { ++g_faults; }
    return ok;
}

// The rotation the ship should have now: the last accepted one carried on at its last rate (up to 0.3 s); false when there is none.
bool expectedShip(double now, float out[4]) {
    if (!g_ship.valid || now - g_ship.at > 0.3) return false;
    if (g_ship.havePrevQ && g_ship.at > g_ship.prevAt && g_ship.at - g_ship.prevAt < 0.1) {
        double f = (now - g_ship.at) / (g_ship.at - g_ship.prevAt);
        f = f < 0 ? 0 : (f > 10 ? 10 : f);
        fv::predictQuat(g_ship.prevQ, g_ship.lastQ, f, out);
    } else {
        for (int i = 0; i < 4; ++i) out[i] = g_ship.lastQ[i];
    }
    return true;
}

void acceptShip(const void* buffer, const fv::ShipPick& p, const fv::NearRecord* recs, int n, double now) {
    float qn[4];
    fv::unpackQuat(p.quat, qn);
    if (g_trace && g_traceRows < 30000 && g_speed.speed() > 30.0) {
        std::fprintf(g_trace, "P,%.4f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%d,%.2f,-1,%.2f,%.1f,0\n", now, g_cam.forward[0], g_cam.forward[1],
                     g_cam.forward[2], g_cam.up[0], g_cam.up[1], g_cam.up[2], qn[0], qn[1], qn[2], qn[3], p.members, p.nearest,
                     g_cis.swing(p.quat, g_cam.forward, g_cam.up), g_speed.speed());
        ++g_traceRows;
    }
    if (g_ship.valid) {
        for (int i = 0; i < 4; ++i) g_ship.prevQ[i] = g_ship.lastQ[i];
        g_ship.prevAt = g_ship.at;
        g_ship.havePrevQ = now - g_ship.at < 0.1;
    }
    for (int i = 0; i < 4; ++i) g_ship.lastQ[i] = qn[i];
    if (g_ship.valid && fv::quatAngleDeg(g_ship.quat, p.quat) > 25.0 && now - g_ship.at < 0.15) ++g_ship.jumps;
    // The reference part: the same record as before if it is still a member, else the member nearest the eye (and the learned offset
    // starts again).
    const fv::NearRecord* ref = nullptr;
    const fv::NearRecord* nearest = nullptr;
    for (int i = 0; i < n; ++i) {
        if (recs[i].quat[0] != p.quat[0] || recs[i].quat[1] != p.quat[1]) continue;
        if (g_ship.refValid && recs[i].index == g_ship.refIndex) ref = &recs[i];
        if (!nearest || recs[i].dist < nearest->dist) nearest = &recs[i];
    }
    if (!ref) {
        ref = nearest;
        g_ship.refIndex = ref ? ref->index : 0;
        g_ship.refValid = ref != nullptr;
        g_offset.reset();
    }
    g_ship.prev = g_ship.cur;
    g_ship.havePrev = g_ship.valid && now - g_ship.at < 0.15;
    g_ship.cur.quat[0] = p.quat[0];
    g_ship.cur.quat[1] = p.quat[1];
    if (ref) std::memcpy(g_ship.cur.pos, ref->pos, sizeof(ref->pos));
    g_ship.valid = true;
    g_ship.buffer = buffer;
    g_ship.quat[0] = p.quat[0];
    g_ship.quat[1] = p.quat[1];
    g_ship.at = now;
    g_ship.members = p.members;
    g_ship.nearest = p.nearest;
    g_ship.count = 0;
    for (int i = 0; i < n && g_ship.count < 32; ++i)
        if (recs[i].quat[0] == p.quat[0] && recs[i].quat[1] == p.quat[1]) g_ship.idx[g_ship.count++] = recs[i].index;
}

// A pool-shaped buffer's bytes as they leave the CPU (`first` the record index the bytes start at). Called under g_probeLock.
// Keep a pool write's groups (and each one's record indices) for the camera sample that follows (noteSceneRows chooses among them).
void keepCandidates(const fv::NearRecord* recs, int n, double now) {
    g_nCands = fv::groupsOf(recs, n, g_cands, 16);
    for (int k = 0; k < g_nCands; ++k) {
        g_candCount[k] = 0;
        for (int i = 0; i < n && g_candCount[k] < 32; ++i)
            if (recs[i].quat[0] == g_cands[k].quat[0] && recs[i].quat[1] == g_cands[k].quat[1]) g_candIdx[k][g_candCount[k]++] = recs[i].index;
    }
    g_candsAt = now;
}

// Pool groups: the records that share one packed orientation word are the ship's rigid parts, and they move with the ship. Their
// centroid's motion is the ship's velocity, with no camera matrix needed. Tested (log only) in build 2026-12-10.
struct PoolGroup { uint32_t q0, q1, members; double sx, sy, sz; bool used; };
struct PoolTrack { uint32_t q0, q1; double cx, cy, cz, at; bool valid; };
PoolGroup g_poolTable[512];
PoolTrack g_poolTracks[4];
double g_poolScanAt = 0, g_poolLogAt = 0;

bool scanPoolPlain(const uint8_t* bytes, size_t byteCount, unsigned stride, uint32_t* records) {
    const uint32_t n = static_cast<uint32_t>(byteCount / stride);
    *records = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const uint8_t* rec = bytes + static_cast<size_t>(i) * stride;
        float pos[3];
        float scale;
        uint32_t qb[2];
        std::memcpy(pos, rec + fv::kRecordPosOffset, 12);
        std::memcpy(&scale, rec + fv::kRecordScaleOffset, 4);
        std::memcpy(qb, rec + fv::kRecordQuatOffset, 8);
        if (!fv::finite3(pos) || !(scale > 0.9f && scale < 1.1f)) continue;
        float q[4];
        fv::unpackQuat(qb, q);
        if (!fv::plausibleQuat(q)) continue;
        ++*records;
        uint32_t h = (qb[0] * 2654435761u ^ qb[1]) & 511u;
        for (int probe = 0; probe < 512; ++probe) {
            PoolGroup& g = g_poolTable[(h + probe) & 511u];
            if (!g.used) { g.used = true; g.q0 = qb[0]; g.q1 = qb[1]; }
            if (g.q0 == qb[0] && g.q1 == qb[1]) {
                ++g.members;
                g.sx += pos[0]; g.sy += pos[1]; g.sz += pos[2];
                break;
            }
        }
    }
    return true;
}

bool safeScanPool(const uint8_t* bytes, size_t byteCount, unsigned stride, uint32_t* records) {
    bool ok = false;
    FV_TRY { ok = scanPoolPlain(bytes, byteCount, stride, records); }
    FV_EXCEPT { ++g_faults; }
    return ok;
}

void poolGroups(const uint8_t* bytes, size_t byteCount, unsigned stride) {
    const double now = nowSeconds();
    if (now - g_poolScanAt < 0.1) return;
    g_poolScanAt = now;
    std::memset(g_poolTable, 0, sizeof(g_poolTable));
    uint32_t records = 0;
    if (!safeScanPool(bytes, byteCount, stride, &records)) return;
    PoolGroup top[3] = {};
    for (const PoolGroup& g : g_poolTable) {
        if (!g.used || g.members < 8) continue;
        int at = 3;
        for (int k = 0; k < 3; ++k) if (g.members > top[k].members) { at = k; break; }
        if (at == 3) continue;
        for (int k = 2; k > at; --k) top[k] = top[k - 1];
        top[at] = g;
    }
    if (now - g_poolLogAt < 1.0) return;
    g_poolLogAt = now;
    logLine("pool: %u records with a plausible orientation; biggest groups:", records);
    for (const PoolGroup& g : top) {
        if (!g.members) continue;
        const double cx = g.sx / g.members, cy = g.sy / g.members, cz = g.sz / g.members;
        float q[4];
        uint32_t qb[2] = {g.q0, g.q1};
        fv::unpackQuat(qb, q);
        int slot = -1;
        for (int k = 0; k < 4; ++k) if (g_poolTracks[k].valid && g_poolTracks[k].q0 == g.q0 && g_poolTracks[k].q1 == g.q1) { slot = k; break; }
        double speed = -1;
        if (slot < 0) for (int k = 0; k < 4; ++k) if (!g_poolTracks[k].valid) { slot = k; break; }
        if (slot < 0) slot = 0;
        PoolTrack& t = g_poolTracks[slot];
        if (t.valid && t.q0 == g.q0 && t.q1 == g.q1 && now - t.at < 1.5 && now > t.at) {
            const double dt = now - t.at;
            speed = std::sqrt((cx - t.cx) * (cx - t.cx) + (cy - t.cy) * (cy - t.cy) + (cz - t.cz) * (cz - t.cz)) / dt;
        }
        t = PoolTrack{g.q0, g.q1, cx, cy, cz, now, true};
        logLine("  group members=%u quat=(%.4f,%.4f,%.4f,%.4f) centroid=(%.2f,%.2f,%.2f) speed=%.2f m/s", g.members, q[0], q[1], q[2], q[3],
                cx, cy, cz, speed);
    }
}

// A pool-shaped buffer's bytes as they leave the CPU (`first` the record index the bytes start at). Called under g_probeLock.
void notePool(const void* buffer, const uint8_t* bytes, size_t byteCount, uint32_t first, unsigned stride) {
    if (!g_haveCam || first != 0) return;
    const double now = nowSeconds();
    if (now - g_camAt > 0.25) return;                       // no current camera to compare with
    // Fast: the records of the group the last camera sample chose, read again. Their groups are the candidates when the chosen group
    // still holds most of its parts and the last sample could choose; otherwise a full scan.
    if (!g_needFull && g_ship.valid && g_ship.buffer == buffer && g_ship.count >= 2) {
        fv::NearRecord recs[32];
        int n = 0;
        for (int i = 0; i < g_ship.count; ++i) {
            int got = 0;
            const uint32_t idx = g_ship.idx[i];
            if (safeCollect(bytes, byteCount, stride, idx, idx + 1, g_cam.eye, g_cfg.maxDistance, &got) && got == 1) recs[n++] = g_near[0];
        }
        const fv::ShipPick p = fv::pickShip(recs, n);
        const bool smallGroup = g_ship.count < 4 && now - g_ship.lastFull > 0.25;   // a small group: look around now and then
        if (p.found && p.members * 2 >= g_ship.count && !smallGroup) {
            ++g_ship.fast;
            acceptShip(buffer, p, recs, n, now);
            keepCandidates(recs, n, now);
            return;
        }
        ++g_ship.misses;
    }
    // Full: every record near the eye (the records were reshuffled, or the last sample found no group to keep its swing).
    if (now - g_ship.lastFull < 0.012) return;
    g_ship.lastFull = now;
    int n = 0;
    const double t0 = nowSeconds();
    if (!safeCollect(bytes, byteCount, stride, 0, 0xFFFFFFFFu, g_cam.eye, g_cfg.maxDistance, &n)) return;
    g_ship.fullMs = (nowSeconds() - t0) * 1000.0;
    ++g_ship.full;
    g_needFull = false;
    keepCandidates(g_near, n, now);
    const fv::ShipPick p = fv::pickShipByCamera(g_near, n, g_cis, g_cam.forward, g_cam.up, g_cfg.maxSwing);
    if (p.found) {
        acceptShip(buffer, p, g_near, n, now);
        g_cisMissSince = 0;
    } else {
        ++g_ship.held;
        if (traceOk(now)) {
            char text[700];
            fv::describeGroups(g_near, n, g_cis, g_cam.forward, g_cam.up, nullptr, text, sizeof(text));
            logLine("  scan: no group within %.0f deg of the camera's usual place; %d parts within %.0f m: %s", g_cfg.maxSwing, n, g_cfg.maxDistance, text);
        }
        // Nothing near the eye holds the camera in its usual place for ten seconds: start again from the usual place (+z, +y).
        if (g_cisMissSince == 0) g_cisMissSince = now;
        else if (now - g_cisMissSince > 10.0) { g_cis = fv::CameraInShip{}; g_cisMissSince = 0; }
    }
}

void noteBytes(ID3D11Resource* res, const ResInfo& info, const uint8_t* data, size_t bytes, uint32_t byteOffset) {
    if (info.kind == Kind::Scene) {
        // Most scene-sized constant buffers are not a camera: the structural test runs on a copy, outside the lock.
        if (byteOffset != 0) return;
        fv::Camera c;
        if (!readSceneCamera(data, bytes, 0.0f, c)) return;
    }
    EnterCriticalSection(&g_probeLock);
    if (info.kind == Kind::Scene && byteOffset == 0) noteSceneRows(res, data, bytes);
    else if (info.kind == Kind::Pool && byteOffset % strideOf(info) == 0) notePool(res, data, bytes, byteOffset / strideOf(info), strideOf(info));
    LeaveCriticalSection(&g_probeLock);
}

// ---- hooks ----------------------------------------------------------------------------------------------------------------------------

using MapFn = HRESULT(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Resource*, UINT, D3D11_MAP, UINT, D3D11_MAPPED_SUBRESOURCE*);
using UnmapFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Resource*, UINT);
using UpdateFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Resource*, UINT, const D3D11_BOX*, const void*, UINT, UINT);
using CopyResFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Resource*, ID3D11Resource*);
using CopyRegionFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11Resource*, UINT, UINT, UINT, UINT, ID3D11Resource*, UINT, const D3D11_BOX*);

constexpr int kSlotMap = 14, kSlotUnmap = 15, kSlotCopyRegion = 46, kSlotCopyResource = 47, kSlotUpdate = 48;

void countStat(ID3D11Resource* r, const ResInfo& info, int mapType, bool unmap, bool update, bool dst, bool src) {
    if (info.kind == Kind::Other) return;
    const bool scene = info.kind == Kind::Scene;
    if (info.kind == Kind::Pool) {
    if (mapType) g_counters[scene ? cMapScene : cMapPool].fetch_add(1, std::memory_order_relaxed);
    if (unmap) g_counters[scene ? cUnmapScene : cUnmapPool].fetch_add(1, std::memory_order_relaxed);
    if (update) g_counters[scene ? cUpdateScene : cUpdatePool].fetch_add(1, std::memory_order_relaxed);
    if (!scene && dst) g_counters[cCopyPoolDst].fetch_add(1, std::memory_order_relaxed);
    if (!scene && src) g_counters[cCopyPoolSrc].fetch_add(1, std::memory_order_relaxed);
    } else if (scene) {
        if (mapType) g_counters[cMapScene].fetch_add(1, std::memory_order_relaxed);
        if (unmap) g_counters[cUnmapScene].fetch_add(1, std::memory_order_relaxed);
        if (update) g_counters[cUpdateScene].fetch_add(1, std::memory_order_relaxed);
    }
    if (scene) return;                                    // per-buffer detail only for the (few) pool-shaped buffers
    EnterCriticalSection(&g_probeLock);
    BufferStats& b = g_stats[r];
    b.desc = info.desc;
    if (mapType >= 1 && mapType <= 5) ++b.maps[mapType];
    if (unmap) ++b.unmaps;
    if (update) ++b.updates;
    if (dst) ++b.copyDst;
    if (src) ++b.copySrc;
    LeaveCriticalSection(&g_probeLock);
}

int64_t ticks() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }

// Time spent in our own code, and the 5 s report from whichever hooked call comes due.
struct Spent {
    int64_t start = ticks();
    ~Spent() {
        const int64_t now = ticks();
        g_hookTicks.fetch_add(now - start, std::memory_order_relaxed);
        g_counters[cCalls].fetch_add(1, std::memory_order_relaxed);
        int64_t due = g_nextReportTick.load(std::memory_order_relaxed);
        if (now >= due && g_nextReportTick.compare_exchange_strong(due, now + 1000000)) {   // one thread claims the report
            EnterCriticalSection(&g_probeLock);
            report(nowSeconds());
            LeaveCriticalSection(&g_probeLock);
        }
    }
};

// One detour per distinct function in the system d3d11.dll (an immediate and a deferred context, a multithreaded and a single-threaded
// device can each have their own Map). V numbers the variant; each keeps its own trampoline to the original code.
constexpr int kVariants = 8;
MapFn g_map[kVariants];
UnmapFn g_unmap[kVariants];
UpdateFn g_update[kVariants];
CopyResFn g_copyRes[kVariants];
CopyRegionFn g_copyRegion[kVariants];

template <int V>
HRESULT STDMETHODCALLTYPE hookMap(ID3D11DeviceContext* self, ID3D11Resource* r, UINT sub, D3D11_MAP type, UINT flags, D3D11_MAPPED_SUBRESOURCE* out) {
    const HRESULT hr = g_map[V](self, r, sub, type, flags, out);
    Spent spent;
    if (SUCCEEDED(hr) && r && out && out->pData && sub == 0 && type != D3D11_MAP_READ) {
        const ResInfo info = classify(r);
        if (info.kind != Kind::Other) {
            countStat(r, info, static_cast<int>(type), false, false, false, false);
            if (info.kind == Kind::Scene && t_activeCount < kActiveMax) t_active[t_activeCount++] = {r, out->pData, info};
            else if (info.kind == Kind::Pool) {
                EnterCriticalSection(&g_probeLock);
                if (g_poolActive.size() < 64) g_poolActive.push_back({r, out->pData, info});
                g_poolCount.store(static_cast<int>(g_poolActive.size()), std::memory_order_relaxed);
                LeaveCriticalSection(&g_probeLock);
            }
        }
    }
    return hr;
}

template <int V>
void STDMETHODCALLTYPE hookUnmap(ID3D11DeviceContext* self, ID3D11Resource* r, UINT sub) {
    if (r && sub == 0 && (t_activeCount || g_poolCount.load(std::memory_order_relaxed))) {
        Spent spent;
        ActiveMap found{};
        bool have = false;
        for (int i = t_activeCount - 1; i >= 0; --i)
            if (t_active[i].res == r) { found = t_active[i]; t_active[i] = t_active[--t_activeCount]; have = true; break; }
        if (!have) {
            EnterCriticalSection(&g_probeLock);
            for (size_t i = 0; i < g_poolActive.size(); ++i)
                if (g_poolActive[i].res == r) { found = g_poolActive[i]; g_poolActive[i] = g_poolActive.back(); g_poolActive.pop_back(); have = true; break; }
            g_poolCount.store(static_cast<int>(g_poolActive.size()), std::memory_order_relaxed);
            LeaveCriticalSection(&g_probeLock);
        }
        if (have) {
            countStat(r, found.info, 0, true, false, false, false);
            noteBytes(r, found.info, static_cast<const uint8_t*>(found.data), found.info.desc.ByteWidth, 0);
        }
    }
    g_unmap[V](self, r, sub);
}

template <int V>
void STDMETHODCALLTYPE hookUpdate(ID3D11DeviceContext* self, ID3D11Resource* r, UINT sub, const D3D11_BOX* box, const void* src, UINT rowPitch,
                                  UINT depthPitch) {
    if (r && src && sub == 0) {
        Spent spent;
        const ResInfo info = classify(r);
        if (info.kind != Kind::Other) {
            countStat(r, info, 0, false, true, false, false);
            const uint32_t offset = box ? box->left : 0;
            const uint32_t bytes = box ? (box->right > box->left ? box->right - box->left : 0) : info.desc.ByteWidth;
            noteBytes(r, info, static_cast<const uint8_t*>(src), bytes, offset);
        }
    }
    g_update[V](self, r, sub, box, src, rowPitch, depthPitch);
}

template <int V>
void STDMETHODCALLTYPE hookCopyResource(ID3D11DeviceContext* self, ID3D11Resource* dst, ID3D11Resource* src) {
    {
        Spent spent;
        if (dst) countStat(dst, classify(dst), 0, false, false, true, false);
        if (src) countStat(src, classify(src), 0, false, false, false, true);
    }
    g_copyRes[V](self, dst, src);
}

template <int V>
void STDMETHODCALLTYPE hookCopyRegion(ID3D11DeviceContext* self, ID3D11Resource* dst, UINT ds, UINT x, UINT y, UINT z, ID3D11Resource* src, UINT ss,
                                      const D3D11_BOX* box) {
    {
        Spent spent;
        if (dst) countStat(dst, classify(dst), 0, false, false, true, false);
        if (src) countStat(src, classify(src), 0, false, false, false, true);
    }
    g_copyRegion[V](self, dst, ds, x, y, z, src, ss, box);
}

struct Detours { void* map; void* unmap; void* update; void* copyRes; void* copyRegion; };
template <int V>
Detours detoursFor() {
    return {reinterpret_cast<void*>(&hookMap<V>), reinterpret_cast<void*>(&hookUnmap<V>), reinterpret_cast<void*>(&hookUpdate<V>),
            reinterpret_cast<void*>(&hookCopyResource<V>), reinterpret_cast<void*>(&hookCopyRegion<V>)};
}
const Detours g_detours[kVariants] = {detoursFor<0>(), detoursFor<1>(), detoursFor<2>(), detoursFor<3>(),
                                      detoursFor<4>(), detoursFor<5>(), detoursFor<6>(), detoursFor<7>()};

// The targets already detoured (a function shared by two context kinds is detoured once).
std::vector<void*> g_targets;
int g_variantsUsed = 0;

bool detour(void* target, void* hook, void** original, const char* what, const char* kind) {
    for (void* t : g_targets)
        if (t == target) return true;
    MH_STATUS st = MH_CreateHook(target, hook, original);
    if (st == MH_OK) st = MH_EnableHook(target);
    logLine("hooks: %s %s at %p: %s", kind, what, target, st == MH_OK ? "detoured" : MH_StatusToString(st));
    if (st != MH_OK) return false;
    g_targets.push_back(target);
    return true;
}

// The context's own function table names the system d3d11.dll's code for each method; every context of that kind runs the same code
// whatever table (its own copy, a wrapper's) leads there, so the code is what gets the detours.
void detourContext(ID3D11DeviceContext* ctx, const char* kind) {
    if (!ctx || g_variantsUsed >= kVariants) return;
    void** vt = *reinterpret_cast<void***>(ctx);
    const int v = g_variantsUsed;
    bool any = false;
    bool fresh = true;
    for (void* t : g_targets) if (t == vt[kSlotMap]) fresh = false;
    if (!fresh) { logLine("hooks: %s context shares the functions already detoured", kind); return; }
    any |= detour(vt[kSlotMap], g_detours[v].map, reinterpret_cast<void**>(&g_map[v]), "Map", kind);
    any |= detour(vt[kSlotUnmap], g_detours[v].unmap, reinterpret_cast<void**>(&g_unmap[v]), "Unmap", kind);
    any |= detour(vt[kSlotUpdate], g_detours[v].update, reinterpret_cast<void**>(&g_update[v]), "UpdateSubresource", kind);
    any |= detour(vt[kSlotCopyResource], g_detours[v].copyRes, reinterpret_cast<void**>(&g_copyRes[v]), "CopyResource", kind);
    any |= detour(vt[kSlotCopyRegion], g_detours[v].copyRegion, reinterpret_cast<void**>(&g_copyRegion[v]), "CopySubresourceRegion", kind);
    if (any) ++g_variantsUsed;
}

// Behind ED-UP and EDHM the context the chain returns is not the one the game's traffic reaches, and a d3d11 context's function table
// is a copy inside each context object (flown 2026-12-05: table at object + 8, and hooks on one context's copy saw almost nothing). So
// the detours go on the system d3d11.dll's code itself, found through throwaway devices made directly from the system DLL: a
// multithreaded and a single-threaded device, each with an immediate and a deferred context, since each may run its own functions.
void installSystemHooks() {
    static std::atomic<bool> once{false};
    if (once.exchange(true)) return;
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    const std::wstring path = std::wstring(sys) + L"\\d3d11.dll";
    HMODULE m = LoadLibraryW(path.c_str());
    auto create = m ? reinterpret_cast<CreateDeviceFn>(GetProcAddress(m, "D3D11CreateDevice")) : nullptr;
    if (!create) { logLine("hooks: the system d3d11.dll gave no D3D11CreateDevice; nothing watched"); return; }
    const MH_STATUS init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) { logLine("hooks: MinHook would not start (%s)", MH_StatusToString(init)); return; }
    const UINT flagSets[2] = {0, D3D11_CREATE_DEVICE_SINGLETHREADED};
    const char* names[2][2] = {{"multithreaded immediate", "multithreaded deferred"}, {"single-threaded immediate", "single-threaded deferred"}};
    for (int f = 0; f < 2; ++f) {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        HRESULT hr = create(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flagSets[f], nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
        if (FAILED(hr)) hr = create(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flagSets[f], nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
        if (FAILED(hr) || !dev || !ctx) { logLine("hooks: no throwaway device for %s (0x%08lX)", names[f][0], static_cast<unsigned long>(hr)); continue; }
        detourContext(ctx, names[f][0]);
        ID3D11DeviceContext* deferred = nullptr;
        if (SUCCEEDED(dev->CreateDeferredContext(0, &deferred)) && deferred) {
            detourContext(deferred, names[f][1]);
            deferred->Release();
        }
        ctx->Release();
        dev->Release();
    }
    logLine("hooks: %d set(s) of system d3d11 functions detoured (throwaway devices released)", g_variantsUsed);
}

#include "fv_d3d12.h"

}  // namespace

// ---- exports -------------------------------------------------------------------------------------------------------------------------

#ifndef FV_STANDALONE_PAYLOAD
extern "C" HRESULT WINAPI FV_D3D11CreateDevice(IDXGIAdapter* adapter, D3D_DRIVER_TYPE type, HMODULE software, UINT flags,
                                               const D3D_FEATURE_LEVEL* levels, UINT count, UINT sdk, ID3D11Device** device,
                                               D3D_FEATURE_LEVEL* level, ID3D11DeviceContext** context) {
    ensureInit();
    if (!g_nextRuns) installSystemHooks();   // with edup-next drawing, D3D11 draws nothing: there is nothing to watch
    if (!g_nextCreateDevice) return E_FAIL;
    return g_nextCreateDevice(adapter, type, software, flags, levels, count, sdk, device, level, context);
}

extern "C" HRESULT WINAPI FV_D3D11CreateDeviceAndSwapChain(IDXGIAdapter* adapter, D3D_DRIVER_TYPE type, HMODULE software, UINT flags,
                                                           const D3D_FEATURE_LEVEL* levels, UINT count, UINT sdk,
                                                           const DXGI_SWAP_CHAIN_DESC* desc, IDXGISwapChain** swap, ID3D11Device** device,
                                                           D3D_FEATURE_LEVEL* level, ID3D11DeviceContext** context) {
    ensureInit();
    if (!g_nextRuns) installSystemHooks();   // with edup-next drawing, D3D11 draws nothing: there is nothing to watch
    if (!g_nextCreateDeviceAndSwapChain) return E_FAIL;
    return g_nextCreateDeviceAndSwapChain(adapter, type, software, flags, levels, count, sdk, desc, swap, device, level, context);
}

// As the game's d3d11.dll this module answers to that name for every caller in the process, so the system's other public exports
// (overlays and capture tools ask for the 11-on-12 one) are passed on too.
static FARPROC systemD3D11(const char* name) {
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    HMODULE m = LoadLibraryW((std::wstring(sys) + L"\\d3d11.dll").c_str());
    return m ? GetProcAddress(m, name) : nullptr;
}
extern "C" HRESULT WINAPI FV_D3D11On12CreateDevice(IUnknown* a, UINT b, const D3D_FEATURE_LEVEL* c, UINT d, IUnknown* const* e, UINT f, UINT g,
                                                   ID3D11Device** h, ID3D11DeviceContext** i, D3D_FEATURE_LEVEL* j) {
    using Fn = HRESULT(WINAPI*)(IUnknown*, UINT, const D3D_FEATURE_LEVEL*, UINT, IUnknown* const*, UINT, UINT, ID3D11Device**,
                                ID3D11DeviceContext**, D3D_FEATURE_LEVEL*);
    static const Fn fn = reinterpret_cast<Fn>(systemD3D11("D3D11On12CreateDevice"));
    return fn ? fn(a, b, c, d, e, f, g, h, i, j) : E_NOTIMPL;
}
extern "C" HRESULT WINAPI FV_DeviceFromDXGI(void* a, void** b) {
    using Fn = HRESULT(WINAPI*)(void*, void**);
    static const Fn fn = reinterpret_cast<Fn>(systemD3D11("CreateDirect3D11DeviceFromDXGIDevice"));
    return fn ? fn(a, b) : E_NOTIMPL;
}
extern "C" HRESULT WINAPI FV_SurfaceFromDXGI(void* a, void** b) {
    using Fn = HRESULT(WINAPI*)(void*, void**);
    static const Fn fn = reinterpret_cast<Fn>(systemD3D11("CreateDirect3D11SurfaceFromDXGISurface"));
    return fn ? fn(a, b) : E_NOTIMPL;
}

#endif  // !FV_STANDALONE_PAYLOAD

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = inst;
        DisableThreadLibraryCalls(inst);
        wchar_t path[MAX_PATH] = {};
        GetModuleFileNameW(inst, path, MAX_PATH);
        std::wstring p(path);
        const size_t slash = p.find_last_of(L"\\/");
        g_dir = slash == std::wstring::npos ? L"." : p.substr(0, slash);
        // edup-next makes its D3D11 device from the system DLL, so the exports above may never be called: start from here instead.
        // (The thread runs once the loader is done; nothing is loaded or hooked inside DllMain.)
        g_nextRuns = edupNextWillRun();
#ifdef FV_STANDALONE_PAYLOAD
        g_nextRuns = true;
#endif
        if (g_nextRuns)
            if (HANDLE t = CreateThread(nullptr, 0, start12, nullptr, 0, nullptr)) CloseHandle(t);
    }
    return TRUE;
}
