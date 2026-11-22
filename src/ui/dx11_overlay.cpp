#include "ui/dx11_overlay.hpp"
#include "core/logger.hpp"

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>
#include <implot.h>

#include <dwmapi.h>

#include <algorithm>
#include <filesystem>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace rb::ui {
namespace {

template <typename T>
void SafeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

void EnableDpiAwareness() noexcept {
    using SetDpiCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        auto fn = reinterpret_cast<SetDpiCtxFn>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (fn) {
            fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        }
    }
}

float QueryWindowDpiScale(HWND hwnd) noexcept {
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 && hwnd) {
        auto fn = reinterpret_cast<GetDpiForWindowFn>(GetProcAddress(user32, "GetDpiForWindow"));
        if (fn) {
            const UINT dpi = fn(hwnd);
            if (dpi > 0) return static_cast<float>(dpi) / 96.0f;
        }
    }
    return 1.0f;
}

} // namespace

Dx11Overlay::~Dx11Overlay() {
    Shutdown();
}

bool Dx11Overlay::Initialize(HINSTANCE hInstance, int width, int height, bool startInOverlayHud) {
    EnableDpiAwareness();

    hInstance_ = hInstance;
    overlayMode_ = startInOverlayHud;
    shouldClose_ = false;

    RECT workArea{0, 0, width, height};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const int workW = workArea.right - workArea.left;
    const int workH = workArea.bottom - workArea.top;
    desktopWidth_ = std::max(1024, static_cast<int>(workW * 0.92f));
    desktopHeight_ = std::max(640, static_cast<int>(workH * 0.90f));
    const int posX = workArea.left + (workW - desktopWidth_) / 2;
    const int posY = workArea.top + (workH - desktopHeight_) / 2;

    overlayWidth_ = std::max(1, GetSystemMetrics(SM_CXSCREEN));
    overlayHeight_ = std::max(1, GetSystemMetrics(SM_CYSCREEN));

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = Dx11Overlay::WndProc;
    wc.hInstance = hInstance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"RacingBuddyWindowClass";
    RegisterClassExW(&wc);

    // 1. Desktop window (native Windows titlebar, min/max/close, Snap Layouts)
    desktopHwnd_ = CreateWindowExW(
        WS_EX_APPWINDOW,
        wc.lpszClassName,
        L"RacingBuddy - Toyota GR86 Telemetry & Setup Workbench",
        WS_OVERLAPPEDWINDOW,
        posX,
        posY,
        desktopWidth_,
        desktopHeight_,
        nullptr,
        nullptr,
        hInstance_,
        this
    );

    // 2. Dedicated transparent HUD overlay window (WS_EX_NOREDIRECTIONBITMAP MUST be set at creation time)
    overlayHwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW,
        wc.lpszClassName,
        L"RacingBuddy In-Car HUD",
        WS_POPUP,
        0,
        0,
        overlayWidth_,
        overlayHeight_,
        nullptr,
        nullptr,
        hInstance_,
        this
    );

    if (!desktopHwnd_ || !overlayHwnd_) {
        RB_LOG_CRITICAL("Failed to create Win32 HWNDs (desktop={}, overlay={})",
                        static_cast<const void*>(desktopHwnd_), static_cast<const void*>(overlayHwnd_));
        Shutdown();
        return false;
    }

    const MARGINS margins{-1, -1, -1, -1};
    DwmExtendFrameIntoClientArea(overlayHwnd_, &margins);

    if (!CreateDevice() || !CreateDesktopSwapChain() || !CreateOverlaySwapChain()) {
        RB_LOG_ERROR("Failed to initialize DirectX 11 device or swapchains");
        Shutdown();
        return false;
    }

    dpiScale_ = QueryWindowDpiScale(desktopHwnd_);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    if (startInOverlayHud) {
        io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
    }

    ApplyDpiFontAndStyle(dpiScale_);

    if (!ImGui_ImplWin32_Init(Hwnd())) {
        Shutdown();
        return false;
    }
    if (!ImGui_ImplDX11_Init(device_, context_)) {
        Shutdown();
        return false;
    }

    if (startInOverlayHud) {
        ShowWindow(desktopHwnd_, SW_HIDE);
        ShowWindow(overlayHwnd_, SW_SHOWNOACTIVATE);
    } else {
        ShowWindow(overlayHwnd_, SW_HIDE);
        ShowWindow(desktopHwnd_, SW_SHOWMAXIMIZED);
        UpdateWindow(desktopHwnd_);
    }

    RECT clientRect{};
    if (GetClientRect(desktopHwnd_, &clientRect)) {
        const int cw = clientRect.right - clientRect.left;
        const int ch = clientRect.bottom - clientRect.top;
        if (cw > 0 && ch > 0 && (cw != desktopWidth_ || ch != desktopHeight_)) {
            HandleDesktopResize(cw, ch);
        }
    }

    return true;
}

