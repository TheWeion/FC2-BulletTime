#include "screen.h"

#include "engine.h"
#include "shaders/slow_ps.h"

#include <d3d9.h>

#include <algorithm>
#include <atomic>

namespace {
    using BulletTime::Field;

    // The engine's own Direct3D device class: EndScene, found by its body past the bytes other plugins'
    // hooks overwrite, and Reset, both taking only `this`. It holds the game's device.
    using EndSceneFn = HRESULT(__fastcall*)(void* self, void* unused);
    using ResetFn = bool(__fastcall*)(void* self, void* unused);
    FCSE::Relocation<EndSceneFn> g_endScene{
        FCSE::Pattern("?? ?? ?? ?? ?? ?? ?? 8B 41 38 8B 08 8B 91 A8 00 00 00 50 FF D2 C3")};
    FCSE::Relocation<ResetFn> g_reset{FCSE::Uplay(0x00422630)};
    constexpr ptrdiff_t kDevice = 0x38;
    EndSceneFn g_originalEndScene = nullptr;
    ResetFn g_originalReset = nullptr;

    std::atomic<float> g_amount{0.0f};
    std::atomic<float> g_pulse{0.0f};
    std::atomic<float> g_charge{-1.0f};

    // The render thread's, made on first use and let go as the device resets.
    IDirect3DStateBlock9* g_state = nullptr;
    IDirect3DPixelShader9* g_shader = nullptr;
    IDirect3DTexture9* g_copy = nullptr;
    // Set when the device refuses one of them, so it is not asked every frame.
    bool g_refused = false;

    template <class T>
    void Release(T*& object) {
        if (object != nullptr) {
            object->Release();
            object = nullptr;
        }
    }

    void ReleaseAll() {
        Release(g_state);
        Release(g_shader);
        Release(g_copy);
        g_refused = false;
    }

