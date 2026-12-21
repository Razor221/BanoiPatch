#include "Config.h"

#include <Windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {
    int g_Failures = 0;

    void Check(bool condition, const char* description) {
        if (condition) {
            std::printf("[PASS] %s\n", description);
        } else {
            std::printf("[FAIL] %s\n", description);
            ++g_Failures;
        }
    }

    std::wstring MakeTempIniPath(int id) {
        wchar_t tempDir[MAX_PATH] = {};
        const DWORD len = GetTempPathW(MAX_PATH, tempDir);
        if (len == 0 || len >= MAX_PATH) {
            return {};
        }

        wchar_t fileName[64] = {};
        swprintf_s(fileName, L"BorderlessDE_test_%lu_%d.ini", GetCurrentProcessId(), id);

        std::wstring full(tempDir, len);
        full.append(fileName);
        return full;
    }

    bool WriteUtf16Ini(const std::wstring& path, const wchar_t* content) {
        HANDLE hFile = CreateFileW(
            path.c_str(),
            GENERIC_WRITE,
            0,
            nullptr,
            CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
        if (hFile == INVALID_HANDLE_VALUE) {
            return false;
        }

        const wchar_t bom = 0xFEFF;
        DWORD written = 0;
        bool ok = WriteFile(hFile, &bom, sizeof(bom), &written, nullptr) != FALSE;
        const DWORD bytes = static_cast<DWORD>(std::wcslen(content) * sizeof(wchar_t));
        ok = ok && (WriteFile(hFile, content, bytes, &written, nullptr) != FALSE);
        CloseHandle(hFile);
        return ok;
    }

    void TestConfigParsing() {
        // 1. Missing INI -> defaults
        const std::wstring missingPath = MakeTempIniPath(1);
        DeleteFileW(missingPath.c_str());
        const auto defaults = Config::LoadFromFile(missingPath);
        Check(defaults.enabled == true, "Missing INI keeps Enabled=true default");
        Check(defaults.monitorIndex == 0, "Missing INI keeps MonitorIndex=0 default");
        Check(defaults.forceFlipModel == false, "Missing INI keeps ForceFlipModel=false default");
        Check(defaults.logging == true, "Missing INI keeps Logging=true default");

        // 2. Full [BorderlessDE] override
        const std::wstring fullPath = MakeTempIniPath(2);
        const bool wroteFull = WriteUtf16Ini(
            fullPath,
            L"[BorderlessDE]\r\n"
            L"Enabled=0\r\n"
            L"MonitorIndex=2\r\n"
            L"ForceFlipModel=1\r\n"
            L"Logging=0\r\n");
        Check(wroteFull, "Wrote full test INI");
        const auto full = Config::LoadFromFile(fullPath);
        DeleteFileW(fullPath.c_str());
        Check(full.enabled == false, "Full INI parses Enabled=0");
        Check(full.monitorIndex == 2, "Full INI parses MonitorIndex=2");
        Check(full.forceFlipModel == true, "Full INI parses ForceFlipModel=1");
        Check(full.logging == false, "Full INI parses Logging=0");

        // 3. Partial INI
        const std::wstring partialPath = MakeTempIniPath(3);
        const bool wrotePartial = WriteUtf16Ini(
            partialPath,
            L"[BorderlessDE]\r\n"
            L"MonitorIndex=1\r\n");
        Check(wrotePartial, "Wrote partial test INI");
        const auto partial = Config::LoadFromFile(partialPath);
        DeleteFileW(partialPath.c_str());
        Check(partial.enabled == true, "Partial INI keeps Enabled=true default");
        Check(partial.monitorIndex == 1, "Partial INI parses MonitorIndex=1");
        Check(partial.forceFlipModel == false, "Partial INI keeps ForceFlipModel=false default");
        Check(partial.logging == true, "Partial INI keeps Logging=true default");

        // 4. Negative & non-zero values
        const std::wstring clampPath = MakeTempIniPath(4);
        const bool wroteClamp = WriteUtf16Ini(
            clampPath,
            L"[BorderlessDE]\r\n"
            L"Enabled=2\r\n"
            L"MonitorIndex=-5\r\n");
        Check(wroteClamp, "Wrote clamp test INI");
        const auto clamped = Config::LoadFromFile(clampPath);
        DeleteFileW(clampPath.c_str());
        Check(clamped.enabled == true, "Enabled=2 evaluates to true");
        Check(clamped.monitorIndex == 0, "Negative MonitorIndex clamps to 0");

        // 5. Fallback [Settings] section
        const std::wstring fallbackPath = MakeTempIniPath(5);
        const bool wroteFallback = WriteUtf16Ini(
            fallbackPath,
            L"[Settings]\r\n"
            L"Enabled=0\r\n"
            L"MonitorIndex=3\r\n"
            L"ForceFlipModel=1\r\n"
            L"Logging=0\r\n");
        Check(wroteFallback, "Wrote fallback [Settings] test INI");
        const auto fallback = Config::LoadFromFile(fallbackPath);
        DeleteFileW(fallbackPath.c_str());
        Check(fallback.enabled == false, "Fallback [Settings] parses Enabled=0");
        Check(fallback.monitorIndex == 3, "Fallback [Settings] parses MonitorIndex=3");
        Check(fallback.forceFlipModel == true, "Fallback [Settings] parses ForceFlipModel=1");
        Check(fallback.logging == false, "Fallback [Settings] parses Logging=0");
    }

    bool StartsWithCaseInsensitive(const char* str, const char* prefix) {
        return _strnicmp(str, prefix, std::strlen(prefix)) == 0;
    }

    void TestBuiltDll(const wchar_t* dllPath) {
        HMODULE hMod = LoadLibraryExW(dllPath, nullptr, DONT_RESOLVE_DLL_REFERENCES);
        Check(hMod != nullptr, "LoadLibraryExW(DONT_RESOLVE_DLL_REFERENCES) succeeded");
        if (!hMod) {
            return;
        }

        const auto* base = reinterpret_cast<const uint8_t*>(hMod);
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        Check(dos->e_magic == IMAGE_DOS_SIGNATURE, "Valid DOS MZ signature");

        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        Check(nt->Signature == IMAGE_NT_SIGNATURE, "Valid PE signature");
        Check(nt->FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64, "PE Machine is AMD64 (0x8664)");
        Check(nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC, "PE OptionalHeader is PE32+ (0x20B)");

        // Verify export table
        const auto& expEntry = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
        Check(expEntry.VirtualAddress != 0 && expEntry.Size != 0, "Export directory present");
        if (expEntry.VirtualAddress != 0) {
            const auto* expDir = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(base + expEntry.VirtualAddress);
            const auto* funcs = reinterpret_cast<const DWORD*>(base + expDir->AddressOfFunctions);
            const auto* names = reinterpret_cast<const DWORD*>(base + expDir->AddressOfNames);
            const auto* nameOrds = reinterpret_cast<const WORD*>(base + expDir->AddressOfNameOrdinals);

            struct NamedExport {
                DWORD ordinal;
                const char* name;
            };
            const NamedExport requiredNamed[] = {
                { 2, "XInputGetState" },
                { 3, "XInputSetState" },
                { 4, "XInputGetCapabilities" },
                { 5, "XInputEnable" },
                { 6, "XInputGetDSoundAudioDeviceGuids" },
                { 7, "XInputGetBatteryInformation" },
                { 8, "XInputGetKeystroke" }
            };

            for (const auto& req : requiredNamed) {
                bool found = false;
                for (DWORD i = 0; i < expDir->NumberOfNames; ++i) {
                    const char* exportName = reinterpret_cast<const char*>(base + names[i]);
                    if (std::strcmp(exportName, req.name) == 0) {
                        const WORD funcIdx = nameOrds[i];
                        if (funcIdx < expDir->NumberOfFunctions &&
                            (expDir->Base + funcIdx) == req.ordinal &&
                            funcs[funcIdx] != 0)
                        {
                            found = true;
                        }
                        break;
                    }
                }
                char msg[128] = {};
                sprintf_s(msg, "Export @%lu %s present with non-zero RVA", req.ordinal, req.name);
                Check(found, msg);
            }

            const DWORD requiredOrdinals[] = { 100, 101, 102, 103 };
            for (const DWORD ord : requiredOrdinals) {
                bool found = false;
                if (ord >= expDir->Base) {
                    const DWORD idx = ord - expDir->Base;
                    if (idx < expDir->NumberOfFunctions && funcs[idx] != 0) {
                        found = true;
                    }
                }
                char msg[128] = {};
                sprintf_s(msg, "Ordinal export @%lu present with non-zero RVA", ord);
                Check(found, msg);
            }
        }

        // Verify static CRT (no dynamic MSVC redistributable DLL imports)
        const auto& impEntry = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        bool hasDynamicCrt = false;
        if (impEntry.VirtualAddress != 0) {
            const auto* impDesc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + impEntry.VirtualAddress);
            for (; impDesc->Name != 0; ++impDesc) {
                const char* dllName = reinterpret_cast<const char*>(base + impDesc->Name);
                std::printf("  Imported DLL: %s\n", dllName);
                if (StartsWithCaseInsensitive(dllName, "vcruntime") ||
                    StartsWithCaseInsensitive(dllName, "msvcp") ||
                    StartsWithCaseInsensitive(dllName, "msvcr") ||
                    StartsWithCaseInsensitive(dllName, "ucrtbase") ||
                    StartsWithCaseInsensitive(dllName, "api-ms-win-crt"))
                {
                    hasDynamicCrt = true;
                }
            }
        }
        Check(!hasDynamicCrt, "No dynamic MSVC CRT dependencies (static /MT verified)");

        FreeLibrary(hMod);
    }
}

int wmain(int argc, wchar_t* argv[]) {
    std::printf("=== BorderlessDE Automated Tests ===\n");
    TestConfigParsing();

    if (argc >= 2 && argv[1] && argv[1][0] != L'\0') {
        TestBuiltDll(argv[1]);
    } else {
        Check(false, "DLL path argument provided");
    }

    if (g_Failures == 0) {
        std::printf("=== ALL TESTS PASSED ===\n");
        return 0;
    }

    std::printf("=== %d TEST(S) FAILED ===\n", g_Failures);
    return 1;
}
