// A stand-in for a game drawn by a D3D12 renderer, to test the DLL's D3D12 reader outside the game (software adapter, nothing presented).
// Beside the exe: the DLL as d3d11.dll, flight_vector.ini with [publish] mapping = Local\FV_Test_<mode>, an empty XINPUT9_1_0.dll file and an
// edup-next-dxil folder. Usage: fv_d3d12_test root|table|copy|none|stop|rebase|hitch|zoom
// stop: brakes to a standstill at 4 s. rebase: the world's origin moves to the ship every 1.3 s, as Elite's does every 5 km.
// hitch: a frame takes 60 ms every 0.7 s. zoom: the view narrows quickly and widens again, as when a panel is looked at.
// The camera flies at 220 m/s along a fixed line while it yaws; each frame binds thousands of decoys and a square reflection view.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <timeapi.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include "fv_core.h"
#define OK(x) do { HRESULT h_ = (x); if (FAILED(h_)) { std::printf("FAIL line %d hr=0x%08lX\n", __LINE__, h_); return 2; } } while (0)

static double now() { LARGE_INTEGER f, t; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t); return double(t.QuadPart) / double(f.QuadPart); }

static void writeCamera(uint8_t* cb, const float r[3], const float u[3], const float f[3], const float eye[3], float fx, float fy) {
    fv::Camera c;
    for (int i = 0; i < 3; ++i) { c.right[i] = r[i]; c.up[i] = u[i]; c.forward[i] = f[i]; c.eye[i] = eye[i]; }
    c.fx = fx; c.fy = fy; c.cx = 0.0004f; c.cy = -0.0003f;
    float rows[6][4];
    fv::rowsFromCamera(c, rows);
    rows[3][2] = 0.1f;                                       // the near term every real camera has
    std::memcpy(cb + fv::kClipFirstRow * 16, rows, sizeof(rows));
}

