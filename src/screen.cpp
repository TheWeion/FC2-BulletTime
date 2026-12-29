#include "screen.h"

#include "engine.h"
#include "shaders/gauge_ps.h"
#include "shaders/ripple_ps.h"
#include "shaders/slow_ps.h"
#include "shaders/smear_ps.h"

#include <d3d9.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <numbers>
#include <vector>

namespace {
    using BulletTime::Field;
    using BulletTime::Ring;
    using BulletTime::View;
    using BulletTime::Wake;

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
    std::atomic<float> g_charge{1.0f};
    std::atomic<float> g_opacity{0.0f};

    // Between the game's thread and the render thread.
    std::mutex g_lock;
    std::vector<Wake> g_wakes;

    // The render thread's, made on first use and let go as the device resets.
    IDirect3DStateBlock9* g_state = nullptr;
    IDirect3DPixelShader9* g_slow = nullptr;
    IDirect3DPixelShader9* g_ripple = nullptr;
    IDirect3DPixelShader9* g_smear = nullptr;
    IDirect3DPixelShader9* g_gauge = nullptr;
    // The finished picture, and the world before it is finished.
    IDirect3DTexture9* g_copy = nullptr;
    IDirect3DTexture9* g_worldCopy = nullptr;
    // Set when the device refuses one of them, so it is not asked every frame.
    bool g_refused = false;
    // The render thread's too: the rings of this frame, and the size of the largest pass a view was read from.
    std::vector<Ring> g_rings;
    UINT g_viewWidth = 0;

    template <class T>
    void Release(T*& object) {
        if (object != nullptr) {
            object->Release();
            object = nullptr;
        }
    }

    void ReleaseAll() {
        Release(g_state);
        Release(g_slow);
        Release(g_ripple);
        Release(g_smear);
        Release(g_gauge);
        Release(g_copy);
        Release(g_worldCopy);
        g_refused = false;
    }

    bool Make(IDirect3DDevice9* device) {
        if (g_refused) {
            return false;
        }
        if (g_gauge != nullptr) {
            return true;
        }
        const char* making = "state block";
        HRESULT made = device->CreateStateBlock(D3DSBT_ALL, &g_state);
        const struct {
            const char* name;
            const uint32_t* code;
            IDirect3DPixelShader9** shader;
        } shaders[] = {
            {"tint", kSlowPixelShader, &g_slow},
            {"ripple", kRipplePixelShader, &g_ripple},
            {"smear", kSmearPixelShader, &g_smear},
            {"gauge", kGaugePixelShader, &g_gauge},
        };
        for (const auto& [name, code, shader] : shaders) {
            if (SUCCEEDED(made)) {
                making = name;
                made = device->CreatePixelShader(reinterpret_cast<const DWORD*>(code), shader);
            }
        }
        if (FAILED(made)) {
            ReleaseAll();
            g_refused = true;
            FCSE::Logf("screen: the device refused the %s (0x%08lX), so bullet time is not drawn", making,
                       static_cast<unsigned long>(made));
            return false;
        }
        return true;
    }

    // Copies what is drawn so far, resolved, into `to`, and has the shaders read it.
    bool Copy(IDirect3DDevice9* device, IDirect3DSurface9* frame, const D3DSURFACE_DESC& desc,
              IDirect3DTexture9*& to) {
        D3DSURFACE_DESC had = {};
        if (to != nullptr) {
            to->GetLevelDesc(0, &had);
        }
        if (had.Width != desc.Width || had.Height != desc.Height || had.Format != desc.Format) {
            Release(to);
            if (FAILED(device->CreateTexture(desc.Width, desc.Height, 1, D3DUSAGE_RENDERTARGET, desc.Format,
                                             D3DPOOL_DEFAULT, &to, nullptr))) {
                return false;
            }
        }
        IDirect3DSurface9* copy = nullptr;
        if (FAILED(to->GetSurfaceLevel(0, &copy))) {
            return false;
        }
        device->SetTexture(0, to);
        const bool copied = SUCCEEDED(device->StretchRect(frame, nullptr, copy, nullptr, D3DTEXF_NONE));
        Release(copy);
        return copied;
    }

    void SetStates(IDirect3DDevice9* device) {
        const struct {
            D3DRENDERSTATETYPE state;
            DWORD value;
        } states[] = {
            {D3DRS_ZENABLE, D3DZB_FALSE},
            {D3DRS_ZWRITEENABLE, FALSE},
            {D3DRS_FILLMODE, D3DFILL_SOLID},
            {D3DRS_CULLMODE, D3DCULL_NONE},
            {D3DRS_FOGENABLE, FALSE},
            {D3DRS_STENCILENABLE, FALSE},
            {D3DRS_SCISSORTESTENABLE, FALSE},
            {D3DRS_ALPHATESTENABLE, FALSE},
            {D3DRS_SEPARATEALPHABLENDENABLE, FALSE},
            {D3DRS_BLENDOP, D3DBLENDOP_ADD},
            {D3DRS_SRCBLEND, D3DBLEND_SRCALPHA},
            {D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA},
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
        device->SetVertexShader(nullptr);
    }

    // Draws `shader` over a rectangle in pixels, whose corners are `from` and `to` to the shader.
    void DrawQuad(IDirect3DDevice9* device, IDirect3DPixelShader9* shader, const float (&constant)[4],
                  const D3DVECTOR (&corners)[2], const D3DVECTOR (&inside)[2]) {
        struct {
            float x, y, z, rhw, u, v;
        } quad[4];
        for (int i = 0; i < 4; i++) {
            const int across = i & 1;
            const int down = i >> 1;
            quad[i] = {corners[across].x - 0.5f, corners[down].y - 0.5f, 0.0f, 1.0f, inside[across].x, inside[down].y};
        }
        device->SetPixelShader(shader);
        device->SetPixelShaderConstantF(0, constant, 1);
        device->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
        device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(quad[0]));
    }

