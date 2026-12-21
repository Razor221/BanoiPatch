#include "DxgiHooks.h"

#include "Config.h"
#include "Logger.h"
#include "MinHook.h"
#include "WindowHooks.h"

#include <d3d11.h>
#include <dxgi1_4.h>

#include <algorithm>
#include <atomic>

namespace {
    using CreateDXGIFactory1_t = HRESULT(WINAPI*)(REFIID, void**);

    // IDXGIFactory::CreateSwapChain (vtable slot 10)
    using CreateSwapChain_t = HRESULT(STDMETHODCALLTYPE*)(
        IDXGIFactory*,
        IUnknown*,
        DXGI_SWAP_CHAIN_DESC*,
        IDXGISwapChain**);

    // IDXGIFactory2::CreateSwapChainForHwnd (vtable slot 15)
    using CreateSwapChainForHwnd_t = HRESULT(STDMETHODCALLTYPE*)(
        IDXGIFactory2*,
        IUnknown*,
        HWND,
        const DXGI_SWAP_CHAIN_DESC1*,
        const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*,
        IDXGIOutput*,
        IDXGISwapChain1**);

    // IDXGISwapChain::SetFullscreenState (vtable slot 10)
    using SetFullscreenState_t = HRESULT(STDMETHODCALLTYPE*)(
        IDXGISwapChain*,
        BOOL,
        IDXGIOutput*);

    // IDXGISwapChain::GetFullscreenState (vtable slot 11)
    using GetFullscreenState_t = HRESULT(STDMETHODCALLTYPE*)(
        IDXGISwapChain*,
        BOOL*,
        IDXGIOutput**);

    // IDXGISwapChain::ResizeBuffers (vtable slot 13)
    using ResizeBuffers_t = HRESULT(STDMETHODCALLTYPE*)(
        IDXGISwapChain*,
        UINT,
        UINT,
        UINT,
        DXGI_FORMAT,
        UINT);

    // IDXGISwapChain::ResizeTarget (vtable slot 14)
    using ResizeTarget_t = HRESULT(STDMETHODCALLTYPE*)(
        IDXGISwapChain*,
        const DXGI_MODE_DESC*);

    constexpr size_t kIdxgiFactoryCreateSwapChainSlot          = 10;
    constexpr size_t kIdxgiFactory2CreateSwapChainForHwndSlot  = 15;
    constexpr size_t kIdxgiSwapChainSetFullscreenStateSlot     = 10;
    constexpr size_t kIdxgiSwapChainGetFullscreenStateSlot     = 11;
    constexpr size_t kIdxgiSwapChainResizeBuffersSlot          = 13;
    constexpr size_t kIdxgiSwapChainResizeTargetSlot           = 14;

    CreateSwapChain_t        oCreateSwapChain        = nullptr;
    CreateSwapChainForHwnd_t oCreateSwapChainForHwnd = nullptr;
    SetFullscreenState_t     oSetFullscreenState     = nullptr;
    GetFullscreenState_t     oGetFullscreenState     = nullptr;
    ResizeBuffers_t          oResizeBuffers          = nullptr;
    ResizeTarget_t           oResizeTarget           = nullptr;

    std::atomic<bool> g_FlipModelActive{ false };
    std::atomic<bool> g_LogicalFullscreen{ false };
    std::atomic<IDXGISwapChain*> g_GameSwapChain{ nullptr };
    std::atomic<bool> g_LoggedGetFullscreenSpoof{ false };
    thread_local bool t_CreatingDummyDevice = false;

    struct ScopedDummyGuard {
        ScopedDummyGuard() {
            t_CreatingDummyDevice = true;
            WindowHooks::SetCreatingDummyWindow(true);
        }
        ~ScopedDummyGuard() {
            WindowHooks::SetCreatingDummyWindow(false);
            t_CreatingDummyDevice = false;
        }
        ScopedDummyGuard(const ScopedDummyGuard&) = delete;
        ScopedDummyGuard& operator=(const ScopedDummyGuard&) = delete;
    };

    bool IsFlipCompatibleFormat(DXGI_FORMAT fmt) {
        switch (fmt) {
            case DXGI_FORMAT_R8G8B8A8_UNORM:
            case DXGI_FORMAT_B8G8R8A8_UNORM:
            case DXGI_FORMAT_R10G10B10A2_UNORM:
            case DXGI_FORMAT_R16G16B16A16_FLOAT:
                return true;
            default:
                return false;
        }
    }