int main(int argc, char** argv) {
    const char* mode = argc > 1 ? argv[1] : "root";
    // The modes with events run at a player's 120 frames a second (the event tests depend on how far the ship moves in one).
    const bool events = !std::strcmp(mode, "rebase") || !std::strcmp(mode, "hitch") || !std::strcmp(mode, "zoom");
    if (events) timeBeginPeriod(1);
    const double period = events ? 1.0 / 120 : 1.0 / 60;
    // The import that loads the DLL under test, as the game's does (never called: edup-next makes its D3D11 device from the system DLL).
    volatile auto keep = &D3D11CreateDevice; (void)keep;
    WNDCLASSW wc{}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"FvMockWindow";
    RegisterClassW(&wc);
    HWND w = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName, L"fv mock", WS_POPUP, 0, 0, 344, 144, nullptr, nullptr, wc.hInstance, nullptr);
    SetWindowPos(w, HWND_BOTTOM, 0, 0, 344, 144, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    Sleep(600);

    HMODULE m = LoadLibraryW(L"d3d12.dll"), g = LoadLibraryW(L"dxgi.dll");
    auto create = reinterpret_cast<decltype(&D3D12CreateDevice)>(GetProcAddress(m, "D3D12CreateDevice"));
    auto factoryFn = reinterpret_cast<decltype(&CreateDXGIFactory1)>(GetProcAddress(g, "CreateDXGIFactory1"));
    auto serialize = reinterpret_cast<decltype(&D3D12SerializeRootSignature)>(GetProcAddress(m, "D3D12SerializeRootSignature"));
    IDXGIFactory4* fac; OK(factoryFn(IID_PPV_ARGS(&fac)));
    IDXGIAdapter* warp; OK(fac->EnumWarpAdapter(IID_PPV_ARGS(&warp)));
    ID3D12Device* dev; OK(create(warp, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev)));
    D3D12_COMMAND_QUEUE_DESC qd{}; ID3D12CommandQueue* q; OK(dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&q)));
    ID3D12CommandAllocator* al[3]; for (auto& a : al) OK(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&a)));
    ID3D12GraphicsCommandList* cl; OK(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, al[0], nullptr, IID_PPV_ARGS(&cl))); cl->Close();
    ID3D12Fence* fence; OK(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    D3D12_ROOT_PARAMETER rp[4]{};
    for (int i = 0; i < 4; ++i) { rp[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; rp[i].Descriptor.ShaderRegister = i; }
    D3D12_ROOT_SIGNATURE_DESC rsd{4, rp, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ID3DBlob *blob, *err = nullptr; OK(serialize(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err));
    ID3D12RootSignature* rs; OK(dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&rs)));
    D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 16, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    ID3D12DescriptorHeap* heap; OK(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&heap)));

    // One persistently mapped upload ring, placed in a heap as a renderer would, three frames long; and a default-heap twin for "copy".
    const UINT64 frameBytes = 4u << 20;
    D3D12_HEAP_DESC hpd{}; hpd.SizeInBytes = frameBytes * 3; hpd.Properties.Type = D3D12_HEAP_TYPE_UPLOAD; hpd.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
    ID3D12Heap* uh; OK(dev->CreateHeap(&hpd, IID_PPV_ARGS(&uh)));
    D3D12_RESOURCE_DESC rd{}; rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; rd.Width = frameBytes * 3; rd.Height = rd.DepthOrArraySize = rd.MipLevels = 1;
    rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ID3D12Resource *up, *def; OK(dev->CreatePlacedResource(uh, 0, &rd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&up)));
    D3D12_HEAP_PROPERTIES dp{}; dp.Type = D3D12_HEAP_TYPE_DEFAULT;
    OK(dev->CreateCommittedResource(&dp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&def)));
    uint8_t* cpu; OK(up->Map(0, nullptr, reinterpret_cast<void**>(&cpu)));

    // A buffer the renderer mapped and then released, whose address is still bound now and then.
    // Its memory is our own, so that freeing it is certain (the runtime may keep a released buffer's memory for a while).
    void* own = VirtualAlloc(nullptr, 1u << 20, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    ID3D12Device3* dev3; OK(dev->QueryInterface(IID_PPV_ARGS(&dev3)));
    ID3D12Heap* gh; OK(dev3->OpenExistingHeapFromAddress(own, IID_PPV_ARGS(&gh)));
    D3D12_RESOURCE_DESC gd = rd; gd.Width = 1u << 20; gd.Flags = D3D12_RESOURCE_FLAG_ALLOW_CROSS_ADAPTER;
    ID3D12Resource* gone; void* goneCpu; OK(dev->CreatePlacedResource(gh, 0, &gd, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&gone)));
    OK(gone->Map(0, nullptr, &goneCpu));
    const UINT64 goneVa = gone->GetGPUVirtualAddress(); gone->Release(); gh->Release();
    VirtualFree(own, 0, MEM_RELEASE);

    const float dir[3] = {0.36f, 0.48f, 0.8f};
    const double t0 = now();
    UINT64 frame = 0; double worst = 0, worstSpeed = 0, maxMs = 0, sumMs = 0; int checked = 0, missing = 0;
    HANDLE shm = nullptr; const fv::Frame* view = nullptr;
    while (now() - t0 < 6.0) {
        MSG msg; while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        const int k = int(frame % 3);
        const UINT64 done = frame >= 3 ? frame - 2 : 0;
        if (fence->GetCompletedValue() < done) { fence->SetEventOnCompletion(done, ev); WaitForSingleObject(ev, 2000); }
        OK(al[k]->Reset()); OK(cl->Reset(al[k], nullptr)); cl->SetGraphicsRootSignature(rs);
        const double t = now() - t0;
        const float a = float(0.35 * std::sin(t));
        const float r[3] = {std::cos(a), 0, -std::sin(a)}, u[3] = {0, 1, 0}, f[3] = {std::sin(a), 0, std::cos(a)};
        const bool stop = !std::strcmp(mode, "stop");
        const double b = std::min(std::max(t - 3.0, 0.0), 1.0);   // braking from 3 s to 4 s
        const double way = !stop ? 220 * t : 220 * (std::min(t, 3.0) + b - b * b / 2);
        // "stop" comes to rest 12 m from the world's origin, as a ship does right after loading in.
        float eye[3] = {float((stop ? 0.57 - 770 * dir[0] : 1000) + dir[0] * way), float((stop ? -8.02 - 770 * dir[1] : -300) + dir[1] * way),
                              float((stop ? 9.04 - 770 * dir[2] : 50) + dir[2] * way)};
        const bool rebase = !std::strcmp(mode, "rebase"), hitch = !std::strcmp(mode, "hitch"), zooms = !std::strcmp(mode, "zoom");
        if (rebase) {
            static float origin[3] = {0, 0, 0}; static int shifts = 0;
            if (int(t / 1.3) != shifts) { shifts = int(t / 1.3); for (int i = 0; i < 3; ++i) origin[i] = eye[i] - 5.0f; }
            for (int i = 0; i < 3; ++i) eye[i] = eye[i] - origin[i] + (shifts ? 0.0f : 2800.0f);
        }
        static float past[4096][3]; static float pastA[4096];
        std::memcpy(past[frame % 4096], eye, sizeof(eye)); pastA[frame % 4096] = a;
        const double in = std::fmod(t, 1.5);                     // zoom: narrower between 0.5 and 1.2 s of every 1.5
        const double narrow = zooms ? std::min(std::max(std::min((in - 0.5) / 0.15, (1.35 - in) / 0.15), 0.0), 1.0) : 0.0;
        const float zoom = float(1.51 * (1.0 + 0.04 * std::sin(1.3 * t)) * (1.0 + 0.25 * narrow));   // the game's view widens and narrows a little
        uint8_t* base = cpu + k * frameBytes;
        // The camera's place in the ring moves from frame to frame.
        const UINT64 sceneAt = 512 * 1024 + (frame * 37 % 200) * 8192, cubeAt = sceneAt + 8192;
        // A side panel opening (live 2026-12-26): for some frames most of the drawing uses a view measured from the cockpit, same direction.
        static const float local[3][3] = {{0, -2, 0}, {0.5f, 0, 0}, {0, 0, 1.032f}};
        const bool panel = stop && t > 4.5 && (frame / 10) % 2;
        writeCamera(base + sceneAt, r, u, f, panel ? local[(frame / 20) % 3] : eye, zoom * 144 / 344, zoom);
        for (int j = 0; j < 12; ++j) std::memcpy(base + 2560 * 1024 + j * 8192, base + sceneAt, 5376);   // most of the frame uses it, from its own copies
        // One leftover: the camera of a while ago, still in recycled memory whose address is already bound for a list being recorded.
        const UINT64 staleAt = 3072 * 1024;
        if (frame > 90) {
            const UINT64 o = (frame - 40 - (frame * 13) % 50) % 4096;
            const float oa = pastA[o], or_[3] = {std::cos(oa), 0, -std::sin(oa)}, of[3] = {std::sin(oa), 0, std::cos(oa)};
            writeCamera(base + staleAt, or_, u, of, past[o], 1.51f * 144 / 344, 1.51f);
        } else std::memset(base + staleAt, 0, 5376);
        const float ex[3] = {1, 0, 0}, ey[3] = {0, 1, 0}, ez[3] = {0, 0, 1};
        writeCamera(base + cubeAt, ex, ey, ez, eye, 1.0f, 1.0f);
        const float zero[3] = {0, 0, 0};                    // an overlay view: the window's shape, narrower, at the origin
        writeCamera(base + cubeAt + 8192, r, u, f, zero, 1.87f * 144 / 344, 1.87f);
        const float half[3] = {0.5f, 0, 0};                 // rows that only look like a camera, almost infinitely wide (seen live)
        writeCamera(base + cubeAt + 16384, ez, ey, ex, half, 0.02f * 144 / 344, 0.02f);
        const bool copy = !std::strcmp(mode, "copy"), table = !std::strcmp(mode, "table"), none = !std::strcmp(mode, "none");
        const UINT64 va = (copy ? def : up)->GetGPUVirtualAddress() + k * frameBytes;
        for (int i = 0; i < 3000; ++i) {
            if (i == 1050) cl->SetGraphicsRootConstantBufferView(1, goneVa + (frame % 100) * 4096);
            if (i == 1100) cl->SetGraphicsRootConstantBufferView(3, va + cubeAt + 8192);
            if (i == 1150) cl->SetGraphicsRootConstantBufferView(1, va + cubeAt + 16384);
            if (i == 1200) cl->SetGraphicsRootConstantBufferView(1, va + cubeAt);
            if (i == 900 && !none && frame % 3 == 0) cl->SetGraphicsRootConstantBufferView(1, va + staleAt);
            if (i >= 1500 && i % 5 == 0 && !table && !none) cl->SetGraphicsRootConstantBufferView(1, i % 2 ? va + sceneAt : va + 2560 * 1024 + (i / 10 % 12) * 8192);
            cl->SetGraphicsRootConstantBufferView(2, va + UINT64(i % 1500) * 256);
        }
        if (table) {
            D3D12_CONSTANT_BUFFER_VIEW_DESC cd{va + sceneAt, 5376};
            D3D12_CPU_DESCRIPTOR_HANDLE hnd = heap->GetCPUDescriptorHandleForHeapStart();
            dev->CreateConstantBufferView(&cd, hnd);
            for (int j = 0; j < 12; ++j) {
                hnd.ptr += dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                cd.BufferLocation = va + 2560 * 1024 + j * 8192;
                dev->CreateConstantBufferView(&cd, hnd);
            }
        }
        if (copy) cl->CopyBufferRegion(def, k * frameBytes, up, k * frameBytes, frameBytes);
        OK(cl->Close());
        ID3D12CommandList* lists[] = {cl};
        const double e0 = now();
        q->ExecuteCommandLists(1, lists);
        const double ms = (now() - e0) * 1000; sumMs += ms; if (ms > maxMs) maxMs = ms;
        q->Signal(fence, ++frame);
        if (!view && (shm = OpenFileMappingA(FILE_MAP_READ, FALSE, (std::string("Local\\FV_Test_") + mode).c_str())) != nullptr) view = static_cast<const fv::Frame*>(MapViewOfFile(shm, FILE_MAP_READ, 0, 0, sizeof(fv::Frame)));
        if (stop) { if (t > 4.4) { ++checked; if (view && view->speed > worstSpeed) worstSpeed = view->speed; } }
        else if (t > 2.5) {                                      // settled: what is published against what was flown
            if (!view || !(view->flags & fv::kFlagVelocity)) ++missing;
            else {
                const float want[3] = {fv::dot3(dir, r), fv::dot3(dir, u), fv::dot3(dir, f)};
                const double deg = fv::angleDeg(want, view->view), ds = std::fabs(view->speed - 220.0);
                if (deg > worst) worst = deg;
                if (ds > worstSpeed) worstSpeed = ds;
                ++checked;
            }
        }
        const double left = (hitch && frame % 84 == 0 ? 0.06 : period) - (now() - t0 - t); if (left > 0) Sleep(DWORD(left * 1000));
    }
    fence->SetEventOnCompletion(frame, ev); WaitForSingleObject(ev, 2000);
    const HRESULT removed = dev->GetDeviceRemovedReason();
    const bool none = !std::strcmp(mode, "none");
    // (at an event a frame or five are held, during which the view goes on turning)
    const bool pass = SUCCEEDED(removed) && (!std::strcmp(mode, "stop") ? view && checked > 50 && worstSpeed < 10.0 : none ? checked == 0 : checked > 100 && missing == 0 && worst < (events ? 4.0 : 2.0) && worstSpeed < (events ? 25.0 : 6.0));
    std::printf("%s %-5s frames=%llu checked=%d missing=%d worst direction=%.2f deg worst speed error=%.1f m/s submit avg=%.3f max=%.2f ms device=%s\n",
                pass ? "PASS" : "FAIL", mode, frame, checked, missing, worst, worstSpeed, sumMs / double(frame), maxMs, SUCCEEDED(removed) ? "ok" : "REMOVED");
    return pass ? 0 : 1;
}
