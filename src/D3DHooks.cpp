#include "src/D3DHooks.h"
#include <d3dcompiler.h>
#include <unordered_map>
#include <vector>
#include "src/shaders/shaders.h"
#include "src/Config.h"

#pragma comment(lib, "d3d9.lib")
#pragma comment(lib, "d3dcompiler.lib")

namespace D3D {

    EndScene_t g_OriginalEndScene = nullptr;
    Reset_t g_OriginalReset = nullptr;
    SetPixelShader_t g_OriginalSetPixelShader = nullptr;
    DrawIndexedPrimitive_t g_OriginalDrawIndexedPrimitive = nullptr;
    DrawPrimitive_t g_OriginalDrawPrimitive = nullptr;
    WNDPROC g_OriginalWndProc = nullptr;
    SetSamplerState_t oSetSamplerState = nullptr;

    IDirect3DPixelShader9* g_FxaaShader = nullptr;
    IDirect3DPixelShader9* g_CasShader = nullptr;
    IDirect3DTexture9* g_SceneTexture = nullptr;
    IDirect3DSurface9* g_SceneSurface = nullptr;

    //bool g_EnableFXAA = true;
    //bool g_EnableCAS = true;

    bool g_FXAAAppliedThisFrame = false;
    bool g_CASAppliedThisFrame = false;
    bool g_SplitScreen = false;
    float g_BlurStrength = 1.0f;
    float g_Threshold = 0.15f;
    //float g_Sharpness = 0.7f;

    std::unordered_map<IDirect3DPixelShader9*, int> g_ShaderTypes;
    int g_CurrentShaderType = 0; // 0=normal, 1=HUD, 2=PP

    bool g_Initialized = false;

    struct Vertex { float x, y, z, rhw, u, v; };

