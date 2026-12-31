// Minimal winmm.dll pass-through loader for Flight Vector.
// Forwards every export of C:\Windows\System32\winmm.dll verbatim via x64 tail-jump stubs (exact names and ordinals),
// and loads flightvector.dll from this DLL's own directory once on a background thread (never under loader lock).
// If flightvector.dll is absent or fails to load, acts silently as a pure pass-through.
// Replaces the version.dll stub: the running game loaded C:\Windows\System32\VERSION.dll, not the copy beside the exe.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

extern "C" {

constexpr int kBaseOrdinal = 2;
constexpr int kExportCount = 181;
FARPROC g_realWinmmFns[kExportCount] = {};

static INIT_ONCE g_resolveOnce = INIT_ONCE_STATIC_INIT;
static INIT_ONCE g_payloadOnce = INIT_ONCE_STATIC_INIT;
static HMODULE g_self = nullptr;
static HMODULE g_realWinmm = nullptr;

static BOOL CALLBACK doResolve(PINIT_ONCE, PVOID, PVOID*) {
    wchar_t sysDir[MAX_PATH] = {};
    const UINT n = GetSystemDirectoryW(sysDir, MAX_PATH);
    if (n == 0 || n >= MAX_PATH - 16) return TRUE;
    wchar_t path[MAX_PATH + 32] = {};
    lstrcpynW(path, sysDir, MAX_PATH);
    lstrcatW(path, L"\\winmm.dll");
    // Full System32 path: never resolves back to this stub.
    g_realWinmm = LoadLibraryW(path);
    if (!g_realWinmm || g_realWinmm == g_self) { g_realWinmm = nullptr; return TRUE; }
    for (int i = 0; i < kExportCount; ++i) {
        g_realWinmmFns[i] = GetProcAddress(g_realWinmm, MAKEINTRESOURCEA(kBaseOrdinal + i));
    }
    return TRUE;
}

void fv_resolve_winmm_exports() {
    InitOnceExecuteOnce(&g_resolveOnce, doResolve, nullptr, nullptr);
}

static BOOL CALLBACK doLoadPayload(PINIT_ONCE, PVOID, PVOID*) {
    fv_resolve_winmm_exports();
    if (!g_self) return TRUE;
    wchar_t dir[MAX_PATH * 2] = {};
    DWORD len = GetModuleFileNameW(g_self, dir, MAX_PATH * 2 - 32);
    if (len == 0 || len >= MAX_PATH * 2 - 32) return TRUE;
    while (len > 0 && dir[len - 1] != L'\\' && dir[len - 1] != L'/') --len;
    dir[len] = L'\0';
    lstrcatW(dir, L"flightvector.dll");
    if (GetFileAttributesW(dir) != INVALID_FILE_ATTRIBUTES) {
        LoadLibraryW(dir);
    }
    return TRUE;
}

static DWORD WINAPI loadPayloadThread(LPVOID) {
    InitOnceExecuteOnce(&g_payloadOnce, doLoadPayload, nullptr, nullptr);
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = inst;
        DisableThreadLibraryCalls(inst);
        if (HANDLE t = CreateThread(nullptr, 0, loadPayloadThread, nullptr, 0, nullptr)) {
            CloseHandle(t);
        }
    }
    return TRUE;
}

}  // extern "C"
