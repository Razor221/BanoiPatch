#include <Windows.h>

#include "Config.h"
#include "DxgiHooks.h"
#include "Logger.h"
#include "MinHook.h"
#include "Proxy.h"
#include "WindowHooks.h"

namespace {
    DWORD WINAPI InitThread(LPVOID lpParam) {
        HMODULE hModule = static_cast<HMODULE>(lpParam);

        Config::Load(hModule);
        const auto& cfg = Config::Get();

        Logger::Initialize(Config::GetBaseDirectory(), cfg.logging);
        Logger::Log(
            "BorderlessDE (x64) starting — Enabled=%d MonitorIndex=%d ForceFlipModel=%d Logging=%d",
            cfg.enabled ? 1 : 0,
            cfg.monitorIndex,
            cfg.forceFlipModel ? 1 : 0,
            cfg.logging ? 1 : 0);

        int usedMonitor = 0;
        int totalMonitors = 0;
        const RECT mon = WindowHooks::GetTargetMonitorRect(&usedMonitor, &totalMonitors);
        Logger::Log(
            "Target monitor %d (of %d): rect=(%ld, %ld) size=%ldx%ld",
            usedMonitor,
            totalMonitors,
            mon.left,
            mon.top,
            mon.right - mon.left,
            mon.bottom - mon.top);

        if (!cfg.enabled) {
            Logger::Log("BorderlessDE disabled via BorderlessDE.ini; running as pure xinput1_3.dll proxy.");
            return 0;
        }

        const MH_STATUS mhStatus = MH_Initialize();
        if (mhStatus != MH_OK) {
            Logger::Log("FATAL: MH_Initialize failed: %s", MH_StatusToString(mhStatus));
            return 1;
        }
        Logger::Log("MinHook initialized");

        const bool winOk = WindowHooks::Install();
        const bool dxgiOk = DxgiHooks::Install();
        const MH_STATUS enableStatus = MH_EnableHook(MH_ALL_HOOKS);
        if (enableStatus == MH_OK) {
            Logger::Log("All MinHook hooks enabled");
        } else {
            Logger::Log("ERROR: MH_EnableHook(MH_ALL_HOOKS) failed: %s", MH_StatusToString(enableStatus));
        }

        WindowHooks::TryAdoptExistingWindow();

        if (winOk && dxgiOk && enableStatus == MH_OK) {
            Logger::Log("BorderlessDE initialized successfully; hooks active.");
        } else {
            Logger::Log(
                "WARNING: BorderlessDE initialized with partial hooks (winOk=%d, dxgiOk=%d, enable=%s).",
                winOk ? 1 : 0,
                dxgiOk ? 1 : 0,
                MH_StatusToString(enableStatus));
        }

        return 0;
    }
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);

        HANDLE hThread = CreateThread(nullptr, 0, InitThread, hModule, 0, nullptr);
        if (hThread) {
            CloseHandle(hThread);
        }
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH && lpReserved == nullptr) {
        WindowHooks::Uninstall();
        DxgiHooks::Uninstall();
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
        Logger::Shutdown();
        Proxy::Shutdown();
    }

    return TRUE;
}