    bool IsFlipSwapEffect(DXGI_SWAP_EFFECT effect) {
        return effect == DXGI_SWAP_EFFECT_FLIP_DISCARD ||
               effect == DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    }

    HRESULT STDMETHODCALLTYPE hkCreateSwapChain(
        IDXGIFactory* pFactory,
        IUnknown* pDevice,
        DXGI_SWAP_CHAIN_DESC* pDesc,
        IDXGISwapChain** ppSwapChain)
    {
        if (t_CreatingDummyDevice || !pFactory || !pDesc) {
            return oCreateSwapChain(pFactory, pDevice, pDesc, ppSwapChain);
        }

        DXGI_SWAP_CHAIN_DESC modDesc = *pDesc;
        const bool origWindowed = (modDesc.Windowed != FALSE);
        const DXGI_SWAP_EFFECT origEffect = modDesc.SwapEffect;
        const UINT origBufferCount = modDesc.BufferCount;

        Logger::Log(
            "CreateSwapChain intercepted: hwnd=0x%p %ux%u fmt=%u windowed=%d msaa=%u effect=%u buffers=%u flags=0x%X",
            static_cast<void*>(modDesc.OutputWindow),
            modDesc.BufferDesc.Width,
            modDesc.BufferDesc.Height,
            static_cast<unsigned>(modDesc.BufferDesc.Format),
            modDesc.Windowed ? 1 : 0,
            modDesc.SampleDesc.Count,
            static_cast<unsigned>(modDesc.SwapEffect),
            modDesc.BufferCount,
            modDesc.Flags);

        if (modDesc.OutputWindow) {
            WindowHooks::AttachGameWindow(modDesc.OutputWindow);
        }

        modDesc.Windowed = TRUE;
        modDesc.Flags &= ~static_cast<UINT>(DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH);

        bool triedFlip = false;
        if (Config::Get().forceFlipModel &&
            modDesc.SampleDesc.Count == 1 &&
            IsFlipCompatibleFormat(modDesc.BufferDesc.Format))
        {
            modDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            modDesc.BufferCount = (std::max)(modDesc.BufferCount, 2u);
            triedFlip = true;
        }

        HRESULT hr = oCreateSwapChain(pFactory, pDevice, &modDesc, ppSwapChain);
        if (FAILED(hr) && triedFlip) {
            Logger::Log(
                "WARNING: FLIP_DISCARD swapchain creation failed (hr=0x%08X); retrying original SwapEffect=%u BufferCount=%u",
                static_cast<unsigned>(hr),
                static_cast<unsigned>(origEffect),
                origBufferCount);
            modDesc.SwapEffect = origEffect;
            modDesc.BufferCount = origBufferCount;
            triedFlip = false;
            hr = oCreateSwapChain(pFactory, pDevice, &modDesc, ppSwapChain);
        }

        if (SUCCEEDED(hr)) {
            g_FlipModelActive.store(IsFlipSwapEffect(modDesc.SwapEffect), std::memory_order_release);
            g_LogicalFullscreen.store(!origWindowed, std::memory_order_release);
            if (ppSwapChain && *ppSwapChain) {
                g_GameSwapChain.store(*ppSwapChain, std::memory_order_release);
            }
            if (modDesc.OutputWindow) {
                const HRESULT assocHr = pFactory->MakeWindowAssociation(modDesc.OutputWindow, DXGI_MWA_NO_ALT_ENTER);
                if (FAILED(assocHr)) {
                    Logger::Log("WARNING: MakeWindowAssociation failed (hr=0x%08X)", static_cast<unsigned>(assocHr));
                }
                WindowHooks::EnforceBorderless(modDesc.OutputWindow);
            }
            Logger::Log(
                "Borderless swapchain created (Windowed=TRUE, MWA_NO_ALT_ENTER, SwapEffect=%u, FlipActive=%d)",
                static_cast<unsigned>(modDesc.SwapEffect),
                g_FlipModelActive.load(std::memory_order_acquire) ? 1 : 0);
        } else {
            Logger::Log("ERROR: CreateSwapChain failed (hr=0x%08X)", static_cast<unsigned>(hr));
        }

        return hr;
    }

