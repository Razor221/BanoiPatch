#include "Proxy.h"

#include <Windows.h>

#include <atomic>
#include <string>

namespace {
    using XInputGetState_t                  = DWORD(WINAPI*)(DWORD, void*);
    using XInputSetState_t                  = DWORD(WINAPI*)(DWORD, void*);
    using XInputGetCapabilities_t           = DWORD(WINAPI*)(DWORD, DWORD, void*);
    using XInputEnable_t                    = void(WINAPI*)(BOOL);
    using XInputGetDSoundAudioDeviceGuids_t = DWORD(WINAPI*)(DWORD, void*, void*);
    using XInputGetBatteryInformation_t     = DWORD(WINAPI*)(DWORD, BYTE, void*);
    using XInputGetKeystroke_t              = DWORD(WINAPI*)(DWORD, DWORD, void*);
    using XInputGetStateEx_t                = DWORD(WINAPI*)(DWORD, void*);
    using XInputWaitForGuideButton_t        = DWORD(WINAPI*)(DWORD, DWORD, void*);
    using XInputCancelGuideButtonWait_t     = DWORD(WINAPI*)(DWORD);
    using XInputPowerOffController_t        = DWORD(WINAPI*)(DWORD);

    INIT_ONCE g_InitOnce = INIT_ONCE_STATIC_INIT;
    std::atomic<HMODULE> g_RealXInput{ nullptr };
    std::atomic<bool> g_ShuttingDown{ false };

    XInputGetState_t                  g_pGetState                  = nullptr;
    XInputSetState_t                  g_pSetState                  = nullptr;
    XInputGetCapabilities_t           g_pGetCapabilities           = nullptr;
    XInputEnable_t                    g_pEnable                    = nullptr;
    XInputGetDSoundAudioDeviceGuids_t g_pGetDSoundAudioDeviceGuids = nullptr;
    XInputGetBatteryInformation_t     g_pGetBatteryInformation     = nullptr;
    XInputGetKeystroke_t              g_pGetKeystroke              = nullptr;
    XInputGetStateEx_t                g_pGetStateEx                = nullptr;
    XInputWaitForGuideButton_t        g_pWaitForGuideButton        = nullptr;
    XInputCancelGuideButtonWait_t     g_pCancelGuideButtonWait     = nullptr;
    XInputPowerOffController_t        g_pPowerOffController        = nullptr;

    HMODULE LoadSystemDll(const wchar_t* dllName) {
        wchar_t sysDir[MAX_PATH] = {};
        const UINT len = GetSystemDirectoryW(sysDir, MAX_PATH);
        if (len == 0 || len >= MAX_PATH) {
            return nullptr;
        }

        std::wstring fullPath(sysDir, len);
        if (!fullPath.empty() && fullPath.back() != L'\\') {
            fullPath.push_back(L'\\');
        }
        fullPath.append(dllName);

        return LoadLibraryW(fullPath.c_str());
    }

    BOOL CALLBACK LoadRealXInputCallback(PINIT_ONCE, PVOID, PVOID*) {
        if (g_ShuttingDown.load(std::memory_order_acquire)) {
            return TRUE;
        }

        HMODULE hMod = LoadSystemDll(L"xinput1_3.dll");
        if (!hMod) {
            hMod = LoadSystemDll(L"xinput1_4.dll");
        }
        if (!hMod) {
            return TRUE;
        }

        g_pGetState                  = reinterpret_cast<XInputGetState_t>(GetProcAddress(hMod, "XInputGetState"));
        g_pSetState                  = reinterpret_cast<XInputSetState_t>(GetProcAddress(hMod, "XInputSetState"));
        g_pGetCapabilities           = reinterpret_cast<XInputGetCapabilities_t>(GetProcAddress(hMod, "XInputGetCapabilities"));
        g_pEnable                    = reinterpret_cast<XInputEnable_t>(GetProcAddress(hMod, "XInputEnable"));
        g_pGetDSoundAudioDeviceGuids = reinterpret_cast<XInputGetDSoundAudioDeviceGuids_t>(GetProcAddress(hMod, "XInputGetDSoundAudioDeviceGuids"));
        g_pGetBatteryInformation     = reinterpret_cast<XInputGetBatteryInformation_t>(GetProcAddress(hMod, "XInputGetBatteryInformation"));
        g_pGetKeystroke              = reinterpret_cast<XInputGetKeystroke_t>(GetProcAddress(hMod, "XInputGetKeystroke"));

        g_pGetStateEx            = reinterpret_cast<XInputGetStateEx_t>(GetProcAddress(hMod, MAKEINTRESOURCEA(100)));
        g_pWaitForGuideButton    = reinterpret_cast<XInputWaitForGuideButton_t>(GetProcAddress(hMod, MAKEINTRESOURCEA(101)));
        g_pCancelGuideButtonWait = reinterpret_cast<XInputCancelGuideButtonWait_t>(GetProcAddress(hMod, MAKEINTRESOURCEA(102)));
        g_pPowerOffController    = reinterpret_cast<XInputPowerOffController_t>(GetProcAddress(hMod, MAKEINTRESOURCEA(103)));

        g_RealXInput.store(hMod, std::memory_order_release);
        return TRUE;
    }