    void DrawFullscreenQuad(IDirect3DDevice9* pDevice) {
        D3DVIEWPORT9 vp;
        pDevice->GetViewport(&vp);
        auto w = (float)vp.Width;
        auto h = (float)vp.Height;

        Vertex quad[] = {
            { -0.5f, -0.5f, 0.5f, 1.0f, 0.0f, 0.0f },
            { w - 0.5f,-0.5f, 0.5f, 1.0f, 1.0f, 0.0f },
            { -0.5f, h - 0.5f,0.5f, 1.0f, 0.0f, 1.0f },
            { w - 0.5f,h - 0.5f,0.5f, 1.0f, 1.0f, 1.0f }
        };

        pDevice->SetVertexShader(nullptr);
        pDevice->SetVertexDeclaration(nullptr);
        pDevice->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(Vertex));
    }

    void UpdateBackbuffer(IDirect3DDevice9* pDevice) {
        IDirect3DSurface9* pBackBuffer = nullptr;
        if (SUCCEEDED(pDevice->GetRenderTarget(0, &pBackBuffer)) && pBackBuffer) {
            D3DSURFACE_DESC desc;
            pBackBuffer->GetDesc(&desc);

            if (!g_SceneTexture) {
                pDevice->CreateTexture(desc.Width, desc.Height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &g_SceneTexture, nullptr);
                if (g_SceneTexture) g_SceneTexture->GetSurfaceLevel(0, &g_SceneSurface);
            }

            if (g_SceneSurface) {
                pDevice->StretchRect(pBackBuffer, nullptr, g_SceneSurface, nullptr, D3DTEXF_NONE);
            }
            pBackBuffer->Release();
        }
    }

    void RenderPass(IDirect3DDevice9* pDevice, IDirect3DPixelShader9* pShader, float* params) {
        UpdateBackbuffer(pDevice);

        if (g_SceneTexture) {
            IDirect3DStateBlock9* pState = nullptr;
            pDevice->CreateStateBlock(D3DSBT_ALL, &pState);

            D3DVIEWPORT9 vp;
            pDevice->GetViewport(&vp);
            float rcpFrame[4] = { 1.0f / vp.Width, 1.0f / vp.Height, 0.0f, 0.0f };

            // Backup Backbuffer RT
            IDirect3DSurface9* pOriginalRT = nullptr;
            pDevice->GetRenderTarget(0, &pOriginalRT);

            pDevice->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
            pDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
            pDevice->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
            pDevice->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
            pDevice->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);

            pDevice->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
            pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
            pDevice->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
            pDevice->SetRenderState(D3DRS_FOGENABLE, FALSE);
            pDevice->SetRenderState(D3DRS_ZENABLE, FALSE);
            pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);

            pDevice->SetRenderTarget(0, pOriginalRT);
            pDevice->SetPixelShader(pShader);
            pDevice->SetTexture(0, g_SceneTexture);
            pDevice->SetPixelShaderConstantF(0, rcpFrame, 1);
            pDevice->SetPixelShaderConstantF(1, params, 1);

            DrawFullscreenQuad(pDevice);

            if (pOriginalRT) pOriginalRT->Release();
            if (pState) { pState->Apply(); pState->Release(); }
        }
    }

    void ApplyFXAA(IDirect3DDevice9* pDevice) {
        if (Config::EnableFXAA && g_FxaaShader && !g_FXAAAppliedThisFrame) {
            float params[4] = { g_BlurStrength, g_Threshold, g_SplitScreen ? 1.0f : 0.0f, 0.0f };
            RenderPass(pDevice, g_FxaaShader, params);
            g_FXAAAppliedThisFrame = true;
        }
    }

    void ApplyCAS(IDirect3DDevice9* pDevice) {
        if (Config::EnableCAS && g_CasShader && !g_CASAppliedThisFrame) {
            float params[4] = { Config::CASSharpness, g_SplitScreen ? 1.0f : 0.0f, 0.0f, 0.0f };
            RenderPass(pDevice, g_CasShader, params);
            g_CASAppliedThisFrame = true;
        }
    }

    //idk if I even need this
    DWORD CRC32(const void* data, size_t length) {
        DWORD crc = 0xFFFFFFFF;
        const BYTE* p = (const BYTE*)data;
        for (size_t i = 0; i < length; i++) {
            crc ^= p[i];
            for (int j = 0; j < 8; j++) {
                crc = (crc >> 1) ^ (0xEDB88320 & (-(int)(crc & 1)));
            }
        }
        return ~crc;
    }

    HRESULT WINAPI hkSetPixelShader(IDirect3DDevice9* pDevice, IDirect3DPixelShader9* pShader) {
        if (!pShader) {
            g_CurrentShaderType = 0;
            return g_OriginalSetPixelShader(pDevice, pShader);
        }

        auto it = g_ShaderTypes.find(pShader);
        if (it == g_ShaderTypes.end()) {
            int type = 0;
            UINT size = 0;
            if (SUCCEEDED(pShader->GetFunction(nullptr, &size)) && size > 0) {
                std::vector<BYTE> data(size);
                if (SUCCEEDED(pShader->GetFunction(data.data(), &size))) {
                    DWORD crc = CRC32(data.data(), size);
                    if (crc == 0x1A191964) type = 1;      // HUD
                    else if (crc == 0x5E0543B0) type = 2; // PP
                }
            }
            g_ShaderTypes[pShader] = type;
            g_CurrentShaderType = type;
        } else {
            g_CurrentShaderType = it->second;
        }

        return g_OriginalSetPixelShader(pDevice, pShader);
    }

    HRESULT WINAPI hkDrawIndexedPrimitive(IDirect3DDevice9* pDevice, D3DPRIMITIVETYPE Type, INT BaseVertexIndex, UINT MinVertexIndex, UINT NumVertices, UINT startIndex, UINT primCount) {
        int currentType = g_CurrentShaderType;

        if (currentType == 1) { //before HUD, before PP is cooked
            ApplyFXAA(pDevice);
            ApplyCAS(pDevice);
        }

        return g_OriginalDrawIndexedPrimitive(pDevice, Type, BaseVertexIndex, MinVertexIndex, NumVertices, startIndex, primCount);
    }

    HRESULT WINAPI hkDrawPrimitive(IDirect3DDevice9* pDevice, D3DPRIMITIVETYPE PrimitiveType, UINT StartVertex, UINT PrimitiveCount) {
        int currentType = g_CurrentShaderType;

        if (currentType == 1) {
            ApplyFXAA(pDevice);
            ApplyCAS(pDevice);
        }

        return g_OriginalDrawPrimitive(pDevice, PrimitiveType, StartVertex, PrimitiveCount);
    }

    HRESULT WINAPI hkEndScene(IDirect3DDevice9* pDevice) {
        if (!g_Initialized) {
            ID3DBlob* pCode = nullptr;
            ID3DBlob* pErr = nullptr;
            D3DCompile(Shaders::FxaaShaderSrc, strlen(Shaders::FxaaShaderSrc), nullptr, nullptr, nullptr, "main", "ps_3_0", 0, 0, &pCode, &pErr);
            if (pErr) pErr->Release();
            if (pCode) {
                pDevice->CreatePixelShader((DWORD*)pCode->GetBufferPointer(), &g_FxaaShader);
                pCode->Release();
            }

            pCode = nullptr;
            pErr = nullptr;
            D3DCompile(Shaders::CasShaderSrc, strlen(Shaders::CasShaderSrc), nullptr, nullptr, nullptr, "main", "ps_3_0", 0, 0, &pCode, &pErr);
            if (pErr) pErr->Release();
            if (pCode) {
                pDevice->CreatePixelShader((DWORD*)pCode->GetBufferPointer(), &g_CasShader);
                pCode->Release();
            }

            g_Initialized = true;
        }

        ApplyFXAA(pDevice);
        ApplyCAS(pDevice);

        g_FXAAAppliedThisFrame = false;
        g_CASAppliedThisFrame = false;

        return g_OriginalEndScene(pDevice);
    }

    HRESULT WINAPI hkReset(IDirect3DDevice9* pDevice, D3DPRESENT_PARAMETERS* pParams) {
        g_ShaderTypes.clear();
        g_CurrentShaderType = 0;

        //release D3D resources safely
        if (g_FxaaShader) { g_FxaaShader->Release(); g_FxaaShader = nullptr; }
        if (g_CasShader) { g_CasShader->Release(); g_CasShader = nullptr; }
        if (g_SceneSurface) { g_SceneSurface->Release(); g_SceneSurface = nullptr; }
        if (g_SceneTexture) { g_SceneTexture->Release(); g_SceneTexture = nullptr; }

        g_Initialized = false;

        return g_OriginalReset(pDevice, pParams);
    }

    HRESULT __stdcall hkSetSamplerState(IDirect3DDevice9* pDevice, DWORD Sampler, D3DSAMPLERSTATETYPE Type, DWORD Value) //force 16x af
    {
        if (Type == D3DSAMP_MAGFILTER || Type == D3DSAMP_MINFILTER || Type == D3DSAMP_MIPFILTER)
        {
            Value = D3DTEXF_ANISOTROPIC;
            oSetSamplerState(pDevice, Sampler, D3DSAMP_MAXANISOTROPY, 16);
        }

        if (Type == D3DSAMP_MAXANISOTROPY) //annoying I have to do this as well
        {
            Value = 16;
        }

        return oSetSamplerState(pDevice, Sampler, Type, Value);
    }

    void HookD3D9(HWND hwnd)
    {
        IDirect3D9* pD3D = Direct3DCreate9(D3D_SDK_VERSION);
        if (!pD3D)
        {
            DEBUG_LOG("Failed to create D3D9 for vtable steal");
            return;
        }

        D3DPRESENT_PARAMETERS d3dpp = {};
        d3dpp.Windowed       = TRUE;
        d3dpp.SwapEffect     = D3DSWAPEFFECT_DISCARD;
        d3dpp.hDeviceWindow  = hwnd;

        IDirect3DDevice9* pDummy = nullptr;
        HRESULT hr = pD3D->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd,D3DCREATE_SOFTWARE_VERTEXPROCESSING, &d3dpp, &pDummy);

        if (SUCCEEDED(hr))
        {
            void** vtable = *reinterpret_cast<void***>(pDummy);

            //IDirect3DDevice9::SetSamplerState is vtable index 69
            void* pSetSamplerState = vtable[69];

            MH_CreateHook(pSetSamplerState, &hkSetSamplerState, reinterpret_cast<LPVOID*>(&oSetSamplerState));
            MH_CreateHook(vtable[42], (void*)hkEndScene, (void**)&g_OriginalEndScene);
            MH_CreateHook(vtable[16], (void*)hkReset, (void**)&g_OriginalReset);
            MH_CreateHook(vtable[107], (void*)hkSetPixelShader, (void**)&g_OriginalSetPixelShader);
            MH_CreateHook(vtable[82], (void*)hkDrawIndexedPrimitive, (void**)&g_OriginalDrawIndexedPrimitive);
            MH_CreateHook(vtable[81], (void*)hkDrawPrimitive, (void**)&g_OriginalDrawPrimitive);
            MH_EnableHook(MH_ALL_HOOKS);
            DEBUG_LOG("SetSamplerState hooked, 16x AF enabled");

            pDummy->Release();
        }
        else{
            DEBUG_LOG("Failed to create dummy D3D9 device (HRESULT: 0x%08X)", hr);
        }
        pD3D->Release();
    }
}