    HRESULT STDMETHODCALLTYPE hkCreateSwapChainForHwnd(
        IDXGIFactory2* pFactory,
        IUnknown* pDevice,
        HWND hWnd,
        const DXGI_SWAP_CHAIN_DESC1* pDesc,
        const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* pFullscreenDesc,
        IDXGIOutput* pRestrictToOutput,
        IDXGISwapChain1** ppSwapChain)
    {
        if (t_CreatingDummyDevice || !pFactory || !pDesc) {
            return oCreateSwapChainForHwnd(pFactory, pDevice, hWnd, pDesc, pFullscreenDesc, pRestrictToOutput, ppSwapChain);
        }

        DXGI_SWAP_CHAIN_DESC1 modDesc = *pDesc;
        const bool origWindowed = pFullscreenDesc ? (pFullscreenDesc->Windowed != FALSE) : true;
        const DXGI_SWAP_EFFECT origEffect = modDesc.SwapEffect;
        const UINT origBufferCount = modDesc.BufferCount;

        DXGI_SWAP_CHAIN_FULLSCREEN_DESC modFsDesc{};
        const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* pFsToUse = nullptr;
        if (pFullscreenDesc) {
            modFsDesc = *pFullscreenDesc;
            modFsDesc.Windowed = TRUE;
            pFsToUse = &modFsDesc;
        }

        Logger::Log(
            "CreateSwapChainForHwnd intercepted: hwnd=0x%p %ux%u fmt=%u windowed=%d msaa=%u effect=%u buffers=%u flags=0x%X",
            static_cast<void*>(hWnd),
            modDesc.Width,
            modDesc.Height,
            static_cast<unsigned>(modDesc.Format),
            pFullscreenDesc ? (pFullscreenDesc->Windowed ? 1 : 0) : 1,
            modDesc.SampleDesc.Count,
            static_cast<unsigned>(modDesc.SwapEffect),
            modDesc.BufferCount,
            modDesc.Flags);

        if (hWnd) {
            WindowHooks::AttachGameWindow(hWnd);
        }

        modDesc.Flags &= ~static_cast<UINT>(DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH);

        bool triedFlip = false;
        if (Config::Get().forceFlipModel &&
            modDesc.SampleDesc.Count == 1 &&
            IsFlipCompatibleFormat(modDesc.Format))
        {
            modDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            modDesc.BufferCount = (std::max)(modDesc.BufferCount, 2u);
            triedFlip = true;
        }

        HRESULT hr = oCreateSwapChainForHwnd(pFactory, pDevice, hWnd, &modDesc, pFsToUse, nullptr, ppSwapChain);
        if (FAILED(hr) && triedFlip) {
            Logger::Log(
                "WARNING: FLIP_DISCARD CreateSwapChainForHwnd failed (hr=0x%08X); retrying original SwapEffect=%u BufferCount=%u",
                static_cast<unsigned>(hr),
                static_cast<unsigned>(origEffect),
                origBufferCount);
            modDesc.SwapEffect = origEffect;
            modDesc.BufferCount = origBufferCount;
            hr = oCreateSwapChainForHwnd(pFactory, pDevice, hWnd, &modDesc, pFsToUse, nullptr, ppSwapChain);
        }

        if (SUCCEEDED(hr)) {
            g_FlipModelActive.store(IsFlipSwapEffect(modDesc.SwapEffect), std::memory_order_release);
            g_LogicalFullscreen.store(!origWindowed, std::memory_order_release);
            if (ppSwapChain && *ppSwapChain) {
                g_GameSwapChain.store(static_cast<IDXGISwapChain*>(*ppSwapChain), std::memory_order_release);
            }
            if (hWnd) {
                const HRESULT assocHr = pFactory->MakeWindowAssociation(hWnd, DXGI_MWA_NO_ALT_ENTER);
                if (FAILED(assocHr)) {
                    Logger::Log("WARNING: MakeWindowAssociation failed (hr=0x%08X)", static_cast<unsigned>(assocHr));
                }
                WindowHooks::EnforceBorderless(hWnd);
            }
            Logger::Log(
                "Borderless swapchain created (Windowed=TRUE, MWA_NO_ALT_ENTER, SwapEffect=%u, FlipActive=%d)",
                static_cast<unsigned>(modDesc.SwapEffect),
                g_FlipModelActive.load(std::memory_order_acquire) ? 1 : 0);
        } else {
            Logger::Log("ERROR: CreateSwapChainForHwnd failed (hr=0x%08X)", static_cast<unsigned>(hr));
        }

        return hr;
    }

