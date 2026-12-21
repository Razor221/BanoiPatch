#include "WindowHooks.h"

#include "Config.h"
#include "Logger.h"
#include "MinHook.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace {
    using CreateWindowExA_t   = HWND(WINAPI*)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
    using CreateWindowExW_t   = HWND(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
    using SetWindowLongA_t    = LONG(WINAPI*)(HWND, int, LONG);
    using SetWindowLongW_t    = LONG(WINAPI*)(HWND, int, LONG);
    using SetWindowLongPtrA_t = LONG_PTR(WINAPI*)(HWND, int, LONG_PTR);
    using SetWindowLongPtrW_t = LONG_PTR(WINAPI*)(HWND, int, LONG_PTR);
    using AdjustWindowRect_t   = BOOL(WINAPI*)(LPRECT, DWORD, BOOL);
    using AdjustWindowRectEx_t = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD);
    using SetWindowPos_t      = BOOL(WINAPI*)(HWND, HWND, int, int, int, int, UINT);
    using ClipCursor_t        = BOOL(WINAPI*)(const RECT*);

    CreateWindowExA_t    oCreateWindowExA    = nullptr;
    CreateWindowExW_t    oCreateWindowExW    = nullptr;
    SetWindowLongA_t     oSetWindowLongA     = nullptr;
    SetWindowLongW_t     oSetWindowLongW     = nullptr;
    SetWindowLongPtrA_t  oSetWindowLongPtrA  = nullptr;
    SetWindowLongPtrW_t  oSetWindowLongPtrW  = nullptr;
    AdjustWindowRect_t   oAdjustWindowRect   = nullptr;
    AdjustWindowRectEx_t oAdjustWindowRectEx = nullptr;
    SetWindowPos_t       oSetWindowPos       = nullptr;
    ClipCursor_t         oClipCursor         = nullptr;

    constexpr DWORD kStripStyles =
        WS_CAPTION | WS_THICKFRAME | WS_BORDER | WS_DLGFRAME |
        WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;

    constexpr DWORD kStripExStyles =
        WS_EX_DLGMODALFRAME | WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE |
        WS_EX_STATICEDGE | WS_EX_TOPMOST;

    std::atomic<HWND> g_GameHwnd{ nullptr };
    std::atomic<HWND> g_CandidateHwnd{ nullptr };
    std::atomic<DWORD> g_GameThreadId{ 0 };
    std::atomic<bool> g_WindowFocused{ true };
    std::atomic<bool> g_LoggedMonitorFallback{ false };

    SRWLOCK g_SubclassLock = SRWLOCK_INIT;
    HWND g_SubclassedHwnd  = nullptr;
    WNDPROC g_OriginalWndProc = nullptr;
    bool g_IsWindowUnicode = false;

    SRWLOCK g_ClipLock = SRWLOCK_INIT;
    bool g_GameWantsCursorClip = false;

    thread_local int t_HookDepth = 0;
    thread_local bool t_CreatingDummyWindow = false;

    struct ScopedHookBypass {
        ScopedHookBypass() { ++t_HookDepth; }
        ~ScopedHookBypass() { --t_HookDepth; }
        ScopedHookBypass(const ScopedHookBypass&) = delete;
        ScopedHookBypass& operator=(const ScopedHookBypass&) = delete;
    };

    DWORD MakeBorderlessStyleDword(DWORD style) {
        return (style & ~kStripStyles) | WS_POPUP;
    }

    DWORD MakeBorderlessExStyleDword(DWORD exStyle) {
        return (exStyle & ~kStripExStyles) | WS_EX_APPWINDOW;
    }

    LONG_PTR MakeBorderlessStyle(LONG_PTR style) {
        const DWORD updated = MakeBorderlessStyleDword(static_cast<DWORD>(static_cast<ULONG_PTR>(style)));
        return static_cast<LONG_PTR>(updated);
    }

    LONG_PTR MakeBorderlessExStyle(LONG_PTR exStyle) {
        const DWORD updated = MakeBorderlessExStyleDword(static_cast<DWORD>(static_cast<ULONG_PTR>(exStyle)));
        return static_cast<LONG_PTR>(updated);
    }

    LONG_PTR CallSetWindowLongPtrRaw(HWND hwnd, int index, LONG_PTR value, bool unicode) {
        if (unicode) {
            return oSetWindowLongPtrW ? oSetWindowLongPtrW(hwnd, index, value) : SetWindowLongPtrW(hwnd, index, value);
        }
        return oSetWindowLongPtrA ? oSetWindowLongPtrA(hwnd, index, value) : SetWindowLongPtrA(hwnd, index, value);
    }

    LONG_PTR CallGetWindowLongPtrRaw(HWND hwnd, int index, bool unicode) {
        return unicode ? GetWindowLongPtrW(hwnd, index) : GetWindowLongPtrA(hwnd, index);
    }

    BOOL CallSetWindowPosRaw(HWND hwnd, HWND insertAfter, int x, int y, int cx, int cy, UINT flags) {
        return oSetWindowPos
            ? oSetWindowPos(hwnd, insertAfter, x, y, cx, cy, flags)
            : SetWindowPos(hwnd, insertAfter, x, y, cx, cy, flags);
    }

    BOOL CallClipCursorRaw(const RECT* rect) {
        return oClipCursor ? oClipCursor(rect) : ClipCursor(rect);
    }

    bool IsTargetWindow(HWND hwnd) {
        if (!hwnd) {
            return false;
        }
        const HWND locked = g_GameHwnd.load(std::memory_order_acquire);
        if (locked) {
            return hwnd == locked;
        }
        return hwnd == g_CandidateHwnd.load(std::memory_order_acquire);
    }

    bool ContainsCaseInsensitiveA(const char* haystack, const char* needle) {
        if (!haystack || !needle) {
            return false;
        }
        const size_t needleLen = std::strlen(needle);
        if (needleLen == 0) {
            return true;
        }
        for (const char* p = haystack; *p != '\0'; ++p) {
            if (_strnicmp(p, needle, needleLen) == 0) {
                return true;
            }
        }
        return false;
    }

    bool ContainsCaseInsensitiveW(const wchar_t* haystack, const wchar_t* needle) {
        if (!haystack || !needle) {
            return false;
        }
        const size_t needleLen = std::wcslen(needle);
        if (needleLen == 0) {
            return true;
        }
        for (const wchar_t* p = haystack; *p != L'\0'; ++p) {
            if (_wcsnicmp(p, needle, needleLen) == 0) {
                return true;
            }
        }
        return false;
    }

    bool IsClassMatchA(LPCSTR className) {
        if (!className || IS_INTRESOURCE(className)) {
            return false;
        }
        return _stricmp(className, "techland_game_class") == 0 ||
               _stricmp(className, "SDL_app") == 0;
    }

    bool IsClassMatchW(LPCWSTR className) {
        if (!className || IS_INTRESOURCE(className)) {
            return false;
        }
        return _wcsicmp(className, L"techland_game_class") == 0 ||
               _wcsicmp(className, L"SDL_app") == 0;
    }

    bool IsLikelyGameWindowCommon(DWORD exStyle, DWORD style, int width, int height, HWND parent) {
        if (t_CreatingDummyWindow) {
            return false;
        }
        if (parent != nullptr || parent == HWND_MESSAGE) {
            return false;
        }
        if ((style & WS_CHILD) != 0 || (exStyle & WS_EX_TOOLWINDOW) != 0) {
            return false;
        }
        if ((width != CW_USEDEFAULT && width <= 16) || (height != CW_USEDEFAULT && height <= 16)) {
            return false;
        }
        return true;
    }

    bool IsLikelyGameWindowCreationA(DWORD exStyle, LPCSTR className, LPCSTR windowName, DWORD style, int width, int height, HWND parent) {
        if (!IsLikelyGameWindowCommon(exStyle, style, width, height, parent)) {
            return false;
        }
        return IsClassMatchA(className) || ContainsCaseInsensitiveA(windowName, "dead island");
    }

    bool IsLikelyGameWindowCreationW(DWORD exStyle, LPCWSTR className, LPCWSTR windowName, DWORD style, int width, int height, HWND parent) {
        if (!IsLikelyGameWindowCommon(exStyle, style, width, height, parent)) {
            return false;
        }
        return IsClassMatchW(className) || ContainsCaseInsensitiveW(windowName, L"dead island");
    }

    BOOL CALLBACK CollectMonitorsProc(HMONITOR hMonitor, HDC, LPRECT, LPARAM lParam) {
        auto* monitors = reinterpret_cast<std::vector<MONITORINFO>*>(lParam);
        MONITORINFO info{};
        info.cbSize = sizeof(MONITORINFO);
        if (GetMonitorInfoW(hMonitor, &info)) {
            monitors->push_back(info);
        }
        return TRUE;
    }

    std::vector<MONITORINFO> EnumerateMonitorsSorted() {
        std::vector<MONITORINFO> monitors;
        EnumDisplayMonitors(nullptr, nullptr, CollectMonitorsProc, reinterpret_cast<LPARAM>(&monitors));

        std::sort(monitors.begin(), monitors.end(), [](const MONITORINFO& a, const MONITORINFO& b) {
            const bool aPrimary = (a.dwFlags & MONITORINFOF_PRIMARY) != 0;
            const bool bPrimary = (b.dwFlags & MONITORINFOF_PRIMARY) != 0;
            if (aPrimary != bPrimary) {
                return aPrimary;
            }
            if (a.rcMonitor.left != b.rcMonitor.left) {
                return a.rcMonitor.left < b.rcMonitor.left;
            }
            return a.rcMonitor.top < b.rcMonitor.top;
        });

        return monitors;
    }

    bool IsRectInsideMonitor(const RECT& inner, const RECT& outer) {
        return inner.left >= outer.left && inner.right <= outer.right &&
               inner.top >= outer.top && inner.bottom <= outer.bottom;
    }

    LRESULT CALLBACK BorderlessWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void UnsubclassWindowLocked(HWND hwndToRestore, WNDPROC originalProc, bool unicode) {
        if (!hwndToRestore || !originalProc || !IsWindow(hwndToRestore)) {
            return;
        }
        ScopedHookBypass bypass;
        const LONG_PTR currentProc = CallGetWindowLongPtrRaw(hwndToRestore, GWLP_WNDPROC, unicode);
        if (currentProc == reinterpret_cast<LONG_PTR>(BorderlessWndProc)) {
            CallSetWindowLongPtrRaw(hwndToRestore, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(originalProc), unicode);
        }
    }

    void EnsureSubclassed(HWND hwnd) {
        if (!hwnd || !IsWindow(hwnd)) {
            return;
        }

        HWND oldHwnd = nullptr;
        WNDPROC oldProc = nullptr;
        bool oldUnicode = false;
        bool shouldAttach = false;

        AcquireSRWLockExclusive(&g_SubclassLock);
        if (g_SubclassedHwnd != hwnd) {
            oldHwnd = g_SubclassedHwnd;
            oldProc = g_OriginalWndProc;
            oldUnicode = g_IsWindowUnicode;

            g_SubclassedHwnd = hwnd;
            g_OriginalWndProc = nullptr;
            g_IsWindowUnicode = (IsWindowUnicode(hwnd) != FALSE);
            shouldAttach = true;
        }
        ReleaseSRWLockExclusive(&g_SubclassLock);

        if (oldHwnd && oldProc) {
            UnsubclassWindowLocked(oldHwnd, oldProc, oldUnicode);
        }

        if (shouldAttach) {
            const bool unicode = (IsWindowUnicode(hwnd) != FALSE);
            LONG_PTR prev = 0;
            {
                ScopedHookBypass bypass;
                prev = CallSetWindowLongPtrRaw(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(BorderlessWndProc), unicode);
            }

            AcquireSRWLockExclusive(&g_SubclassLock);
            if (g_SubclassedHwnd == hwnd) {
                g_IsWindowUnicode = unicode;
                if (prev != 0 && prev != reinterpret_cast<LONG_PTR>(BorderlessWndProc)) {
                    g_OriginalWndProc = reinterpret_cast<WNDPROC>(prev);
                }
            }
            ReleaseSRWLockExclusive(&g_SubclassLock);

            Logger::Log(
                "Subclassed game window 0x%p (%s WndProc)",
                static_cast<void*>(hwnd),
                unicode ? "Unicode" : "ANSI");
        }
    }

    LRESULT CallOriginalWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, WNDPROC origProc, bool unicode) {
        if (origProc) {
            return unicode
                ? CallWindowProcW(origProc, hwnd, msg, wParam, lParam)
                : CallWindowProcA(origProc, hwnd, msg, wParam, lParam);
        }
        return unicode
            ? DefWindowProcW(hwnd, msg, wParam, lParam)
            : DefWindowProcA(hwnd, msg, wParam, lParam);
    }

    LRESULT CALLBACK BorderlessWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        WNDPROC origProc = nullptr;
        bool unicode = false;

        AcquireSRWLockShared(&g_SubclassLock);
        if (g_SubclassedHwnd == hwnd) {
            origProc = g_OriginalWndProc;
            unicode = g_IsWindowUnicode;
        }
        ReleaseSRWLockShared(&g_SubclassLock);

        switch (msg) {
            case WM_ACTIVATE: {
                const bool active = (LOWORD(wParam) != WA_INACTIVE);
                g_WindowFocused.store(active, std::memory_order_release);

                if (!active) {
                    ScopedHookBypass bypass;
                    CallClipCursorRaw(nullptr);
                    CallSetWindowPosRaw(
                        hwnd,
                        HWND_NOTOPMOST,
                        0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                } else {
                    WindowHooks::EnforceBorderless(hwnd);
                    AcquireSRWLockShared(&g_ClipLock);
                    const bool wantsClip = g_GameWantsCursorClip;
                    ReleaseSRWLockShared(&g_ClipLock);
                    if (wantsClip) {
                        const RECT monRect = WindowHooks::GetTargetMonitorRect();
                        ScopedHookBypass bypass;
                        CallClipCursorRaw(&monRect);
                    }
                }
                break;
            }

            case WM_ACTIVATEAPP: {
                const bool active = (wParam != FALSE);
                g_WindowFocused.store(active, std::memory_order_release);

                if (!active) {
                    ScopedHookBypass bypass;
                    CallClipCursorRaw(nullptr);
                    CallSetWindowPosRaw(
                        hwnd,
                        HWND_NOTOPMOST,
                        0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                } else {
                    WindowHooks::EnforceBorderless(hwnd);
                    AcquireSRWLockShared(&g_ClipLock);
                    const bool wantsClip = g_GameWantsCursorClip;
                    ReleaseSRWLockShared(&g_ClipLock);
                    if (wantsClip) {
                        const RECT monRect = WindowHooks::GetTargetMonitorRect();
                        ScopedHookBypass bypass;
                        CallClipCursorRaw(&monRect);
                    }
                }
                break;
            }

            case WM_SYSKEYDOWN: {
                const bool altDown = (lParam & (static_cast<LPARAM>(1) << 29)) != 0;
                if (wParam == VK_RETURN && altDown) {
                    Logger::Log("Swallowed WM_SYSKEYDOWN Alt+Enter");
                    return 0;
                }
                break;
            }

            case WM_DISPLAYCHANGE: {
                Logger::Log("WM_DISPLAYCHANGE received; re-enforcing borderless bounds");
                WindowHooks::EnforceBorderless(hwnd);
                break;
            }

            case WM_NCDESTROY: {
                {
                    ScopedHookBypass bypass;
                    CallClipCursorRaw(nullptr);
                    if (origProc) {
                        CallSetWindowLongPtrRaw(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(origProc), unicode);
                    }
                }

                AcquireSRWLockExclusive(&g_SubclassLock);
                if (g_SubclassedHwnd == hwnd) {
                    g_SubclassedHwnd = nullptr;
                    g_OriginalWndProc = nullptr;
                }
                ReleaseSRWLockExclusive(&g_SubclassLock);

                AcquireSRWLockExclusive(&g_ClipLock);
                g_GameWantsCursorClip = false;
                ReleaseSRWLockExclusive(&g_ClipLock);

                HWND expected = hwnd;
                g_GameHwnd.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);
                expected = hwnd;
                g_CandidateHwnd.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);

                return CallOriginalWndProc(hwnd, msg, wParam, lParam, origProc, unicode);
            }

            default:
                break;
        }

        return CallOriginalWndProc(hwnd, msg, wParam, lParam, origProc, unicode);
    }

    HWND WINAPI hkCreateWindowExA(
        DWORD dwExStyle,
        LPCSTR lpClassName,
        LPCSTR lpWindowName,
        DWORD dwStyle,
        int X,
        int Y,
        int nWidth,
        int nHeight,
        HWND hWndParent,
        HMENU hMenu,
        HINSTANCE hInstance,
        LPVOID lpParam)
    {
        bool intercept = false;
        if (t_HookDepth == 0 && g_GameHwnd.load(std::memory_order_acquire) == nullptr) {
            if (IsLikelyGameWindowCreationA(dwExStyle, lpClassName, lpWindowName, dwStyle, nWidth, nHeight, hWndParent)) {
                intercept = true;
                dwStyle = MakeBorderlessStyleDword(dwStyle);
                dwExStyle = MakeBorderlessExStyleDword(dwExStyle);
                const RECT mon = WindowHooks::GetTargetMonitorRect();
                X = mon.left;
                Y = mon.top;
                nWidth = mon.right - mon.left;
                nHeight = mon.bottom - mon.top;
            }
        }

        HWND hwnd = nullptr;
        {
            ScopedHookBypass bypass;
            hwnd = oCreateWindowExA(
                dwExStyle, lpClassName, lpWindowName, dwStyle,
                X, Y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam);
        }

        if (intercept && hwnd) {
            g_CandidateHwnd.store(hwnd, std::memory_order_release);
            g_GameThreadId.store(GetWindowThreadProcessId(hwnd, nullptr), std::memory_order_release);
            Logger::Log(
                "CreateWindowExA matched candidate HWND 0x%p (applied borderless %dx%d at %d,%d)",
                static_cast<void*>(hwnd), nWidth, nHeight, X, Y);
        }

        return hwnd;
    }

    HWND WINAPI hkCreateWindowExW(
        DWORD dwExStyle,
        LPCWSTR lpClassName,
        LPCWSTR lpWindowName,
        DWORD dwStyle,
        int X,
        int Y,
        int nWidth,
        int nHeight,
        HWND hWndParent,
        HMENU hMenu,
        HINSTANCE hInstance,
        LPVOID lpParam)
    {
        bool intercept = false;
        if (t_HookDepth == 0 && g_GameHwnd.load(std::memory_order_acquire) == nullptr) {
            if (IsLikelyGameWindowCreationW(dwExStyle, lpClassName, lpWindowName, dwStyle, nWidth, nHeight, hWndParent)) {
                intercept = true;
                dwStyle = MakeBorderlessStyleDword(dwStyle);
                dwExStyle = MakeBorderlessExStyleDword(dwExStyle);
                const RECT mon = WindowHooks::GetTargetMonitorRect();
                X = mon.left;
                Y = mon.top;
                nWidth = mon.right - mon.left;
                nHeight = mon.bottom - mon.top;
            }
        }

        HWND hwnd = nullptr;
        {
            ScopedHookBypass bypass;
            hwnd = oCreateWindowExW(
                dwExStyle, lpClassName, lpWindowName, dwStyle,
                X, Y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam);
        }

        if (intercept && hwnd) {
            g_CandidateHwnd.store(hwnd, std::memory_order_release);
            g_GameThreadId.store(GetWindowThreadProcessId(hwnd, nullptr), std::memory_order_release);
            Logger::Log(
                "CreateWindowExW matched candidate HWND 0x%p (applied borderless %dx%d at %d,%d)",
                static_cast<void*>(hwnd), nWidth, nHeight, X, Y);
        }

        return hwnd;
    }

    LONG WINAPI hkSetWindowLongA(HWND hWnd, int nIndex, LONG dwNewLong) {
        if (t_HookDepth == 0 && IsTargetWindow(hWnd)) {
            if (nIndex == GWL_STYLE) {
                dwNewLong = static_cast<LONG>(MakeBorderlessStyleDword(static_cast<DWORD>(dwNewLong)));
            } else if (nIndex == GWL_EXSTYLE) {
                dwNewLong = static_cast<LONG>(MakeBorderlessExStyleDword(static_cast<DWORD>(dwNewLong)));
            }
        }
        ScopedHookBypass bypass;
        return oSetWindowLongA(hWnd, nIndex, dwNewLong);
    }

    LONG WINAPI hkSetWindowLongW(HWND hWnd, int nIndex, LONG dwNewLong) {
        if (t_HookDepth == 0 && IsTargetWindow(hWnd)) {
            if (nIndex == GWL_STYLE) {
                dwNewLong = static_cast<LONG>(MakeBorderlessStyleDword(static_cast<DWORD>(dwNewLong)));
            } else if (nIndex == GWL_EXSTYLE) {
                dwNewLong = static_cast<LONG>(MakeBorderlessExStyleDword(static_cast<DWORD>(dwNewLong)));
            }
        }
        ScopedHookBypass bypass;
        return oSetWindowLongW(hWnd, nIndex, dwNewLong);
    }

    LONG_PTR WINAPI hkSetWindowLongPtrA(HWND hWnd, int nIndex, LONG_PTR dwNewLong) {
        if (t_HookDepth == 0 && IsTargetWindow(hWnd)) {
            if (nIndex == GWL_STYLE) {
                dwNewLong = MakeBorderlessStyle(dwNewLong);
            } else if (nIndex == GWL_EXSTYLE) {
                dwNewLong = MakeBorderlessExStyle(dwNewLong);
            } else if (nIndex == GWLP_WNDPROC) {
                AcquireSRWLockExclusive(&g_SubclassLock);
                if (g_SubclassedHwnd == hWnd) {
                    const LONG_PTR previous = reinterpret_cast<LONG_PTR>(g_OriginalWndProc);
                    if (dwNewLong != reinterpret_cast<LONG_PTR>(BorderlessWndProc)) {
                        g_OriginalWndProc = reinterpret_cast<WNDPROC>(dwNewLong);
                    }
                    ReleaseSRWLockExclusive(&g_SubclassLock);
                    return previous;
                }
                ReleaseSRWLockExclusive(&g_SubclassLock);
            }
        }
        ScopedHookBypass bypass;
        return oSetWindowLongPtrA(hWnd, nIndex, dwNewLong);
    }

    LONG_PTR WINAPI hkSetWindowLongPtrW(HWND hWnd, int nIndex, LONG_PTR dwNewLong) {
        if (t_HookDepth == 0 && IsTargetWindow(hWnd)) {
            if (nIndex == GWL_STYLE) {
                dwNewLong = MakeBorderlessStyle(dwNewLong);
            } else if (nIndex == GWL_EXSTYLE) {
                dwNewLong = MakeBorderlessExStyle(dwNewLong);
            } else if (nIndex == GWLP_WNDPROC) {
                AcquireSRWLockExclusive(&g_SubclassLock);
                if (g_SubclassedHwnd == hWnd) {
                    const LONG_PTR previous = reinterpret_cast<LONG_PTR>(g_OriginalWndProc);
                    if (dwNewLong != reinterpret_cast<LONG_PTR>(BorderlessWndProc)) {
                        g_OriginalWndProc = reinterpret_cast<WNDPROC>(dwNewLong);
                    }
                    ReleaseSRWLockExclusive(&g_SubclassLock);
                    return previous;
                }
                ReleaseSRWLockExclusive(&g_SubclassLock);
            }
        }
        ScopedHookBypass bypass;
        return oSetWindowLongPtrW(hWnd, nIndex, dwNewLong);
    }

    bool ShouldStripAdjustedRect(const RECT* lpRect, DWORD dwStyle, BOOL bMenu, DWORD dwExStyle) {
        if (!lpRect || bMenu != FALSE) {
            return false;
        }
        if ((dwStyle & WS_CHILD) != 0 || (dwExStyle & WS_EX_TOOLWINDOW) != 0) {
            return false;
        }
        const DWORD gameTid = g_GameThreadId.load(std::memory_order_acquire);
        if (gameTid != 0 && GetCurrentThreadId() == gameTid) {
            return true;
        }
        const LONG width = lpRect->right - lpRect->left;
        const LONG height = lpRect->bottom - lpRect->top;
        return width >= 640 && height >= 480;
    }

    BOOL WINAPI hkAdjustWindowRect(LPRECT lpRect, DWORD dwStyle, BOOL bMenu) {
        if (t_HookDepth == 0 && ShouldStripAdjustedRect(lpRect, dwStyle, bMenu, 0)) {
            dwStyle = MakeBorderlessStyleDword(dwStyle);
        }
        ScopedHookBypass bypass;
        return oAdjustWindowRect(lpRect, dwStyle, bMenu);
    }

    BOOL WINAPI hkAdjustWindowRectEx(LPRECT lpRect, DWORD dwStyle, BOOL bMenu, DWORD dwExStyle) {
        if (t_HookDepth == 0 && ShouldStripAdjustedRect(lpRect, dwStyle, bMenu, dwExStyle)) {
            dwStyle = MakeBorderlessStyleDword(dwStyle);
            dwExStyle = MakeBorderlessExStyleDword(dwExStyle);
        }
        ScopedHookBypass bypass;
        return oAdjustWindowRectEx(lpRect, dwStyle, bMenu, dwExStyle);
    }

    BOOL WINAPI hkSetWindowPos(HWND hWnd, HWND hWndInsertAfter, int X, int Y, int cx, int cy, UINT uFlags) {
        if (t_HookDepth == 0 && IsTargetWindow(hWnd)) {
            if (hWndInsertAfter == HWND_TOPMOST) {
                hWndInsertAfter = HWND_NOTOPMOST;
            }
            const bool geometryChanging =
                (uFlags & SWP_NOMOVE) == 0 ||
                (uFlags & SWP_NOSIZE) == 0 ||
                (uFlags & SWP_FRAMECHANGED) != 0;

            if (geometryChanging && !IsIconic(hWnd)) {
                const RECT mon = WindowHooks::GetTargetMonitorRect();
                X = mon.left;
                Y = mon.top;
                cx = mon.right - mon.left;
                cy = mon.bottom - mon.top;
                uFlags &= ~(SWP_NOMOVE | SWP_NOSIZE);
            }
        }
        ScopedHookBypass bypass;
        return oSetWindowPos(hWnd, hWndInsertAfter, X, Y, cx, cy, uFlags);
    }

    BOOL WINAPI hkClipCursor(const RECT* lpRect) {
        if (t_HookDepth > 0) {
            return oClipCursor(lpRect);
        }

        if (!lpRect) {
            AcquireSRWLockExclusive(&g_ClipLock);
            g_GameWantsCursorClip = false;
            ReleaseSRWLockExclusive(&g_ClipLock);

            ScopedHookBypass bypass;
            return oClipCursor(nullptr);
        }

        const HWND gameHwnd = g_GameHwnd.load(std::memory_order_acquire);
        const bool focused = g_WindowFocused.load(std::memory_order_acquire) &&
                             (!gameHwnd || GetForegroundWindow() == gameHwnd);

        AcquireSRWLockExclusive(&g_ClipLock);
        g_GameWantsCursorClip = true;
        ReleaseSRWLockExclusive(&g_ClipLock);

        if (!focused) {
            ScopedHookBypass bypass;
            return oClipCursor(nullptr);
        }

        if (gameHwnd) {
            const RECT mon = WindowHooks::GetTargetMonitorRect();
            const LONG clipW = lpRect->right - lpRect->left;
            const LONG clipH = lpRect->bottom - lpRect->top;

            if (clipW > 16 && clipH > 16) {
                ScopedHookBypass bypass;
                return oClipCursor(&mon);
            }

            if (IsRectInsideMonitor(*lpRect, mon)) {
                ScopedHookBypass bypass;
                return oClipCursor(lpRect);
            }

            RECT clamped = *lpRect;
            clamped.left   = (std::max)(mon.left, (std::min)(clamped.left, mon.right));
            clamped.right  = (std::max)(mon.left, (std::min)(clamped.right, mon.right));
            clamped.top    = (std::max)(mon.top, (std::min)(clamped.top, mon.bottom));
            clamped.bottom = (std::max)(mon.top, (std::min)(clamped.bottom, mon.bottom));
            ScopedHookBypass bypass;
            return oClipCursor(&clamped);
        }

        ScopedHookBypass bypass;
        return oClipCursor(lpRect);
    }

    bool InstallUser32Hook(HMODULE user32, const char* procName, LPVOID detour, LPVOID* original) {
        FARPROC target = GetProcAddress(user32, procName);
        if (!target) {
            Logger::Log("WARNING: user32!%s not found", procName);
            return false;
        }

        const MH_STATUS createStatus = MH_CreateHook(reinterpret_cast<LPVOID>(target), detour, original);
        if (createStatus != MH_OK) {
            Logger::Log("WARNING: MH_CreateHook(user32!%s) failed: %s", procName, MH_StatusToString(createStatus));
            return false;
        }

        const MH_STATUS enableStatus = MH_EnableHook(reinterpret_cast<LPVOID>(target));
        if (enableStatus != MH_OK) {
            Logger::Log("WARNING: MH_EnableHook(user32!%s) failed: %s", procName, MH_StatusToString(enableStatus));
            return false;
        }

        Logger::Log("Hooked user32!%s at 0x%p", procName, reinterpret_cast<void*>(target));
        return true;
    }

    struct AdoptWindowContext {
        DWORD pid;
        HWND found;
    };

    BOOL CALLBACK EnumAdoptWindowProc(HWND hwnd, LPARAM lParam) {
        auto* ctx = reinterpret_cast<AdoptWindowContext*>(lParam);
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid != ctx->pid) {
            return TRUE;
        }
        if (GetWindow(hwnd, GW_OWNER) != nullptr) {
            return TRUE;
        }
        if ((GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CHILD) != 0 ||
            (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0) {
            return TRUE;
        }

        wchar_t className[128] = {};
        wchar_t title[256] = {};
        GetClassNameW(hwnd, className, static_cast<int>(sizeof(className) / sizeof(className[0])));
        GetWindowTextW(hwnd, title, static_cast<int>(sizeof(title) / sizeof(title[0])));

        if (IsClassMatchW(className) || ContainsCaseInsensitiveW(title, L"dead island")) {
            ctx->found = hwnd;
            return FALSE;
        }
        return TRUE;
    }
}

