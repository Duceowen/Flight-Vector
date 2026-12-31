// Verifies the winmm.dll stub: loads it from an isolated folder (flightvector.dll absent, then present),
// checks every export of System32\winmm.dll resolves by exact name and exact ordinal, and checks that
// side-effect-free winmm calls return identical results through the stub and through System32\winmm.dll.
// Also checks a child process that statically imports WINMM.dll picks up a winmm.dll beside its exe.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <cstdio>
#include <cstring>
#include <string>
#include "fv_winmm_exports.inc"

static int g_failures = 0;
static void check(bool ok, const char* msg) {
    std::printf(ok ? "  ok: %s\n" : "FAIL: %s\n", msg);
    if (!ok) ++g_failures;
}

static std::wstring modulePath(HMODULE m) {
    wchar_t buf[MAX_PATH * 2] = {};
    GetModuleFileNameW(m, buf, MAX_PATH * 2);
    return buf;
}

// Child mode: the exe imports WINMM.dll statically (timeGetTime). Print which winmm.dll got loaded.
static int child() {
    volatile DWORD t = timeGetTime();
    (void)t;
    HMODULE m = GetModuleHandleW(L"winmm.dll");
    std::wstring p = modulePath(m);
    std::wprintf(L"%s\n", p.c_str());
    for (int i = 0; i < 100 && !GetModuleHandleW(L"flightvector.dll"); ++i) Sleep(50);
    HMODULE fv = GetModuleHandleW(L"flightvector.dll");
    std::wprintf(L"flightvector: %s\n", fv ? modulePath(fv).c_str() : L"(not loaded)");
    return 0;
}

static std::wstring runChild(const std::wstring& exe) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    CreatePipe(&rd, &wr, &sa, 0);
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr;
    si.hStdError = wr;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"\"" + exe + L"\" --child";
    std::wstring out;
    if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(wr);
        char buf[1024];
        DWORD n = 0;
        std::string bytes;
        while (ReadFile(rd, buf, sizeof(buf), &n, nullptr) && n) bytes.append(buf, n);
        WaitForSingleObject(pi.hProcess, 20000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        int wlen = MultiByteToWideChar(CP_ACP, 0, bytes.c_str(), (int)bytes.size(), nullptr, 0);
        out.resize(wlen);
        MultiByteToWideChar(CP_ACP, 0, bytes.c_str(), (int)bytes.size(), out.data(), wlen);
    } else {
        CloseHandle(wr);
    }
    CloseHandle(rd);
    return out;
}