void Dx11Overlay::ApplyDpiFontAndStyle(float scale) {
    ImGuiIO& io = ImGui::GetIO();
    const float fontSize = std::clamp(16.0f * scale, 15.0f, 24.0f);

    const std::filesystem::path segoePath("C:\\Windows\\Fonts\\segoeui.ttf");
    if (std::filesystem::exists(segoePath)) {
        io.Fonts->AddFontFromFileTTF(segoePath.string().c_str(), fontSize);
    } else {
        ImFontConfig cfg{};
        cfg.SizePixels = fontSize;
        io.Fonts->AddFontDefault(&cfg);
    }

    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 4.0f;
    style.FrameRounding = 3.0f;
    style.ChildRounding = 4.0f;
    style.TabRounding = 3.0f;
    style.ScrollbarRounding = 4.0f;
    style.WindowPadding = ImVec2(8.0f, 8.0f);
    style.FramePadding = ImVec2(6.0f, 4.0f);
    style.ItemSpacing = ImVec2(8.0f, 5.0f);
    style.Colors[ImGuiCol_WindowBg] = ImVec4(0.08f, 0.09f, 0.12f, 0.96f);
    style.Colors[ImGuiCol_DockingEmptyBg] = ImVec4(0.05f, 0.06f, 0.08f, 1.00f);
    style.Colors[ImGuiCol_Tab] = ImVec4(0.14f, 0.17f, 0.22f, 1.00f);
    style.Colors[ImGuiCol_TabSelected] = ImVec4(0.20f, 0.36f, 0.56f, 1.00f);
    style.Colors[ImGuiCol_Header] = ImVec4(0.18f, 0.30f, 0.45f, 0.85f);
    style.Colors[ImGuiCol_TitleBgActive] = ImVec4(0.12f, 0.20f, 0.31f, 1.00f);
}

void Dx11Overlay::Shutdown() {
    if (ImGui::GetCurrentContext() != nullptr) {
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImPlot::DestroyContext();
        ImGui::DestroyContext();
    }

    ReleaseDeviceAndSwapChains();

    if (overlayHwnd_) {
        DestroyWindow(overlayHwnd_);
        overlayHwnd_ = nullptr;
    }
    if (desktopHwnd_) {
        DestroyWindow(desktopHwnd_);
        desktopHwnd_ = nullptr;
    }
    if (hInstance_) {
        UnregisterClassW(L"RacingBuddyWindowClass", hInstance_);
    }
}

bool Dx11Overlay::CreateDevice() {
    const D3D_FEATURE_LEVEL featureLevels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0
    };
    D3D_FEATURE_LEVEL obtainedLevel{};

    UINT deviceFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#ifdef _DEBUG
    deviceFlags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        deviceFlags, featureLevels, 2, D3D11_SDK_VERSION,
        &device_, &obtainedLevel, &context_);

    if (FAILED(hr)) {
        RB_LOG_WARN("Hardware D3D11 device creation failed (0x{:08X}); falling back to WARP software adapter",
                    static_cast<unsigned int>(hr));
        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, featureLevels, 2, D3D11_SDK_VERSION,
            &device_, &obtainedLevel, &context_);
    }
    if (FAILED(hr) || !device_ || !context_) {
        RB_LOG_CRITICAL("D3D11CreateDevice failed cleanly for both hardware and WARP (0x{:08X})",
                        static_cast<unsigned int>(hr));
        return false;
    }
    RB_LOG_DEBUG("D3D11 device initialized (feature_level=0x{:X}, dpi_scale={:.2f})",
                 static_cast<unsigned int>(obtainedLevel), dpiScale_);

    D3D11_BLEND_DESC blendDesc{};
    blendDesc.RenderTarget[0].BlendEnable = TRUE;
    blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

    if (FAILED(device_->CreateBlendState(&blendDesc, &premulBlend_))) {
        return false;
    }

    deviceLost_ = false;
    return true;
}

