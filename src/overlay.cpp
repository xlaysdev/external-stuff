#include "overlay.hpp"

#include <d3d11.h>
#include <dwmapi.h>
#include <wrl/client.h>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

using Microsoft::WRL::ComPtr;

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {
LRESULT CALLBACK OverlayProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(h, m, w, l)) return true;
    if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(h, m, w, l);
}

struct FindCtx { DWORD pid; HWND best; long area; };
BOOL CALLBACK EnumCb(HWND h, LPARAM lp) {
    auto* c = reinterpret_cast<FindCtx*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != c->pid || !IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    RECT r{};
    if (!GetClientRect(h, &r)) return TRUE;
    long a = (r.right - r.left) * (r.bottom - r.top);
    if (a > c->area) { c->area = a; c->best = h; }
    return TRUE;
}
HWND FindTarget(DWORD pid) {
    FindCtx c{pid, nullptr, 0};
    EnumWindows(EnumCb, reinterpret_cast<LPARAM>(&c));
    return c.best;
}
}  // namespace

struct Overlay::Impl {
    DWORD pid{};
    HWND target{}, hwnd{};
    HINSTANCE inst{};
    ATOM cls{};
    int w = 0, h = 0;
    bool imguiWin = false, imguiDx = false;
    bool interactive = false;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain> sc;
    ComPtr<ID3D11RenderTargetView> rtv;

    bool MakeRtv() {
        ComPtr<ID3D11Texture2D> bb;
        if (FAILED(sc->GetBuffer(0, IID_PPV_ARGS(&bb)))) return false;
        return SUCCEEDED(dev->CreateRenderTargetView(bb.Get(), nullptr, &rtv));
    }
    bool MakeDevice() {
        DXGI_SWAP_CHAIN_DESC sd{};
        sd.BufferCount = 2;
        sd.BufferDesc.Width = static_cast<UINT>(w);
        sd.BufferDesc.Height = static_cast<UINT>(h);
        sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.OutputWindow = hwnd;
        sd.SampleDesc.Count = 1;
        sd.Windowed = TRUE;
        sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        D3D_FEATURE_LEVEL lv{};
        const D3D_FEATURE_LEVEL want[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
        if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, want, 2,
                                                 D3D11_SDK_VERSION, &sd, &sc, &dev, &lv, &ctx)))
            return false;
        return MakeRtv();
    }
    bool Resize(int nw, int nh) {
        rtv.Reset();
        if (FAILED(sc->ResizeBuffers(0, static_cast<UINT>(nw), static_cast<UINT>(nh), DXGI_FORMAT_UNKNOWN, 0)))
            return false;
        w = nw;
        h = nh;
        return MakeRtv();
    }
};

bool Overlay::Init(DWORD targetPid) {
    p_ = new Impl;
    p_->pid = targetPid;
    p_->target = FindTarget(targetPid);
    if (!p_->target) return false;
    RECT cr{};
    GetClientRect(p_->target, &cr);
    p_->w = cr.right - cr.left;
    p_->h = cr.bottom - cr.top;
    if (p_->w < 16 || p_->h < 16) return false;

    p_->inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = OverlayProc;
    wc.hInstance = p_->inst;
    wc.lpszClassName = L"RbxEspOverlay";
    p_->cls = RegisterClassExW(&wc);
    if (!p_->cls) return false;

    POINT o{0, 0};
    ClientToScreen(p_->target, &o);
    p_->hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                               wc.lpszClassName, L"", WS_POPUP, o.x, o.y, p_->w, p_->h, nullptr, nullptr, p_->inst,
                               nullptr);
    if (!p_->hwnd) return false;
    SetLayeredWindowAttributes(p_->hwnd, 0, 255, LWA_ALPHA);
    MARGINS mg{-1, -1, -1, -1};
    DwmExtendFrameIntoClientArea(p_->hwnd, &mg);
    ShowWindow(p_->hwnd, SW_SHOWNOACTIVATE);

    if (!p_->MakeDevice()) return false;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    p_->imguiWin = ImGui_ImplWin32_Init(p_->hwnd);
    p_->imguiDx = ImGui_ImplDX11_Init(p_->dev.Get(), p_->ctx.Get());
    return p_->imguiWin && p_->imguiDx;
}

bool Overlay::Frame(const DrawFn& draw) {
    if (!p_) return false;
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) return false;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (GetAsyncKeyState(VK_END) & 1) return false;

    if (!IsWindow(p_->target)) {  // target window was recreated or closed
        p_->target = FindTarget(p_->pid);
        if (!p_->target) { Sleep(200); return true; }
    }
    RECT cr{};
    POINT o{0, 0};
    if (!GetClientRect(p_->target, &cr) || !ClientToScreen(p_->target, &o)) return true;
    int nw = cr.right - cr.left, nh = cr.bottom - cr.top;
    if (nw < 16 || nh < 16 || IsIconic(p_->target)) {  // minimized: hide
        ShowWindow(p_->hwnd, SW_HIDE);
        Sleep(100);
        return true;
    }
    ShowWindow(p_->hwnd, SW_SHOWNOACTIVATE);
    SetWindowPos(p_->hwnd, HWND_TOPMOST, o.x, o.y, nw, nh, SWP_NOACTIVATE);
    if ((nw != p_->w || nh != p_->h) && !p_->Resize(nw, nh)) return false;

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    draw(ImGui::GetBackgroundDrawList(), static_cast<float>(p_->w), static_cast<float>(p_->h));
    ImGui::Render();

    const float clear[4] = {0, 0, 0, 0};
    ID3D11RenderTargetView* rtv = p_->rtv.Get();
    p_->ctx->OMSetRenderTargets(1, &rtv, nullptr);
    p_->ctx->ClearRenderTargetView(rtv, clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    HRESULT hr = p_->sc->Present(1, 0);
    return SUCCEEDED(hr);
}

void Overlay::SetInteractive(bool interactive) {
    if (!p_ || !p_->hwnd || p_->interactive == interactive) return;
    LONG_PTR ex = GetWindowLongPtrW(p_->hwnd, GWL_EXSTYLE);
    ex = interactive ? (ex & ~WS_EX_TRANSPARENT) : (ex | WS_EX_TRANSPARENT);
    SetWindowLongPtrW(p_->hwnd, GWL_EXSTYLE, ex);
    SetWindowPos(p_->hwnd, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    p_->interactive = interactive;
}

Overlay::~Overlay() {
    if (!p_) return;
    if (p_->imguiDx) ImGui_ImplDX11_Shutdown();
    if (p_->imguiWin) ImGui_ImplWin32_Shutdown();
    if (ImGui::GetCurrentContext()) ImGui::DestroyContext();
    p_->rtv.Reset();
    p_->sc.Reset();
    p_->ctx.Reset();
    p_->dev.Reset();
    if (p_->hwnd) DestroyWindow(p_->hwnd);
    if (p_->cls) UnregisterClassW(L"RbxEspOverlay", p_->inst);
    delete p_;
}