namespace WindowHooks {
    bool Install() {
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        if (!user32) {
            Logger::Log("ERROR: user32.dll not loaded");
            return false;
        }

        bool ok = true;
        ok &= InstallUser32Hook(user32, "CreateWindowExA", reinterpret_cast<LPVOID>(&hkCreateWindowExA), reinterpret_cast<LPVOID*>(&oCreateWindowExA));
        ok &= InstallUser32Hook(user32, "CreateWindowExW", reinterpret_cast<LPVOID>(&hkCreateWindowExW), reinterpret_cast<LPVOID*>(&oCreateWindowExW));
        ok &= InstallUser32Hook(user32, "SetWindowLongA", reinterpret_cast<LPVOID>(&hkSetWindowLongA), reinterpret_cast<LPVOID*>(&oSetWindowLongA));
        ok &= InstallUser32Hook(user32, "SetWindowLongW", reinterpret_cast<LPVOID>(&hkSetWindowLongW), reinterpret_cast<LPVOID*>(&oSetWindowLongW));
        ok &= InstallUser32Hook(user32, "SetWindowLongPtrA", reinterpret_cast<LPVOID>(&hkSetWindowLongPtrA), reinterpret_cast<LPVOID*>(&oSetWindowLongPtrA));
        ok &= InstallUser32Hook(user32, "SetWindowLongPtrW", reinterpret_cast<LPVOID>(&hkSetWindowLongPtrW), reinterpret_cast<LPVOID*>(&oSetWindowLongPtrW));
        ok &= InstallUser32Hook(user32, "AdjustWindowRect", reinterpret_cast<LPVOID>(&hkAdjustWindowRect), reinterpret_cast<LPVOID*>(&oAdjustWindowRect));
        ok &= InstallUser32Hook(user32, "AdjustWindowRectEx", reinterpret_cast<LPVOID>(&hkAdjustWindowRectEx), reinterpret_cast<LPVOID*>(&oAdjustWindowRectEx));
        ok &= InstallUser32Hook(user32, "SetWindowPos", reinterpret_cast<LPVOID>(&hkSetWindowPos), reinterpret_cast<LPVOID*>(&oSetWindowPos));
        ok &= InstallUser32Hook(user32, "ClipCursor", reinterpret_cast<LPVOID>(&hkClipCursor), reinterpret_cast<LPVOID*>(&oClipCursor));

        return ok;
    }