    bool Make(IDirect3DDevice9* device, const D3DSURFACE_DESC& frame) {
        if (g_refused) {
            return false;
        }
        if (g_copy != nullptr) {
            return true;
        }
        if (FAILED(device->CreateStateBlock(D3DSBT_ALL, &g_state)) ||
            FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(kSlowPixelShader), &g_shader)) ||
            FAILED(device->CreateTexture(frame.Width, frame.Height, 1, D3DUSAGE_RENDERTARGET, frame.Format,
                                         D3DPOOL_DEFAULT, &g_copy, nullptr))) {
            ReleaseAll();
            g_refused = true;
            FCSE::Logf("screen: the device refused the effect's objects, so bullet time is not drawn");
            return false;
        }
        return true;
    }

    void DrawEffect(IDirect3DDevice9* device, IDirect3DSurface9* frame, const D3DSURFACE_DESC& desc, float amount) {
        IDirect3DSurface9* copy = nullptr;
        if (!Make(device, desc) || FAILED(g_copy->GetSurfaceLevel(0, &copy))) {
            return;
        }
        const bool copied = SUCCEEDED(device->StretchRect(frame, nullptr, copy, nullptr, D3DTEXF_NONE));
        Release(copy);
        if (!copied || FAILED(g_state->Capture())) {
            return;
        }

        const struct {
            D3DRENDERSTATETYPE state;
            DWORD value;
        } states[] = {
            {D3DRS_ZENABLE, D3DZB_FALSE},
            {D3DRS_ZWRITEENABLE, FALSE},
            {D3DRS_CULLMODE, D3DCULL_NONE},
            {D3DRS_FOGENABLE, FALSE},
            {D3DRS_STENCILENABLE, FALSE},
            {D3DRS_SCISSORTESTENABLE, FALSE},
            {D3DRS_ALPHATESTENABLE, FALSE},
            {D3DRS_ALPHABLENDENABLE, FALSE},
            {D3DRS_SRGBWRITEENABLE, FALSE},
            {D3DRS_CLIPPLANEENABLE, 0},
            {D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE},
        };
        for (const auto& [state, value] : states) {
            device->SetRenderState(state, value);
        }
        const struct {
            D3DSAMPLERSTATETYPE state;
            DWORD value;
        } samplers[] = {
            {D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP}, {D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP},
            {D3DSAMP_MAGFILTER, D3DTEXF_LINEAR},   {D3DSAMP_MINFILTER, D3DTEXF_LINEAR},
            {D3DSAMP_MIPFILTER, D3DTEXF_NONE},     {D3DSAMP_SRGBTEXTURE, FALSE},
        };
        for (const auto& [state, value] : samplers) {
            device->SetSamplerState(0, state, value);
        }

        const float width = static_cast<float>(desc.Width);
        const float height = static_cast<float>(desc.Height);
        const float look[4] = {amount, g_pulse, 0.0f, 0.0f};
        const struct {
            float x, y, z, rhw, u, v;
        } quad[] = {
            {-0.5f, -0.5f, 0.0f, 1.0f, 0.0f, 0.0f},
            {width - 0.5f, -0.5f, 0.0f, 1.0f, 1.0f, 0.0f},
            {-0.5f, height - 0.5f, 0.0f, 1.0f, 0.0f, 1.0f},
            {width - 0.5f, height - 0.5f, 0.0f, 1.0f, 1.0f, 1.0f},
        };
        device->SetVertexShader(nullptr);
        device->SetPixelShader(g_shader);
        device->SetPixelShaderConstantF(0, look, 1);
        device->SetTexture(0, g_copy);
        device->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
        device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(quad[0]));
        g_state->Apply();
    }

    // A thin bar at the bottom middle. Clear fills a rectangle without touching any state.
    void DrawMeter(IDirect3DDevice9* device, const D3DSURFACE_DESC& desc, float charge) {
        const LONG height = static_cast<LONG>(desc.Height);
        const LONG width = height / 4;
        const LONG thick = (std::max)(height / 270, 2L);
        const LONG left = (static_cast<LONG>(desc.Width) - width) / 2;
        const LONG top = height - height / 16;
        const LONG full = left + static_cast<LONG>(static_cast<float>(width) * charge);
        const D3DRECT back = {left - 1, top - 1, left + width + 1, top + thick + 1};
        const D3DRECT bar = {left, top, full, top + thick};
        device->Clear(1, &back, D3DCLEAR_TARGET, D3DCOLOR_XRGB(20, 24, 28), 1.0f, 0);
        if (full > left) {
            device->Clear(1, &bar, D3DCLEAR_TARGET, D3DCOLOR_XRGB(150, 205, 235), 1.0f, 0);
        }
    }

    void Draw(IDirect3DDevice9* device) {
        const float amount = g_amount;
        const float charge = g_charge;
        if ((amount <= 0.0f && charge < 0.0f) || device->TestCooperativeLevel() != D3D_OK) {
            return;
        }
        // The pass that finishes the picture is the one into the back buffer with no depth bound; the
        // interface is drawn after it.
        IDirect3DSurface9* target = nullptr;
        IDirect3DSurface9* backBuffer = nullptr;
        IDirect3DSurface9* depth = nullptr;
        device->GetRenderTarget(0, &target);
        device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer);
        device->GetDepthStencilSurface(&depth);
        if (target != nullptr && target == backBuffer && depth == nullptr) {
            D3DSURFACE_DESC desc = {};
            target->GetDesc(&desc);
            if (amount > 0.0f) {
                DrawEffect(device, target, desc, amount);
            }
            if (charge >= 0.0f) {
                DrawMeter(device, desc, charge);
            }
        }
        Release(target);
        Release(backBuffer);
        Release(depth);
    }

    HRESULT __fastcall EndSceneDetour(void* self, void* unused) {
        if (IDirect3DDevice9* device = Field<IDirect3DDevice9*>(self, kDevice)) {
            Draw(device);
        }
        return g_originalEndScene(self, unused);
    }

    bool __fastcall ResetDetour(void* self, void* unused) {
        ReleaseAll();
        return g_originalReset(self, unused);
    }
}

bool BulletTime::Screen::Install() {
    // Without the reset's hook the effect's objects would make the device's reset fail.
    if (!Hook(g_reset, &ResetDetour, &g_originalReset) || !Hook(g_endScene, &EndSceneDetour, &g_originalEndScene)) {
        FCSE::Logf("screen: the frame cannot be hooked, so bullet time is not drawn");
        return false;
    }
    return true;
}

void BulletTime::Screen::Set(float amount, float pulse, float charge) {
    g_amount = amount;
    g_pulse = pulse;
    g_charge = charge;
}
