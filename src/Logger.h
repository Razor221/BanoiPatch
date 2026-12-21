#pragma once

#include <string>

namespace Logger {
    void Initialize(const std::wstring& baseDir, bool enabled);
    void Shutdown();
    void Log(const char* fmt, ...);
}
