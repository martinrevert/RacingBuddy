# SKILL: DirectX 11 Transparent Borderless Overlay y Renderizado de Baja Latencia

## 1. Visión General Técnica
El subsistema de presentación gráfica debe renderizar información sobre la pantalla de iRacing (en modo pantalla completa sin bordes o ventana) con una penalización de FPS menor al 0.5% y latencia de presentación inferior a 1 ms. Se utiliza **DirectX 11** combinado con la API de composición del **Desktop Window Manager (DWM)** de Windows.

---

## 2. Creación de la Ventana Win32 Transparente y Click-Through

La ventana debe cubrir la totalidad de la pantalla del simulador y permitir que los eventos de teclado y mouse atraviesen libremente (*click-through*) mientras el vehículo esté en movimiento:

```cpp
#include <windows.h>
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")

HWND CreateTransparentOverlayWindow(HINSTANCE hInstance, int width, int height) {
    WNDCLASSEXW wc = { sizeof(WNDCLASSEXW), CS_CLASSDC, DefWindowProcW, 0L, 0L, hInstance,
                       nullptr, nullptr, nullptr, nullptr, L"iRacingCompanionOverlay", nullptr };
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED,
        wc.lpszClassName, L"iRacing Companion Overlay",
        WS_POPUP, 0, 0, width, height,
        nullptr, nullptr, wc.hInstance, nullptr
    );

    // Habilitar composición Alpha a través de DWM
    MARGINS margins = { -1, -1, -1, -1 };
    DwmExtendFrameIntoClientArea(hwnd, &margins);

    // Configurar atributo Layered para aceptar canal Alpha DirectX
    SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);

    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);
    return hwnd;
}
```

### Alternancia Dinámica de Interactividad (Click-Through Toggle):
Cuando el auto se detiene en pits y el usuario necesita interactuar con la GUI:
```cpp
void SetClickThrough(HWND hwnd, bool enableClickThrough) {
    LONG_PTR exStyle = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
    if (enableClickThrough) {
        SetWindowLongPtr(hwnd, GWL_EXSTYLE, exStyle | WS_EX_TRANSPARENT);
    } else {
        SetWindowLongPtr(hwnd, GWL_EXSTYLE, exStyle & ~WS_EX_TRANSPARENT);
    }
}
```

---

## 3. Configuración del SwapChain DXGI Moderno (Flip Model)

Para evitar copias intermedias lentas (*BitBlt*) y aprovechar latencia reducida con soporte para monitores de alto refresco (G-Sync/FreeSync), se debe utilizar el modelo `DXGI_SWAP_EFFECT_FLIP_DISCARD`:

```cpp
#include <d3d11.h>
#include <dxgi1_3.h>

bool InitD3D11(HWND hwnd, int width, int height, 
               ID3D11Device** outDevice, 
               ID3D11DeviceContext** outContext, 
               IDXGISwapChain1** outSwapChain) {
    DXGI_SWAP_CHAIN_DESC1 sd = {};
    sd.Width = width;
    sd.Height = height;
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.Stereo = FALSE;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2; // Double buffering en Flip Model
    sd.Scaling = DXGI_SCALING_NONE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED; // Esencial para transparencia DWM
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;

    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL featureLevels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };

    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;

    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        0, featureLevels, 2, D3D11_SDK_VERSION,
        &dev, &featureLevel, &ctx
    );
    if (FAILED(hr)) return false;

    // Obtener Factory2 para crear SwapChainForHwnd
    IDXGIDevice* dxgiDev = nullptr;
    dev->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgiDev);
    IDXGIAdapter* dxgiAdapter = nullptr;
    dxgiDev->GetAdapter(&dxgiAdapter);
    IDXGIFactory2* dxgiFactory = nullptr;
    dxgiAdapter->GetParent(__uuidof(IDXGIFactory2), (void**)&dxgiFactory);

    hr = dxgiFactory->CreateSwapChainForHwnd(dev, hwnd, &sd, nullptr, nullptr, outSwapChain);

    dxgiFactory->Release();
    dxgiAdapter->Release();
    dxgiDev->Release();

    *outDevice = dev;
    *outContext = ctx;
    return SUCCEEDED(hr);
}
```

---

## 4. Estado de Mezcla Alpha (Alpha Blending) y ClearColor Transparente

Para que el contenido de ImGui se dibuje correctamente y el fondo permanezca completamente transparente:

```cpp
ID3D11BlendState* CreatePremultipliedAlphaBlendState(ID3D11Device* device) {
    D3D11_BLEND_DESC desc = {};
    desc.RenderTarget[0].BlendEnable = TRUE;
    desc.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    desc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    desc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    desc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    desc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    desc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    desc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

    ID3D11BlendState* blendState = nullptr;
    device->CreateBlendState(&desc, &blendState);
    return blendState;
}

void BeginFrame(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, ID3D11BlendState* blend) {
    // Fondo completamente transparente (alpha = 0)
    const float clearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    ctx->OMSetRenderTargets(1, &rtv, nullptr);
    ctx->ClearRenderTargetView(rtv, clearColor);
    ctx->OMSetBlendState(blend, nullptr, 0xffffffff);
}
```

---

## 5. Guardrails Técnicos No Negociables
1. **Nunca Utilizar `DXGI_SWAP_EFFECT_DISCARD` Antiguo:** Provoca parpadeos en composición y no soporta tearing limpio ni alpha premultiplicado nativo.
2. **Proteger Manejo de Dispositivo Perdido (`DXGI_ERROR_DEVICE_REMOVED`):** Si iRacing cambia de resolución o reinicia el driver de video, recrear los buffers de SwapChain con `ResizeBuffers` o reinicializar D3D11 sin bloquear la app.
3. **Cero Espera Activa en el Bucle de Render:** Controlar el framerate mediante `Present(1, 0)` o `Present(0, DXGI_PRESENT_ALLOW_TEARING)` sincronizado con un temporizador multimedia de Windows para no saturar la GPU.
