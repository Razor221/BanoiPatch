#pragma once

#include <Windows.h>
#include <string>

namespace Config {
    struct Settings {
        bool enabled = true;
        int monitorIndex = 0;
        bool forceFlipModel = false;
        bool logging = true;
    };

    std::wstring GetModuleDirectory(HMODULE hModule);
    Settings LoadFromFile(const std::wstring& iniPath);
    void Load(HMODULE hModule);
    const Settings& Get();
    const std::wstring& GetBaseDirectory();
}