    // Finds this frame's rings; false when there are none to draw.
    bool FindRings(const View& view) {
        const std::lock_guard lock(g_lock);
        g_rings.clear();
        for (const Wake& wake : g_wakes) {
            AddRings(wake, view.position, g_rings);
        }
        return !g_rings.empty();
    }

    // Each ring is a square turned halfway from facing along its round's path to facing the eye, so it reads
    // as a ring from the side too. All of them go in one draw.
    void DrawRipples(IDirect3DDevice9* device, const D3DSURFACE_DESC& desc, const View& view, float amount) {
        struct Vertex {
            float x, y, z, rhw;
            D3DCOLOR colour;
            float at[4];
            float axes[4];
        };
        static std::vector<Vertex> vertices;
        vertices.clear();
        const float width = static_cast<float>(desc.Width);
        const float height = static_cast<float>(desc.Height);
        for (const Ring& ring : g_rings) {
            float middle[2];
            float depth;
            // One at the eye would fill the screen, so it comes in over the first metre.
            if (!view.Project(ring.centre, middle, depth) || depth < 0.4f) {
                continue;
            }
            const float strength = ring.strength * amount * (std::min)((depth - 0.4f) / 1.0f, 1.0f);
            float axes[2][2] = {};
            bool inFront = true;
            for (int side = 0; side < 2; side++) {
                float rim[3];
                for (int i = 0; i < 3; i++) {
                    rim[i] = ring.centre[i] + ring.axes[side][i] * ring.radius;
                }
                float unread;
                inFront = inFront && view.Project(rim, axes[side], unread);
                axes[side][0] -= middle[0];
                axes[side][1] -= middle[1];
            }
            // Under two pixels there is nothing to see.
            const float reach = (std::max)(std::hypot(axes[0][0] * width, axes[0][1] * height),
                                           std::hypot(axes[1][0] * width, axes[1][1] * height));
            if (!inFront || reach < 2.0f) {
                continue;
            }
            const float z = view.SceneDepth(ring.centre);
            const D3DCOLOR colour = D3DCOLOR_ARGB(static_cast<int>(strength * 255.0f), 255, 255, 255);
            constexpr float kCorners[6][2] = {{-1, -1}, {1, -1}, {-1, 1}, {-1, 1}, {1, -1}, {1, 1}};
            for (const auto& [a, b] : kCorners) {
                const float u = middle[0] + a * axes[0][0] + b * axes[1][0];
                const float v = middle[1] + a * axes[0][1] + b * axes[1][1];
                // The picture is sampled at texel centres, half a pixel off the vertex.
                vertices.push_back({u * width - 0.5f, v * height - 0.5f, z, 1.0f, colour, {a, b, u, v},
                                    {axes[0][0], axes[0][1], axes[1][0], axes[1][1]}});
            }
        }
        if (vertices.empty()) {
            return;
        }
        device->SetPixelShader(g_ripple);
        device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX2 | D3DFVF_TEXCOORDSIZE4(0) |
                       D3DFVF_TEXCOORDSIZE4(1));
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(vertices.size() / 3), vertices.data(),
                                sizeof(Vertex));
    }

    void DrawSlow(IDirect3DDevice9* device, const D3DSURFACE_DESC& desc, float amount) {
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        DrawQuad(device, g_slow, {amount, g_pulse, 0.0f, 0.0f},
                 {{0.0f, 0.0f, 0.0f}, {static_cast<float>(desc.Width), static_cast<float>(desc.Height), 0.0f}},
                 {{0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 0.0f}});
    }

    // At the bottom middle, level with the game's ammo and health and to their scale: 720 to the height.
    void DrawGauge(IDirect3DDevice9* device, const D3DSURFACE_DESC& desc, float charge, float opacity) {
        // What the shader draws, about the bar's top left corner, and the bar's length.
        constexpr D3DVECTOR kInside[2] = {{-38.0f, -14.0f, 0.0f}, {254.0f, 23.0f, 0.0f}};
        constexpr float kLength = 241.0f;
        constexpr float kTop = 682.0f;
        const float unit = static_cast<float>(desc.Height) / 720.0f;
        const float left = static_cast<float>(desc.Width) * 0.5f - kLength * 0.5f * unit;
        const D3DVECTOR corners[2] = {{left + kInside[0].x * unit, (kTop + kInside[0].y) * unit, 0.0f},
                                      {left + kInside[1].x * unit, (kTop + kInside[1].y) * unit, 0.0f}};
        const float turn = charge * 2.0f * std::numbers::pi_v<float>;
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        for (IDirect3DPixelShader9* shader : {g_smear, g_gauge}) {
            DrawQuad(device, shader, {charge, opacity, std::sin(turn), -std::cos(turn)}, corners, kInside);
        }
    }

    void DrawAll(IDirect3DDevice9* device, IDirect3DSurface9* frame, float amount, float opacity) {
        D3DSURFACE_DESC desc = {};
        frame->GetDesc(&desc);
        if (!Make(device) || FAILED(g_state->Capture())) {
            return;
        }
        SetStates(device);
        if (amount > 0.0f && Copy(device, frame, desc, g_copy)) {
            DrawSlow(device, desc, amount);
        }
        if (opacity > 0.0f) {
            DrawGauge(device, desc, g_charge, opacity);
        }
        g_state->Apply();
    }

    // Into the world's own pass, once its depth is whole and before the gun's colour goes on top. The gun's
    // depth is in it already, nearer than anything.
    void DrawInWorld(IDirect3DDevice9* device, IDirect3DSurface9* world, const View& view, float amount) {
        if (!FindRings(view) || !Make(device) || FAILED(g_state->Capture())) {
            return;
        }
        D3DSURFACE_DESC desc = {};
        world->GetDesc(&desc);
        SetStates(device);
        if (Copy(device, world, desc, g_worldCopy)) {
            // The sky's own range is squeezed against the far plane.
            const D3DVIEWPORT9 whole = {0, 0, desc.Width, desc.Height, 0.0f, 1.0f};
            device->SetViewport(&whole);
            device->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
            device->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
            DrawRipples(device, desc, view, amount);
        }
        g_state->Apply();
    }

    // Reads the camera off the registers the sky's pass leaves bound. The largest such pass of a frame is the
    // screen's own, whatever size another plugin renders it at. False for any other pass.
    bool ReadView(IDirect3DDevice9* device, IDirect3DSurface9* target, IDirect3DSurface9* backBuffer, View& view) {
        constexpr float kSkyNearest = 0.9f;
        constexpr UINT kDepth = 6, kProjection = 8, kPosition = 45, kDirection = 46, kRight = 53, kUp = 54;
        D3DSURFACE_DESC pass = {}, screen = {};
        target->GetDesc(&pass);
        backBuffer->GetDesc(&screen);
        const float shape = static_cast<float>(pass.Width) * static_cast<float>(screen.Height) /
                            (static_cast<float>(pass.Height) * static_cast<float>(screen.Width));
        D3DVIEWPORT9 viewport = {};
        float registers[kUp + 1 - kProjection][4];
        if (pass.Width <= g_viewWidth || std::fabs(shape - 1.0f) > 0.01f || FAILED(device->GetViewport(&viewport)) ||
            viewport.MinZ < kSkyNearest ||
            FAILED(device->GetVertexShaderConstantF(kProjection, registers[0], kUp + 1 - kProjection)) ||
            FAILED(device->GetVertexShaderConstantF(kDepth, view.depth[0], 2))) {
            return false;
        }
        const struct {
            UINT from;
            float* to;
        } vectors[] = {{kDirection, view.direction}, {kRight, view.right}, {kUp, view.up}};
        for (const auto& [from, to] : vectors) {
            const float* v = registers[from - kProjection];
            if (std::fabs(std::hypot(v[0], v[1], v[2]) - 1.0f) > 0.01f) {
                return false;
            }
            std::copy_n(v, 3, to);
        }
        std::copy_n(registers[kPosition - kProjection], 3, view.position);
        view.scaleX = registers[0][0];
        view.scaleY = registers[1][1];
        if (view.scaleX <= 0.0f || view.scaleY <= 0.0f) {
            return false;
        }
        g_viewWidth = pass.Width;
        return true;
    }

    void Draw(IDirect3DDevice9* device) {
        const float amount = g_amount;
        const float opacity = g_opacity;
        if ((amount <= 0.0f && opacity <= 0.0f) || device->TestCooperativeLevel() != D3D_OK) {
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
        if (target != nullptr && backBuffer != nullptr) {
            if (target == backBuffer && depth == nullptr) {
                DrawAll(device, target, amount, opacity);
                g_viewWidth = 0;
            } else if (target != backBuffer && depth != nullptr && amount > 0.0f) {
                View view = {};
                if (ReadView(device, target, backBuffer, view)) {
                    DrawInWorld(device, target, view, amount);
                }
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

void BulletTime::Screen::Set(float amount, float pulse) {
    g_amount = amount;
    g_pulse = pulse;
}

void BulletTime::Screen::SetGauge(float charge, float opacity) {
    g_charge = charge;
    g_opacity = opacity;
}

void BulletTime::Screen::SetWakes(const std::vector<Wake>& wakes) {
    const std::lock_guard lock(g_lock);
    g_wakes = wakes;
}