    void Uninstall() {
        HWND hwndToRestore = nullptr;
        WNDPROC origProc = nullptr;
        bool unicode = false;

        AcquireSRWLockExclusive(&g_SubclassLock);
        hwndToRestore = g_SubclassedHwnd;
        origProc = g_OriginalWndProc;
        unicode = g_IsWindowUnicode;
        g_SubclassedHwnd = nullptr;
        g_OriginalWndProc = nullptr;
        ReleaseSRWLockExclusive(&g_SubclassLock);

        if (hwndToRestore && origProc) {
            UnsubclassWindowLocked(hwndToRestore, origProc, unicode);
        }

        ScopedHookBypass bypass;
        CallClipCursorRaw(nullptr);
    }

    void AttachGameWindow(HWND hwnd) {
        if (!hwnd || !IsWindow(hwnd)) {
            return;
        }

        const HWND prev = g_GameHwnd.exchange(hwnd, std::memory_order_acq_rel);
        g_CandidateHwnd.store(hwnd, std::memory_order_release);
        g_GameThreadId.store(GetWindowThreadProcessId(hwnd, nullptr), std::memory_order_release);
        g_WindowFocused.store(GetForegroundWindow() == hwnd, std::memory_order_release);

        if (prev != hwnd) {
            Logger::Log("Attached authoritative game HWND 0x%p", static_cast<void*>(hwnd));
        }

        EnsureSubclassed(hwnd);
        EnforceBorderless(hwnd);
    }

