#include "Config.h"

#include <cerrno>
#include <climits>
#include <cwchar>
#include <cwctype>
#include <vector>

namespace {
    constexpr wchar_t kPrimarySection[]  = L"BorderlessDE";
    constexpr wchar_t kFallbackSection[] = L"Settings";
    constexpr wchar_t kMissingSentinel[] = L"__BORDERLESSDE_MISSING__";

    Config::Settings g_Settings{};
    std::wstring g_BaseDirectory;

    bool TryParseInt(const wchar_t* text, int& outValue) {
        if (!text || *text == L'\0') {
            return false;
        }

        errno = 0;
        wchar_t* end = nullptr;
        const long parsed = std::wcstol(text, &end, 10);
        if (end == text || errno == ERANGE || parsed < INT_MIN || parsed > INT_MAX) {
            return false;
        }

        while (*end != L'\0' && std::iswspace(static_cast<wint_t>(*end))) {
            ++end;
        }
        if (*end != L'\0') {
            return false;
        }

        outValue = static_cast<int>(parsed);
        return true;
    }

    int ReadIniInt(const wchar_t* key, int defaultValue, const std::wstring& iniPath) {
        wchar_t buffer[128] = {};
        GetPrivateProfileStringW(
            kPrimarySection,
            key,
            kMissingSentinel,
            buffer,
            static_cast<DWORD>(sizeof(buffer) / sizeof(buffer[0])),
            iniPath.c_str());

        if (std::wcscmp(buffer, kMissingSentinel) == 0) {
            GetPrivateProfileStringW(
                kFallbackSection,
                key,
                kMissingSentinel,
                buffer,
                static_cast<DWORD>(sizeof(buffer) / sizeof(buffer[0])),
                iniPath.c_str());
        }

        if (std::wcscmp(buffer, kMissingSentinel) == 0) {
            return defaultValue;
        }

        int value = defaultValue;
        if (TryParseInt(buffer, value)) {
            return value;
        }
        return defaultValue;
    }
}

namespace Config {
    std::wstring GetModuleDirectory(HMODULE hModule) {
        std::vector<wchar_t> buffer(MAX_PATH, L'\0');
        DWORD copied = 0;

        for (;;) {
            copied = GetModuleFileNameW(hModule, buffer.data(), static_cast<DWORD>(buffer.size()));
            if (copied == 0) {
                return {};
            }
            if (copied < buffer.size()) {
                break;
            }
            if (buffer.size() >= 32768) {
                return {};
            }
            buffer.resize(buffer.size() * 2, L'\0');
        }

        std::wstring path(buffer.data(), copied);
        const size_t slash = path.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            path.resize(slash);
        }
        return path;
    }

    Settings LoadFromFile(const std::wstring& iniPath) {
        Settings result{};
        if (iniPath.empty()) {
            return result;
        }

        const DWORD attrs = GetFileAttributesW(iniPath.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            return result;
        }

        result.enabled        = ReadIniInt(L"Enabled", 1, iniPath) != 0;
        result.monitorIndex   = ReadIniInt(L"MonitorIndex", 0, iniPath);
        if (result.monitorIndex < 0) {
            result.monitorIndex = 0;
        }
        result.forceFlipModel = ReadIniInt(L"ForceFlipModel", 0, iniPath) != 0;
        result.logging        = ReadIniInt(L"Logging", 1, iniPath) != 0;

        return result;
    }

    void Load(HMODULE hModule) {
        g_BaseDirectory = GetModuleDirectory(hModule);
        if (g_BaseDirectory.empty()) {
            g_Settings = Settings{};
            return;
        }

        std::wstring iniPath = g_BaseDirectory;
        if (iniPath.back() != L'\\') {
            iniPath.push_back(L'\\');
        }
        iniPath.append(L"BorderlessDE.ini");

        g_Settings = LoadFromFile(iniPath);
    }

    const Settings& Get() {
        return g_Settings;
    }

    const std::wstring& GetBaseDirectory() {
        return g_BaseDirectory;
    }
}