bool Dx11Overlay::CreateDesktopSwapChain() {
    if (!device_ || !desktopHwnd_) return false;

    IDXGIDevice* dxgiDevice = nullptr;
    if (FAILED(device_->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgiDevice)))) return false;

    IDXGIAdapter* dxgiAdapter = nullptr;
    if (FAILED(dxgiDevice->GetAdapter(&dxgiAdapter))) {
        SafeRelease(dxgiDevice);
        return false;
    }

    IDXGIFactory2* dxgiFactory = nullptr;
    const HRESULT fhr = dxgiAdapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&dxgiFactory));
    SafeRelease(dxgiAdapter);
    SafeRelease(dxgiDevice);
    if (FAILED(fhr) || !dxgiFactory) return false;

    RECT rc{};
    GetClientRect(desktopHwnd_, &rc);
    desktopWidth_ = std::max<int>(1, rc.right - rc.left);
    desktopHeight_ = std::max<int>(1, rc.bottom - rc.top);

    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = static_cast<UINT>(desktopWidth_);
    sd.Height = static_cast<UINT>(desktopHeight_);
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.Stereo = FALSE;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.Scaling = DXGI_SCALING_NONE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;

    const HRESULT hr = dxgiFactory->CreateSwapChainForHwnd(device_, desktopHwnd_, &sd, nullptr, nullptr, &desktopSwapChain_);
    SafeRelease(dxgiFactory);
    if (FAILED(hr) || !desktopSwapChain_) return false;

    ID3D11Texture2D* backBuffer = nullptr;
    if (FAILED(desktopSwapChain_->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuffer))) || !backBuffer) {
        return false;
    }
    const HRESULT rtvHr = device_->CreateRenderTargetView(backBuffer, nullptr, &desktopRtv_);
    backBuffer->Release();
    return SUCCEEDED(rtvHr);
}

bool Dx11Overlay::CreateOverlaySwapChain() {
    if (!device_ || !overlayHwnd_) return false;

    IDXGIDevice* dxgiDevice = nullptr;
    if (FAILED(device_->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgiDevice)))) return false;

    IDXGIAdapter* dxgiAdapter = nullptr;
    if (FAILED(dxgiDevice->GetAdapter(&dxgiAdapter))) {
        SafeRelease(dxgiDevice);
        return false;
    }

    IDXGIFactory2* dxgiFactory = nullptr;
    const HRESULT fhr = dxgiAdapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&dxgiFactory));
    SafeRelease(dxgiAdapter);
    if (FAILED(fhr) || !dxgiFactory) {
        SafeRelease(dxgiDevice);
        return false;
    }

    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = static_cast<UINT>(std::max(1, overlayWidth_));
    sd.Height = static_cast<UINT>(std::max(1, overlayHeight_));
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.Stereo = FALSE;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.Scaling = DXGI_SCALING_STRETCH;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;

    HRESULT hr = dxgiFactory->CreateSwapChainForComposition(dxgiDevice, &sd, nullptr, &overlaySwapChain_);
    SafeRelease(dxgiFactory);
    if (FAILED(hr) || !overlaySwapChain_) {
        SafeRelease(dxgiDevice);
        return false;
    }

    hr = DCompositionCreateDevice(dxgiDevice, __uuidof(IDCompositionDevice), reinterpret_cast<void**>(&dcompDevice_));
    SafeRelease(dxgiDevice);
    if (FAILED(hr)) return false;

    if (FAILED(dcompDevice_->CreateTargetForHwnd(overlayHwnd_, TRUE, &dcompTarget_))) return false;
    if (FAILED(dcompDevice_->CreateVisual(&dcompVisual_))) return false;
    if (FAILED(dcompVisual_->SetContent(overlaySwapChain_))) return false;
    if (FAILED(dcompTarget_->SetRoot(dcompVisual_))) return false;
    if (FAILED(dcompDevice_->Commit())) return false;

    ID3D11Texture2D* backBuffer = nullptr;
    if (FAILED(overlaySwapChain_->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuffer))) || !backBuffer) {
        return false;
    }
    const HRESULT rtvHr = device_->CreateRenderTargetView(backBuffer, nullptr, &overlayRtv_);
    backBuffer->Release();
    return SUCCEEDED(rtvHr);
}