int wmain(int argc, wchar_t** argv) {
    if (argc > 1 && std::wcscmp(argv[1], L"--child") == 0) return child();

    wchar_t tmp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp);
    std::wstring iso = std::wstring(tmp) + L"fv_winmm_proxy_test_iso";
    CreateDirectoryW(iso.c_str(), nullptr);
    std::wstring stubPath = iso + L"\\winmm.dll";
    std::wstring fvPath = iso + L"\\flightvector.dll";
    DeleteFileW(fvPath.c_str());
    check(CopyFileW(L"winmm.dll", stubPath.c_str(), FALSE) != 0, "copied built winmm.dll to an isolated folder without flightvector.dll");

    HMODULE stub = LoadLibraryW(stubPath.c_str());
    check(stub != nullptr, "stub winmm.dll loads cleanly without flightvector.dll");
    Sleep(500);
    // (The test exe itself statically imports WINMM.dll, so a stub beside it would already be loaded here;
    //  the pure pass-through case is checked in the child process below.)

    wchar_t sysDir[MAX_PATH] = {};
    GetSystemDirectoryW(sysDir, MAX_PATH);
    std::wstring realPath = std::wstring(sysDir) + L"\\winmm.dll";
    HMODULE real = LoadLibraryW(realPath.c_str());
    check(real != nullptr && stub != real, "stub and System32\\winmm.dll are distinct modules");
    check(_wcsicmp(modulePath(stub).c_str(), stubPath.c_str()) == 0, "the loaded stub is the isolated copy");

    const int n = (int)(sizeof(kWinmmExports) / sizeof(kWinmmExports[0]));
    int bad = 0, named = 0;
    for (int i = 0; i < n; ++i) {
        const WinmmExport& e = kWinmmExports[i];
        FARPROC sOrd = GetProcAddress(stub, MAKEINTRESOURCEA(e.ordinal));
        FARPROC rOrd = GetProcAddress(real, MAKEINTRESOURCEA(e.ordinal));
        bool ok = sOrd && rOrd;
        if (e.name) {
            ++named;
            FARPROC sName = GetProcAddress(stub, e.name);
            FARPROC rName = GetProcAddress(real, e.name);
            ok = ok && sName == sOrd && rName == rOrd;
        }
        if (!ok) {
            std::printf("  MISMATCH ordinal %d (%s)\n", e.ordinal, e.name ? e.name : "[NONAME]");
            ++bad;
        }
    }
    std::printf("  checked %d ordinals (%d named)\n", n, named);
    check(bad == 0 && n == 181, "all 181 exports resolve by exact ordinal (2..182) and all 180 names match their ordinal");

    // Identical results: compare return values of calls that only query state.
    auto sTime = reinterpret_cast<DWORD(WINAPI*)()>(GetProcAddress(stub, "timeGetTime"));
    auto rTime = reinterpret_cast<DWORD(WINAPI*)()>(GetProcAddress(real, "timeGetTime"));
    DWORD a = sTime(), b = rTime();
    check(b >= a && b - a < 1000, "timeGetTime agrees through the stub");
    auto sVer = reinterpret_cast<UINT(WINAPI*)()>(GetProcAddress(stub, "mmsystemGetVersion"));
    auto rVer = reinterpret_cast<UINT(WINAPI*)()>(GetProcAddress(real, "mmsystemGetVersion"));
    check(sVer() == rVer() && sVer() != 0, "mmsystemGetVersion identical");
    auto sWo = reinterpret_cast<UINT(WINAPI*)()>(GetProcAddress(stub, "waveOutGetNumDevs"));
    auto rWo = reinterpret_cast<UINT(WINAPI*)()>(GetProcAddress(real, "waveOutGetNumDevs"));
    check(sWo() == rWo(), "waveOutGetNumDevs identical");
    auto sWi = reinterpret_cast<UINT(WINAPI*)()>(GetProcAddress(stub, "waveInGetNumDevs"));
    auto rWi = reinterpret_cast<UINT(WINAPI*)()>(GetProcAddress(real, "waveInGetNumDevs"));
    check(sWi() == rWi(), "waveInGetNumDevs identical");
    auto sMo = reinterpret_cast<UINT(WINAPI*)()>(GetProcAddress(stub, "midiOutGetNumDevs"));
    auto rMo = reinterpret_cast<UINT(WINAPI*)()>(GetProcAddress(real, "midiOutGetNumDevs"));
    check(sMo() == rMo(), "midiOutGetNumDevs identical");
    auto sJoy = reinterpret_cast<UINT(WINAPI*)()>(GetProcAddress(stub, "joyGetNumDevs"));
    auto rJoy = reinterpret_cast<UINT(WINAPI*)()>(GetProcAddress(real, "joyGetNumDevs"));
    check(sJoy() == rJoy(), "joyGetNumDevs identical");
    auto sCaps = reinterpret_cast<MMRESULT(WINAPI*)(LPTIMECAPS, UINT)>(GetProcAddress(stub, "timeGetDevCaps"));
    auto rCaps = reinterpret_cast<MMRESULT(WINAPI*)(LPTIMECAPS, UINT)>(GetProcAddress(real, "timeGetDevCaps"));
    TIMECAPS ca{}, cb{};
    MMRESULT ra = sCaps(&ca, sizeof(ca)), rb = rCaps(&cb, sizeof(cb));
    check(ra == rb && ca.wPeriodMin == cb.wPeriodMin && ca.wPeriodMax == cb.wPeriodMax, "timeGetDevCaps identical");
    auto sVol = reinterpret_cast<MMRESULT(WINAPI*)(UINT_PTR, LPDWORD)>(GetProcAddress(stub, "waveOutGetVolume"));
    auto rVol = reinterpret_cast<MMRESULT(WINAPI*)(UINT_PTR, LPDWORD)>(GetProcAddress(real, "waveOutGetVolume"));
    DWORD va = 0, vb = 1;
    MMRESULT vra = sVol((UINT_PTR)WAVE_MAPPER, &va), vrb = rVol((UINT_PTR)WAVE_MAPPER, &vb);
    check(vra == vrb && va == vb, "waveOutGetVolume identical");
    // Ordinal 2 (no name) aliases PlaySound (ordinal 10): both must reach the real PlaySound.
    FARPROC o2 = GetProcAddress(stub, MAKEINTRESOURCEA(2));
    FARPROC o10 = GetProcAddress(stub, MAKEINTRESOURCEA(10));
    check(o2 && o10, "ordinal 2 (no name) and PlaySound @10 both resolve");
    auto sPs2 = reinterpret_cast<BOOL(WINAPI*)(LPCWSTR, HMODULE, DWORD)>(o2);
    auto rPs = reinterpret_cast<BOOL(WINAPI*)(LPCWSTR, HMODULE, DWORD)>(GetProcAddress(real, MAKEINTRESOURCEA(2)));
    BOOL p1 = sPs2(nullptr, nullptr, SND_PURGE), p2 = rPs(nullptr, nullptr, SND_PURGE);
    check(p1 == p2, "ordinal 2 alias behaves like System32's");

    FreeLibrary(stub);

    // Static import: a child exe that imports WINMM.dll, run from a folder holding the stub and flightvector.dll.
    wchar_t self[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, self, MAX_PATH * 2);
    std::wstring childExe = iso + L"\\fv_winmm_child.exe";
    CopyFileW(self, childExe.c_str(), FALSE);
    std::wstring r1 = runChild(childExe);
    std::wprintf(L"  child without flightvector.dll:\n%s", r1.c_str());
    check(r1.find(stubPath) != std::wstring::npos || r1.find(iso + L"\\WINMM.dll") != std::wstring::npos ||
          r1.find(iso) != std::wstring::npos, "a static WINMM.dll import loads winmm.dll from the exe's own folder");

    if (CopyFileW(L"flightvector.dll", fvPath.c_str(), FALSE)) {
        std::wstring r2 = runChild(childExe);
        std::wprintf(L"  child with flightvector.dll:\n%s", r2.c_str());
        check(r2.find(L"flightvector: (not loaded)") == std::wstring::npos && r2.find(L"flightvector:") != std::wstring::npos,
              "the stub's background thread loads flightvector.dll from its own folder");
    } else {
        check(false, "flightvector.dll available beside the test");
    }

    DeleteFileW(childExe.c_str());
    DeleteFileW(fvPath.c_str());
    DeleteFileW(stubPath.c_str());
    RemoveDirectoryW(iso.c_str());

    if (g_failures) {
        std::printf("FAILED (%d failures)\n", g_failures);
        return 1;
    }
    std::printf("ALL winmm.dll PROXY TESTS PASSED\n");
    return 0;
}
