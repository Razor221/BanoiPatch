#include "Logger.h"

#include <Windows.h>

#include <cstdarg>
#include <cstdio>
#include <vector>

namespace {
    SRWLOCK g_LogLock = SRWLOCK_INIT;
    FILE* g_LogFile   = nullptr;
    bool g_Enabled    = false;

    void WriteLineLocked(const SYSTEMTIME& st, const char* message) {
        if (!g_LogFile) {
            return;
        }

        std::fprintf(
            g_LogFile,
            "[%02u:%02u:%02u.%03u] [BorderlessDE] %s\n",
            static_cast<unsigned>(st.wHour),
            static_cast<unsigned>(st.wMinute),
            static_cast<unsigned>(st.wSecond),
            static_cast<unsigned>(st.wMilliseconds),
            message);
        std::fflush(g_LogFile);
    }
}

namespace Logger {
    void Initialize(const std::wstring& baseDir, bool enabled) {
        AcquireSRWLockExclusive(&g_LogLock);

        if (g_LogFile) {
            std::fclose(g_LogFile);
            g_LogFile = nullptr;
        }

        g_Enabled = enabled && !baseDir.empty();
        if (g_Enabled) {
            std::wstring logPath = baseDir;
            if (logPath.back() != L'\\') {
                logPath.push_back(L'\\');
            }
            logPath.append(L"BorderlessDE.log");

            FILE* file = nullptr;
            if (_wfopen_s(&file, logPath.c_str(), L"w") == 0 && file) {
                g_LogFile = file;
            } else {
                g_Enabled = false;
            }
        }

        ReleaseSRWLockExclusive(&g_LogLock);
    }

    void Shutdown() {
        AcquireSRWLockExclusive(&g_LogLock);
        if (g_LogFile) {
            std::fflush(g_LogFile);
            std::fclose(g_LogFile);
            g_LogFile = nullptr;
        }
        g_Enabled = false;
        ReleaseSRWLockExclusive(&g_LogLock);
    }

    void Log(const char* fmt, ...) {
        if (!fmt) {
            return;
        }

        AcquireSRWLockShared(&g_LogLock);
        const bool active = g_Enabled && (g_LogFile != nullptr);
        ReleaseSRWLockShared(&g_LogLock);
        if (!active) {
            return;
        }

        SYSTEMTIME st{};
        GetLocalTime(&st);

        char stackBuf[1024];
        va_list args;
        va_start(args, fmt);
        va_list argsCopy;
        va_copy(argsCopy, args);
        const int needed = std::vsnprintf(stackBuf, sizeof(stackBuf), fmt, args);
        va_end(args);

        if (needed < 0) {
            va_end(argsCopy);
            return;
        }

        std::vector<char> heapBuf;
        const char* message = stackBuf;
        if (static_cast<size_t>(needed) >= sizeof(stackBuf)) {
            heapBuf.resize(static_cast<size_t>(needed) + 1);
            std::vsnprintf(heapBuf.data(), heapBuf.size(), fmt, argsCopy);
            message = heapBuf.data();
        }
        va_end(argsCopy);

        AcquireSRWLockExclusive(&g_LogLock);
        if (g_Enabled && g_LogFile) {
            WriteLineLocked(st, message);
        }
        ReleaseSRWLockExclusive(&g_LogLock);
    }
}