    void EnsureLoaded() {
        InitOnceExecuteOnce(&g_InitOnce, LoadRealXInputCallback, nullptr, nullptr);
    }
}

namespace Proxy {
    bool Initialize() {
        EnsureLoaded();
        return g_RealXInput.load(std::memory_order_acquire) != nullptr;
    }

    void Shutdown() {
        g_ShuttingDown.store(true, std::memory_order_release);
        HMODULE hMod = g_RealXInput.exchange(nullptr, std::memory_order_acq_rel);
        g_pGetState                  = nullptr;
        g_pSetState                  = nullptr;
        g_pGetCapabilities           = nullptr;
        g_pEnable                    = nullptr;
        g_pGetDSoundAudioDeviceGuids = nullptr;
        g_pGetBatteryInformation     = nullptr;
        g_pGetKeystroke              = nullptr;
        g_pGetStateEx                = nullptr;
        g_pWaitForGuideButton        = nullptr;
        g_pCancelGuideButtonWait     = nullptr;
        g_pPowerOffController        = nullptr;
        if (hMod) {
            FreeLibrary(hMod);
        }
    }
}

extern "C" DWORD WINAPI Proxy_XInputGetState(DWORD dwUserIndex, void* pState) {
    EnsureLoaded();
    if (g_pGetState) {
        return g_pGetState(dwUserIndex, pState);
    }
    return ERROR_DEVICE_NOT_CONNECTED;
}

extern "C" DWORD WINAPI Proxy_XInputSetState(DWORD dwUserIndex, void* pVibration) {
    EnsureLoaded();
    if (g_pSetState) {
        return g_pSetState(dwUserIndex, pVibration);
    }
    return ERROR_DEVICE_NOT_CONNECTED;
}

extern "C" DWORD WINAPI Proxy_XInputGetCapabilities(DWORD dwUserIndex, DWORD dwFlags, void* pCapabilities) {
    EnsureLoaded();
    if (g_pGetCapabilities) {
        return g_pGetCapabilities(dwUserIndex, dwFlags, pCapabilities);
    }
    return ERROR_DEVICE_NOT_CONNECTED;
}

extern "C" void WINAPI Proxy_XInputEnable(BOOL enable) {
    EnsureLoaded();
    if (g_pEnable) {
        g_pEnable(enable);
    }
}

extern "C" DWORD WINAPI Proxy_XInputGetDSoundAudioDeviceGuids(DWORD dwUserIndex, void* pDSoundRenderGuid, void* pDSoundCaptureGuid) {
    EnsureLoaded();
    if (g_pGetDSoundAudioDeviceGuids) {
        return g_pGetDSoundAudioDeviceGuids(dwUserIndex, pDSoundRenderGuid, pDSoundCaptureGuid);
    }
    return ERROR_DEVICE_NOT_CONNECTED;
}

extern "C" DWORD WINAPI Proxy_XInputGetBatteryInformation(DWORD dwUserIndex, BYTE devType, void* pBatteryInformation) {
    EnsureLoaded();
    if (g_pGetBatteryInformation) {
        return g_pGetBatteryInformation(dwUserIndex, devType, pBatteryInformation);
    }
    return ERROR_DEVICE_NOT_CONNECTED;
}

extern "C" DWORD WINAPI Proxy_XInputGetKeystroke(DWORD dwUserIndex, DWORD dwReserved, void* pKeystroke) {
    EnsureLoaded();
    if (g_pGetKeystroke) {
        return g_pGetKeystroke(dwUserIndex, dwReserved, pKeystroke);
    }
    return ERROR_DEVICE_NOT_CONNECTED;
}

extern "C" DWORD WINAPI Proxy_XInputGetStateEx(DWORD dwUserIndex, void* pState) {
    EnsureLoaded();
    if (g_pGetStateEx) {
        return g_pGetStateEx(dwUserIndex, pState);
    }
    if (g_pGetState) {
        return g_pGetState(dwUserIndex, pState);
    }
    return ERROR_DEVICE_NOT_CONNECTED;
}

extern "C" DWORD WINAPI Proxy_XInputWaitForGuideButton(DWORD dwUserIndex, DWORD dwFlags, void* pUnk) {
    EnsureLoaded();
    if (g_pWaitForGuideButton) {
        return g_pWaitForGuideButton(dwUserIndex, dwFlags, pUnk);
    }
    return ERROR_DEVICE_NOT_CONNECTED;
}

extern "C" DWORD WINAPI Proxy_XInputCancelGuideButtonWait(DWORD dwUserIndex) {
    EnsureLoaded();
    if (g_pCancelGuideButtonWait) {
        return g_pCancelGuideButtonWait(dwUserIndex);
    }
    return ERROR_DEVICE_NOT_CONNECTED;
}

extern "C" DWORD WINAPI Proxy_XInputPowerOffController(DWORD dwUserIndex) {
    EnsureLoaded();
    if (g_pPowerOffController) {
        return g_pPowerOffController(dwUserIndex);
    }
    return ERROR_DEVICE_NOT_CONNECTED;
}