    HRESULT STDMETHODCALLTYPE hkSetFullscreenState(
        IDXGISwapChain* pSwapChain,
        BOOL Fullscreen,
        IDXGIOutput* pTarget)
    {
        if (t_CreatingDummyDevice) {
            return oSetFullscreenState(pSwapChain, Fullscreen, pTarget);
        }

        if (pSwapChain) {
            g_GameSwapChain.store(pSwapChain, std::memory_order_release);
        }

        if (Fullscreen != FALSE) {
            g_LogicalFullscreen.store(true, std::memory_order_release);
            Logger::Log("Blocked SetFullscreenState(TRUE) -> S_OK");
            WindowHooks::EnforceBorderless(WindowHooks::GetGameWindow());
            return S_OK;
        }

        g_LogicalFullscreen.store(false, std::memory_order_release);
        const HRESULT hr = oSetFullscreenState(pSwapChain, FALSE, nullptr);
        WindowHooks::EnforceBorderless(WindowHooks::GetGameWindow());
        return hr;
    }

    HRESULT STDMETHODCALLTYPE hkGetFullscreenState(
        IDXGISwapChain* pSwapChain,
        BOOL* pFullscreen,
        IDXGIOutput** ppTarget)
    {
        if (t_CreatingDummyDevice) {
            return oGetFullscreenState(pSwapChain, pFullscreen, ppTarget);
        }

        const IDXGISwapChain* gameSc = g_GameSwapChain.load(std::memory_order_acquire);
        if (g_LogicalFullscreen.load(std::memory_order_acquire) && (gameSc == nullptr || gameSc == pSwapChain)) {
            if (pFullscreen) {
                *pFullscreen = TRUE;
            }
            if (ppTarget) {
                *ppTarget = nullptr;
                if (pSwapChain) {
                    pSwapChain->GetContainingOutput(ppTarget);
                }
            }
            if (!g_LoggedGetFullscreenSpoof.exchange(true, std::memory_order_acq_rel)) {
                Logger::Log("GetFullscreenState spoofed -> TRUE (swapchain remains borderless windowed)");
            }
            return S_OK;
        }

        return oGetFullscreenState(pSwapChain, pFullscreen, ppTarget);
    }

    HRESULT STDMETHODCALLTYPE hkResizeBuffers(
        IDXGISwapChain* pSwapChain,
        UINT BufferCount,
        UINT Width,
        UINT Height,
        DXGI_FORMAT NewFormat,
        UINT SwapChainFlags)
    {
        if (t_CreatingDummyDevice) {
            return oResizeBuffers(pSwapChain, BufferCount, Width, Height, NewFormat, SwapChainFlags);
        }

        SwapChainFlags &= ~static_cast<UINT>(DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH);
        if (g_FlipModelActive.load(std::memory_order_acquire) && BufferCount == 1) {
            BufferCount = 2;
        }

        const HRESULT hr = oResizeBuffers(pSwapChain, BufferCount, Width, Height, NewFormat, SwapChainFlags);
        Logger::Log(
            "ResizeBuffers(%u, %ux%u, fmt=%u, flags=0x%X) -> hr=0x%08X",
            BufferCount,
            Width,
            Height,
            static_cast<unsigned>(NewFormat),
            SwapChainFlags,
            static_cast<unsigned>(hr));

        WindowHooks::EnforceBorderless(WindowHooks::GetGameWindow());
        return hr;
    }

    HRESULT STDMETHODCALLTYPE hkResizeTarget(
        IDXGISwapChain* pSwapChain,
        const DXGI_MODE_DESC* pNewTargetParameters)
    {
        if (t_CreatingDummyDevice || !pNewTargetParameters) {
            return oResizeTarget(pSwapChain, pNewTargetParameters);
        }

        const RECT mon = WindowHooks::GetTargetMonitorRect();
        const UINT monW = static_cast<UINT>((std::max)(1L, mon.right - mon.left));
        const UINT monH = static_cast<UINT>((std::max)(1L, mon.bottom - mon.top));

        DXGI_MODE_DESC mod = *pNewTargetParameters;
        mod.Width = monW;
        mod.Height = monH;
        mod.RefreshRate = DXGI_RATIONAL{ 0, 0 };
        mod.ScanlineOrdering = DXGI_MODE_SCANLINE_ORDER_UNSPECIFIED;
        mod.Scaling = DXGI_MODE_SCALING_UNSPECIFIED;

        const HRESULT hr = oResizeTarget(pSwapChain, &mod);
        Logger::Log(
            "ResizeTarget locked to %ux%u (requested %ux%u) -> hr=0x%08X",
            monW,
            monH,
            pNewTargetParameters->Width,
            pNewTargetParameters->Height,
            static_cast<unsigned>(hr));

        WindowHooks::EnforceBorderless(WindowHooks::GetGameWindow());
        return hr;
    }

