#pragma once

#include <Windows.h>

namespace WindowHooks {
    bool Install();
    void Uninstall();

    void AttachGameWindow(HWND hwnd);
    void EnforceBorderless(HWND hwnd);
    void TryAdoptExistingWindow();

    RECT GetTargetMonitorRect(int* outUsedIndex = nullptr, int* outTotalCount = nullptr);
    HWND GetGameWindow();
    void SetCreatingDummyWindow(bool creating);
}