void Dx11Overlay::ReleaseSwapChains() {
    SafeRelease(desktopRtv_);
    SafeRelease(desktopSwapChain_);
    SafeRelease(overlayRtv_);
    SafeRelease(dcompVisual_);
    SafeRelease(dcompTarget_);
    SafeRelease(dcompDevice_);
    SafeRelease(overlaySwapChain_);
}

void Dx11Overlay::ReleaseDeviceAndSwapChains() {
    ReleaseSwapChains();
    SafeRelease(premulBlend_);
    SafeRelease(context_);
    SafeRelease(device_);
}

void Dx11Overlay::HandleDesktopResize(int newWidth, int newHeight) {
    if (newWidth <= 0 || newHeight <= 0) return;
    desktopWidth_ = newWidth;
    desktopHeight_ = newHeight;
    if (!desktopSwapChain_) return;

    SafeRelease(desktopRtv_);
    const HRESULT hr = desktopSwapChain_->ResizeBuffers(0, static_cast<UINT>(desktopWidth_), static_cast<UINT>(desktopHeight_),
                                                        DXGI_FORMAT_UNKNOWN, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        deviceLost_ = true;
        return;
    }

    ID3D11Texture2D* backBuffer = nullptr;
    if (SUCCEEDED(desktopSwapChain_->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuffer))) && backBuffer) {
        device_->CreateRenderTargetView(backBuffer, nullptr, &desktopRtv_);
        backBuffer->Release();
    }
}

void Dx11Overlay::SetOverlayMode(bool enableOverlayHud) {
    if (overlayMode_ == enableOverlayHud) return;
    overlayMode_ = enableOverlayHud;
    if (!enableOverlayHud) {
        overlayInteractive_ = false;
    }

    if (enableOverlayHud) {
        // Align overlay window to the monitor that currently hosts the desktop window
        HMONITOR mon = MonitorFromWindow(desktopHwnd_, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{sizeof(mi)};
        if (GetMonitorInfoW(mon, &mi)) {
            const int monW = std::max<int>(1, mi.rcMonitor.right - mi.rcMonitor.left);
            const int monH = std::max<int>(1, mi.rcMonitor.bottom - mi.rcMonitor.top);
            if (monW != overlayWidth_ || monH != overlayHeight_) {
                overlayWidth_ = monW;
                overlayHeight_ = monH;
                if (overlaySwapChain_) {
                    SafeRelease(overlayRtv_);
                    overlaySwapChain_->ResizeBuffers(0, static_cast<UINT>(overlayWidth_), static_cast<UINT>(overlayHeight_),
                                                     DXGI_FORMAT_UNKNOWN, 0);
                    ID3D11Texture2D* backBuffer = nullptr;
                    if (SUCCEEDED(overlaySwapChain_->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuffer))) && backBuffer) {
                        device_->CreateRenderTargetView(backBuffer, nullptr, &overlayRtv_);
                        backBuffer->Release();
                    }
                }
            }
            SetWindowPos(overlayHwnd_, HWND_TOPMOST, mi.rcMonitor.left, mi.rcMonitor.top, monW, monH,
                         SWP_NOACTIVATE);
        }

        ShowWindow(desktopHwnd_, SW_HIDE);
        ShowWindow(overlayHwnd_, overlayInteractive_ ? SW_SHOW : SW_SHOWNOACTIVATE);
    } else {
        ShowWindow(overlayHwnd_, SW_HIDE);
        ShowWindow(desktopHwnd_, SW_SHOW);
        SetForegroundWindow(desktopHwnd_);
    }

    if (ImGui::GetCurrentContext() != nullptr) {
        ImGui_ImplWin32_Shutdown();
        ImGui_ImplWin32_Init(Hwnd());
        ImGuiIO& io = ImGui::GetIO();
        if (enableOverlayHud && !overlayInteractive_) {
            io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
        } else {
            io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
        }
    }
}