    bool InstallVtableHook(const char* name, void* target, void* detour, void** original) {
        if (!target) {
            Logger::Log("WARNING: %s vtable target is null", name);
            return false;
        }

        const MH_STATUS createStatus = MH_CreateHook(target, detour, original);
        if (createStatus != MH_OK) {
            Logger::Log("WARNING: MH_CreateHook(%s) failed: %s", name, MH_StatusToString(createStatus));
            return false;
        }

        Logger::Log("Queued %s hook at 0x%p", name, target);
        return true;
    }
}

namespace DxgiHooks {
    bool Install() {
        HMODULE hDxgi = LoadLibraryW(L"dxgi.dll");
        HMODULE hD3d11 = LoadLibraryW(L"d3d11.dll");
        if (!hDxgi || !hD3d11) {
            Logger::Log("ERROR: Failed to load dxgi.dll (0x%p) or d3d11.dll (0x%p)", static_cast<void*>(hDxgi), static_cast<void*>(hD3d11));
            return false;
        }

        auto pCreateDXGIFactory1 = reinterpret_cast<CreateDXGIFactory1_t>(GetProcAddress(hDxgi, "CreateDXGIFactory1"));
        auto pD3D11CreateDevice = reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(GetProcAddress(hD3d11, "D3D11CreateDevice"));
        if (!pCreateDXGIFactory1 || !pD3D11CreateDevice) {
            Logger::Log("ERROR: Failed to resolve CreateDXGIFactory1 or D3D11CreateDevice");
            return false;
        }

        void* pCreateSwapChain        = nullptr;
        void* pCreateSwapChainForHwnd = nullptr;
        void* pSetFullscreenState     = nullptr;
        void* pGetFullscreenState     = nullptr;
        void* pResizeBuffers          = nullptr;
        void* pResizeTarget           = nullptr;

        {
            ScopedDummyGuard guard;

            HWND dummyHwnd = CreateWindowExW(
                0,
                L"STATIC",
                L"BorderlessDE_Probe",
                WS_OVERLAPPED,
                0, 0, 64, 64,
                nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);

            if (!dummyHwnd) {
                Logger::Log("ERROR: Failed to create dummy window for DXGI vtable probe (err=%lu)", GetLastError());
                return false;
            }

            IDXGIFactory1* pFactory = nullptr;
            IDXGIFactory2* pFactory2 = nullptr;
            ID3D11Device* pDevice = nullptr;
            ID3D11DeviceContext* pContext = nullptr;
            IDXGISwapChain* pSwapChain = nullptr;

            HRESULT hr = pCreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&pFactory));
            if (SUCCEEDED(hr) && pFactory) {
                const D3D_FEATURE_LEVEL levels[] = {
                    D3D_FEATURE_LEVEL_11_0,
                    D3D_FEATURE_LEVEL_10_0
                };
                hr = pD3D11CreateDevice(
                    nullptr,
                    D3D_DRIVER_TYPE_HARDWARE,
                    nullptr,
                    0,
                    levels,
                    static_cast<UINT>(sizeof(levels) / sizeof(levels[0])),
                    D3D11_SDK_VERSION,
                    &pDevice,
                    nullptr,
                    &pContext);

                if (FAILED(hr)) {
                    Logger::Log("WARNING: Hardware D3D11CreateDevice failed (hr=0x%08X); trying WARP", static_cast<unsigned>(hr));
                    hr = pD3D11CreateDevice(
                        nullptr,
                        D3D_DRIVER_TYPE_WARP,
                        nullptr,
                        0,
                        levels,
                        static_cast<UINT>(sizeof(levels) / sizeof(levels[0])),
                        D3D11_SDK_VERSION,
                        &pDevice,
                        nullptr,
                        &pContext);
                }
            }