    void EnforceBorderless(HWND hwnd) {
        if (!hwnd || !IsWindow(hwnd) || IsIconic(hwnd)) {
            return;
        }

        const bool unicode = (IsWindowUnicode(hwnd) != FALSE);
        const LONG_PTR currentStyle = CallGetWindowLongPtrRaw(hwnd, GWL_STYLE, unicode);
        const LONG_PTR targetStyle = MakeBorderlessStyle(currentStyle);
        const LONG_PTR currentExStyle = CallGetWindowLongPtrRaw(hwnd, GWL_EXSTYLE, unicode);
        const LONG_PTR targetExStyle = MakeBorderlessExStyle(currentExStyle);

        bool styleChanged = false;
        {
            ScopedHookBypass bypass;
            if (targetStyle != currentStyle) {
                CallSetWindowLongPtrRaw(hwnd, GWL_STYLE, targetStyle, unicode);
                styleChanged = true;
            }
            if (targetExStyle != currentExStyle) {
                CallSetWindowLongPtrRaw(hwnd, GWL_EXSTYLE, targetExStyle, unicode);
                styleChanged = true;
            }

            const RECT mon = GetTargetMonitorRect();
            const int width = mon.right - mon.left;
            const int height = mon.bottom - mon.top;
            UINT flags = SWP_NOACTIVATE | SWP_NOOWNERZORDER;
            if (styleChanged) {
                flags |= SWP_FRAMECHANGED;
            }

            CallSetWindowPosRaw(hwnd, HWND_NOTOPMOST, mon.left, mon.top, width, height, flags);
        }
    }

