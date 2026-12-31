// Verifies that our version.dll stub exports all 17 System32\version.dll functions
// with exact names and ordinals, acts as a pure pass-through when flightvector.dll is absent,
// and returns identical results for GetFileVersionInfoSizeW / GetFileVersionInfoW / VerQueryValueW / VerLanguageNameW.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <vector>
#include <string>

static int g_failures = 0;
static void check(bool ok, const char* msg) {
    if (!ok) {
        std::printf("FAIL: %s\n", msg);
        ++g_failures;
    } else {
        std::printf("  ok: %s\n", msg);
    }
}

using FnGetSizeW = DWORD(WINAPI*)(LPCWSTR, LPDWORD);
using FnGetInfoW = BOOL(WINAPI*)(LPCWSTR, DWORD, DWORD, LPVOID);
using FnQueryW   = BOOL(WINAPI*)(LPCVOID, LPCWSTR, LPVOID*, PUINT);
using FnLangW    = DWORD(WINAPI*)(DWORD, LPWSTR, DWORD);

int main() {
    wchar_t tmpDir[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmpDir);
    std::wstring isoDir = std::wstring(tmpDir) + L"fv_version_proxy_test_iso";
    CreateDirectoryW(isoDir.c_str(), nullptr);
    std::wstring dstDll = isoDir + L"\\version.dll";
    DeleteFileW((isoDir + L"\\flightvector.dll").c_str());
    check(CopyFileW(L"version.dll", dstDll.c_str(), FALSE) != 0, "copied built version.dll to isolated folder without flightvector.dll");

    HMODULE stub = LoadLibraryW(dstDll.c_str());
    check(stub != nullptr, "stub version.dll loads cleanly without flightvector.dll");

    wchar_t sysDir[MAX_PATH] = {};
    GetSystemDirectoryW(sysDir, MAX_PATH);
    std::wstring realPath = std::wstring(sysDir) + L"\\version.dll";
    HMODULE real = LoadLibraryW(realPath.c_str());
    check(real != nullptr, "System32\\version.dll loaded for comparison");
    check(stub != real, "stub and System32\\version.dll are distinct modules");

    const char* const names[17] = {
        "GetFileVersionInfoA",
        "GetFileVersionInfoByHandle",
        "GetFileVersionInfoExA",
        "GetFileVersionInfoExW",
        "GetFileVersionInfoSizeA",
        "GetFileVersionInfoSizeExA",
        "GetFileVersionInfoSizeExW",
        "GetFileVersionInfoSizeW",
        "GetFileVersionInfoW",
        "VerFindFileA",
        "VerFindFileW",
        "VerInstallFileA",
        "VerInstallFileW",
        "VerLanguageNameA",
        "VerLanguageNameW",
        "VerQueryValueA",
        "VerQueryValueW",
    };

    bool allResolved = true;
    for (int i = 0; i < 17; ++i) {
        FARPROC byName = GetProcAddress(stub, names[i]);
        FARPROC byOrd  = GetProcAddress(stub, MAKEINTRESOURCEA(i + 1));
        FARPROC realFn = GetProcAddress(real, names[i]);
        if (!byName || !byOrd || byName != byOrd || !realFn) {
            std::printf("  MISMATCH export #%d (%s): byName=%p byOrd=%p real=%p\n", i + 1, names[i], byName, byOrd, realFn);
            allResolved = false;
        }
    }
    check(allResolved, "all 17 exports resolve by exact name and exact ordinal (1..17)");

    std::wstring target = std::wstring(sysDir) + L"\\kernel32.dll";
    auto sSize = reinterpret_cast<FnGetSizeW>(GetProcAddress(stub, "GetFileVersionInfoSizeW"));
    auto sInfo = reinterpret_cast<FnGetInfoW>(GetProcAddress(stub, "GetFileVersionInfoW"));
    auto sQry  = reinterpret_cast<FnQueryW>(GetProcAddress(stub, "VerQueryValueW"));
    auto sLang = reinterpret_cast<FnLangW>(GetProcAddress(stub, "VerLanguageNameW"));

    auto rSize = reinterpret_cast<FnGetSizeW>(GetProcAddress(real, "GetFileVersionInfoSizeW"));
    auto rInfo = reinterpret_cast<FnGetInfoW>(GetProcAddress(real, "GetFileVersionInfoW"));
    auto rQry  = reinterpret_cast<FnQueryW>(GetProcAddress(real, "VerQueryValueW"));
    auto rLang = reinterpret_cast<FnLangW>(GetProcAddress(real, "VerLanguageNameW"));

    DWORD h1 = 99, h2 = 99;
    DWORD szStub = sSize(target.c_str(), &h1);
    DWORD szReal = rSize(target.c_str(), &h2);
    check(szStub > 0 && szStub == szReal && h1 == h2, "GetFileVersionInfoSizeW returns identical size and handle");

    std::vector<BYTE> bufStub(szStub, 0), bufReal(szReal, 0);
    BOOL okStub = sInfo(target.c_str(), 0, szStub, bufStub.data());
    BOOL okReal = rInfo(target.c_str(), 0, szReal, bufReal.data());
    check(okStub && okReal && bufStub == bufReal, "GetFileVersionInfoW returns byte-for-byte identical version block");

    VS_FIXEDFILEINFO* ffiStub = nullptr; UINT lenStub = 0;
    VS_FIXEDFILEINFO* ffiReal = nullptr; UINT lenReal = 0;
    BOOL qStub = sQry(bufStub.data(), L"\\", reinterpret_cast<LPVOID*>(&ffiStub), &lenStub);
    BOOL qReal = rQry(bufReal.data(), L"\\", reinterpret_cast<LPVOID*>(&ffiReal), &lenReal);
    check(qStub && qReal && lenStub == lenReal && lenStub == sizeof(VS_FIXEDFILEINFO) &&
          std::memcmp(ffiStub, ffiReal, sizeof(VS_FIXEDFILEINFO)) == 0,
          "VerQueryValueW returns identical VS_FIXEDFILEINFO");

    wchar_t lStub[128] = {}, lReal[128] = {};
    DWORD lnStub = sLang(0x0409, lStub, 128);
    DWORD lnReal = rLang(0x0409, lReal, 128);
    check(lnStub > 0 && lnStub == lnReal && std::wcscmp(lStub, lReal) == 0,
          "VerLanguageNameW returns identical language name");

    FreeLibrary(stub);
    FreeLibrary(real);
    DeleteFileW(dstDll.c_str());
    RemoveDirectoryW(isoDir.c_str());

    if (g_failures) {
        std::printf("FAILED (%d failures)\n", g_failures);
        return 1;
    }
    std::printf("ALL version.dll PROXY TESTS PASSED\n");
    return 0;
}