void Dx11Overlay::SetOverlayInteractive(bool interactive) {
    if (overlayInteractive_ == interactive) return;
    overlayInteractive_ = interactive;

    if (overlayHwnd_) {
        LONG_PTR exStyle = GetWindowLongPtrW(overlayHwnd_, GWL_EXSTYLE);
        if (interactive) {
            exStyle &= ~WS_EX_TRANSPARENT;
        } else {
            exStyle |= WS_EX_TRANSPARENT;
        }
        SetWindowLongPtrW(overlayHwnd_, GWL_EXSTYLE, exStyle);
        SetWindowPos(overlayHwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | (interactive ? 0 : SWP_NOACTIVATE) | SWP_FRAMECHANGED);
        if (interactive && overlayMode_) {
            SetForegroundWindow(overlayHwnd_);
        }
    }

    if (ImGui::GetCurrentContext() != nullptr && overlayMode_) {
        ImGuiIO& io = ImGui::GetIO();
        if (interactive) {
            io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
        } else {
            io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
        }
    }
}

bool Dx11Overlay::BeginFrame(bool transparentClear) {
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
        if (msg.message == WM_QUIT) {
            shouldClose_ = true;
        }
    }
    if (shouldClose_) return false;

    if (deviceLost_) {
        ReleaseDeviceAndSwapChains();
        if (!CreateDevice() || !CreateDesktopSwapChain() || !CreateOverlaySwapChain()) {
            return false;
        }
    }

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    ID3D11RenderTargetView* targetRtv = overlayMode_ ? overlayRtv_ : desktopRtv_;
    const float bg[4] = {
        transparentClear ? 0.0f : 0.05f,
        transparentClear ? 0.0f : 0.06f,
        transparentClear ? 0.0f : 0.08f,
        transparentClear ? 0.0f : 1.00f
    };

    context_->OMSetRenderTargets(1, &targetRtv, nullptr);
    context_->ClearRenderTargetView(targetRtv, bg);
    context_->OMSetBlendState(transparentClear ? premulBlend_ : nullptr, nullptr, 0xFFFFFFFFu);

    return true;
}

void Dx11Overlay::EndFrame(bool vsync) {
    ImGui::Render();
    ID3D11RenderTargetView* targetRtv = overlayMode_ ? overlayRtv_ : desktopRtv_;
    IDXGISwapChain1* targetChain = overlayMode_ ? overlaySwapChain_ : desktopSwapChain_;

    context_->OMSetRenderTargets(1, &targetRtv, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

    const HRESULT hr = targetChain->Present(vsync ? 1u : 0u, 0u);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        deviceLost_ = true;
    }
}

LRESULT CALLBACK Dx11Overlay::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    auto* self = reinterpret_cast<Dx11Overlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    if (self && hwnd == self->overlayHwnd_ && msg == WM_NCHITTEST && !self->overlayInteractive_) {
        return HTTRANSPARENT;
    }

    if (self && ((hwnd == self->desktopHwnd_ && !self->overlayMode_) ||
                 (hwnd == self->overlayHwnd_ && self->overlayMode_ && self->overlayInteractive_))) {
        if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) {
            return 1;
        }
    }

    switch (msg) {
        case WM_SIZE:
            if (self && hwnd == self->desktopHwnd_ && wParam != SIZE_MINIMIZED) {
                self->HandleDesktopResize(static_cast<int>(LOWORD(lParam)), static_cast<int>(HIWORD(lParam)));
            }
            return 0;
        case WM_GETMINMAXINFO:
            if (self && hwnd == self->desktopHwnd_) {
                auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
                mmi->ptMinTrackSize.x = 960;
                mmi->ptMinTrackSize.y = 580;
                return 0;
            }
            break;
        case WM_CLOSE:
            if (self && hwnd == self->desktopHwnd_) {
                self->shouldClose_ = true;
                PostQuitMessage(0);
                return 0;
            }
            break;
        case WM_DESTROY:
            if (self && hwnd == self->desktopHwnd_) {
                self->shouldClose_ = true;
                PostQuitMessage(0);
                return 0;
            }
            break;
        default:
            break;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace rb::ui