            if (SUCCEEDED(hr) && pFactory && pDevice) {
                DXGI_SWAP_CHAIN_DESC desc{};
                desc.BufferCount = 1;
                desc.BufferDesc.Width = 64;
                desc.BufferDesc.Height = 64;
                desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                desc.OutputWindow = dummyHwnd;
                desc.SampleDesc.Count = 1;
                desc.SampleDesc.Quality = 0;
                desc.Windowed = TRUE;
                desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

                hr = pFactory->CreateSwapChain(pDevice, &desc, &pSwapChain);
                if (SUCCEEDED(hr) && pSwapChain) {
                    void** factoryVtbl = *reinterpret_cast<void***>(pFactory);
                    void** swapChainVtbl = *reinterpret_cast<void***>(pSwapChain);

                    pCreateSwapChain    = factoryVtbl[kIdxgiFactoryCreateSwapChainSlot];
                    pSetFullscreenState = swapChainVtbl[kIdxgiSwapChainSetFullscreenStateSlot];
                    pGetFullscreenState = swapChainVtbl[kIdxgiSwapChainGetFullscreenStateSlot];
                    pResizeBuffers      = swapChainVtbl[kIdxgiSwapChainResizeBuffersSlot];
                    pResizeTarget       = swapChainVtbl[kIdxgiSwapChainResizeTargetSlot];

                    if (SUCCEEDED(pFactory->QueryInterface(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&pFactory2))) && pFactory2) {
                        void** factory2Vtbl = *reinterpret_cast<void***>(pFactory2);
                        pCreateSwapChainForHwnd = factory2Vtbl[kIdxgiFactory2CreateSwapChainForHwndSlot];
                    }
                } else {
                    Logger::Log("ERROR: Dummy CreateSwapChain failed (hr=0x%08X)", static_cast<unsigned>(hr));
                }
            } else {
                Logger::Log("ERROR: Dummy DXGI/D3D11 setup failed (hr=0x%08X)", static_cast<unsigned>(hr));
            }

            if (pSwapChain) pSwapChain->Release();
            if (pFactory2)  pFactory2->Release();
            if (pContext)   pContext->Release();
            if (pDevice)    pDevice->Release();
            if (pFactory)   pFactory->Release();
            DestroyWindow(dummyHwnd);
        }

        if (!pCreateSwapChain || !pSetFullscreenState || !pGetFullscreenState || !pResizeBuffers || !pResizeTarget) {
            Logger::Log("ERROR: Missing required DXGI vtable pointers; DXGI hooks aborted");
            return false;
        }

        bool ok = true;
        ok &= InstallVtableHook(
            "IDXGIFactory::CreateSwapChain",
            pCreateSwapChain,
            reinterpret_cast<void*>(&hkCreateSwapChain),
            reinterpret_cast<void**>(&oCreateSwapChain));

        if (pCreateSwapChainForHwnd) {
            ok &= InstallVtableHook(
                "IDXGIFactory2::CreateSwapChainForHwnd",
                pCreateSwapChainForHwnd,
                reinterpret_cast<void*>(&hkCreateSwapChainForHwnd),
                reinterpret_cast<void**>(&oCreateSwapChainForHwnd));
        } else {
            Logger::Log("INFO: IDXGIFactory2 unavailable; skipping CreateSwapChainForHwnd hook");
        }

        ok &= InstallVtableHook(
            "IDXGISwapChain::SetFullscreenState",
            pSetFullscreenState,
            reinterpret_cast<void*>(&hkSetFullscreenState),
            reinterpret_cast<void**>(&oSetFullscreenState));

        ok &= InstallVtableHook(
            "IDXGISwapChain::GetFullscreenState",
            pGetFullscreenState,
            reinterpret_cast<void*>(&hkGetFullscreenState),
            reinterpret_cast<void**>(&oGetFullscreenState));

        ok &= InstallVtableHook(
            "IDXGISwapChain::ResizeBuffers",
            pResizeBuffers,
            reinterpret_cast<void*>(&hkResizeBuffers),
            reinterpret_cast<void**>(&oResizeBuffers));

        ok &= InstallVtableHook(
            "IDXGISwapChain::ResizeTarget",
            pResizeTarget,
            reinterpret_cast<void*>(&hkResizeTarget),
            reinterpret_cast<void**>(&oResizeTarget));

        return ok;
    }

    void Uninstall() {
        g_FlipModelActive.store(false, std::memory_order_release);
        g_LogicalFullscreen.store(false, std::memory_order_release);
        g_GameSwapChain.store(nullptr, std::memory_order_release);
        g_LoggedGetFullscreenSpoof.store(false, std::memory_order_release);
    }
}