    void TryAdoptExistingWindow() {
        if (g_GameHwnd.load(std::memory_order_acquire) != nullptr) {
            return;
        }

        AdoptWindowContext ctx{ GetCurrentProcessId(), nullptr };
        EnumWindows(EnumAdoptWindowProc, reinterpret_cast<LPARAM>(&ctx));
        if (ctx.found) {
            Logger::Log("Retroactively adopted existing game window 0x%p", static_cast<void*>(ctx.found));
            AttachGameWindow(ctx.found);
        }
    }

    RECT GetTargetMonitorRect(int* outUsedIndex, int* outTotalCount) {
        const auto monitors = EnumerateMonitorsSorted();
        if (monitors.empty()) {
            if (outUsedIndex) {
                *outUsedIndex = 0;
            }
            if (outTotalCount) {
                *outTotalCount = 0;
            }
            RECT fallback{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
            return fallback;
        }

        const int requested = Config::Get().monitorIndex;
        int used = requested;
        if (used < 0 || used >= static_cast<int>(monitors.size())) {
            if (!g_LoggedMonitorFallback.exchange(true, std::memory_order_acq_rel)) {
                Logger::Log(
                    "WARNING: MonitorIndex=%d out of range (%zu monitor(s) detected); falling back to monitor 0",
                    requested, monitors.size());
            }
            used = 0;
        }

        if (outUsedIndex) {
            *outUsedIndex = used;
        }
        if (outTotalCount) {
            *outTotalCount = static_cast<int>(monitors.size());
        }
        return monitors[static_cast<size_t>(used)].rcMonitor;
    }

    HWND GetGameWindow() {
        const HWND locked = g_GameHwnd.load(std::memory_order_acquire);
        return locked ? locked : g_CandidateHwnd.load(std::memory_order_acquire);
    }

    void SetCreatingDummyWindow(bool creating) {
        t_CreatingDummyWindow = creating;
    }
}
