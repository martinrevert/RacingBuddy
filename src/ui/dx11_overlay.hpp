#pragma once

#include <windows.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_3.h>

#include <cstdint>

namespace rb::ui {

class Dx11Overlay {
public:
    Dx11Overlay() = default;
    ~Dx11Overlay();

    Dx11Overlay(const Dx11Overlay&) = delete;
    Dx11Overlay& operator=(const Dx11Overlay&) = delete;

    [[nodiscard]] bool Initialize(HINSTANCE hInstance, int width = 1600, int height = 960, bool startInOverlayHud = false);
    void Shutdown();

    [[nodiscard]] bool BeginFrame(bool transparentClear);
    void EndFrame(bool vsync = true);

    // Switches cleanly between two distinct Win32 HWNDs:
    // - desktopHwnd_: normal WS_OVERLAPPEDWINDOW with native titlebar, min/max/close, and Flip SwapChain
    // - overlayHwnd_: WS_POPUP with immutable WS_EX_NOREDIRECTIONBITMAP + DirectComposition transparent HUD
    void SetOverlayMode(bool enableOverlayHud);
    void SetOverlayInteractive(bool interactive);

    [[nodiscard]] bool IsOverlayMode() const noexcept { return overlayMode_; }
    [[nodiscard]] bool IsOverlayInteractive() const noexcept { return overlayInteractive_; }
    [[nodiscard]] bool IsClickThrough() const noexcept { return overlayMode_ && !overlayInteractive_; }
    [[nodiscard]] HWND Hwnd() const noexcept { return overlayMode_ ? overlayHwnd_ : desktopHwnd_; }
    [[nodiscard]] int Width() const noexcept { return overlayMode_ ? overlayWidth_ : desktopWidth_; }
    [[nodiscard]] int Height() const noexcept { return overlayMode_ ? overlayHeight_ : desktopHeight_; }
    [[nodiscard]] float DpiScale() const noexcept { return dpiScale_; }
    [[nodiscard]] bool ShouldClose() const noexcept { return shouldClose_; }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    bool CreateDevice();
    bool CreateDesktopSwapChain();
    bool CreateOverlaySwapChain();
    void ReleaseSwapChains();
    void ReleaseDeviceAndSwapChains();
    void HandleDesktopResize(int newWidth, int newHeight);
    void ApplyDpiFontAndStyle(float scale);

    HWND desktopHwnd_ = nullptr;
    HWND overlayHwnd_ = nullptr;
    HINSTANCE hInstance_ = nullptr;

    int desktopWidth_ = 1600;
    int desktopHeight_ = 960;
    int overlayWidth_ = 1920;
    int overlayHeight_ = 1080;
    float dpiScale_ = 1.0f;

    bool overlayMode_ = false;
    bool overlayInteractive_ = false;
    bool shouldClose_ = false;
    bool deviceLost_ = false;

    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* context_ = nullptr;
    ID3D11BlendState* premulBlend_ = nullptr;

    IDXGISwapChain1* desktopSwapChain_ = nullptr;
    ID3D11RenderTargetView* desktopRtv_ = nullptr;

    IDXGISwapChain1* overlaySwapChain_ = nullptr;
    ID3D11RenderTargetView* overlayRtv_ = nullptr;
    IDCompositionDevice* dcompDevice_ = nullptr;
    IDCompositionTarget* dcompTarget_ = nullptr;
    IDCompositionVisual* dcompVisual_ = nullptr;
};

} // namespace rb::ui
