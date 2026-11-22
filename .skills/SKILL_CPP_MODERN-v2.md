# SKILL: Modern C++ (C++20/23), Concurrencia Lock-Free y Arquitectura de Sistemas de Alto Rendimiento (v2.0)

## 1. Visión General Técnica
El núcleo de la companion app debe implementarse en **C++20** (con compatibilidad C++23) bajo estándares modernos de sistemas en tiempo real (*low-latency systems*). El procesamiento de telemetría a 60 Hz y la sincronización con el renderizado a 144 Hz+ exigen determinismo temporal estricto, ausencia de recolección de basura y erradicación de pausas inducidas por bloqueos de kernel.

---

## 2. Pautas Arquitectónicas y Patrones Modernos

### A. Comunicación Lock-Free SPSC (Single Producer Single Consumer)
El intercambio de telemetría entre el hilo de captura iRSDK y el motor de coaching se realiza mediante un búfer circular lock-free sin contención de bus:

```cpp
#pragma once
#include <atomic>
#include <cstddef>
#include <new>
#include <span>

#if defined(__cpp_lib_hardware_interference_size)
    using std::hardware_destructive_interference_size;
#else
    constexpr size_t hardware_destructive_interference_size = 64;
#endif

template<typename T, size_t Capacity>
class SPSCQueue {
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two.");
public:
    SPSCQueue() : head_(0), tail_(0) {}
    ~SPSCQueue() = default;

    SPSCQueue(const SPSCQueue&) = delete;
    SPSCQueue& operator=(const SPSCQueue&) = delete;

    template<typename... Args>
    bool emplace(Args&&... args) {
        const size_t current_tail = tail_.load(std::memory_order_relaxed);
        if ((current_tail - head_.load(std::memory_order_acquire)) >= Capacity) {
            return false; // Queue llena (backpressure/drop)
        }
        new (&buffer_[current_tail & (Capacity - 1)]) T(std::forward<Args>(args)...);
        tail_.store(current_tail + 1, std::memory_order_release);
        return true;
    }

    bool pop(T& value) {
        const size_t current_head = head_.load(std::memory_order_relaxed);
        if (current_head == tail_.load(std::memory_order_acquire)) {
            return false; // Queue vacía
        }
        value = std::move(buffer_[current_head & (Capacity - 1)]);
        head_.store(current_head + 1, std::memory_order_release);
        return true;
    }

private:
    alignas(hardware_destructive_interference_size) T buffer_[Capacity];
    alignas(hardware_destructive_interference_size) std::atomic<size_t> head_;
    alignas(hardware_destructive_interference_size) std::atomic<size_t> tail_;
};
```

### B. Gestión de Memoria en el Hot Path: Zero-Allocation
* **Principio:** Se prohíbe cualquier invocación a `operator new`, `malloc`, `std::vector::reserve` dinámico o instanciación de `std::string` en los bucles de telemetría a 60 Hz.
* **Técnicas de Almacenamiento:**
  * Emplear `std::span<T>` para vistas no propietarias sobre búferes pre-reservados.
  * Usar `std::array<T, N>` o asignadores de búfer estático monotónico (`std::pmr::monotonic_buffer_resource`) para datos de tanda.
  * Utilizar `std::string_view` en lugar de `std::string` para procesar nombres de canales o parámetros de telemetría.

### C. Patrón Snapshot Atómico de Doble Búfer (UI State Publisher)
Para que el hilo de DirectX 11 / ImGui consulte el estado de telemetría sin bloquear el hilo de coaching:
```cpp
struct TelemetrySnapshot {
    uint64_t tickNumber;
    float speedMs;
    float throttle;
    float brake;
    float steerAngle;
    float deltaToGhost;
    int currentEventCode;
    bool absIntervening;
};

class TelemetryStatePublisher {
public:
    void Publish(const TelemetrySnapshot& state) {
        int nextWrite = 1 - readIndex_.load(std::memory_order_relaxed);
        buffers_[nextWrite] = state;
        readIndex_.store(nextWrite, std::memory_order_release);
    }

    TelemetrySnapshot Read() const {
        int currentRead = readIndex_.load(std::memory_order_acquire);
        return buffers_[currentRead];
    }

private:
    TelemetrySnapshot buffers_[2];
    std::atomic<int> readIndex_{0};
};
```

---

## 3. Toolchain, Build System y Dependencias

### Manifiesto de Dependencias (`vcpkg.json`)
```json
{
  "name": "iracing-gr86-companion",
  "version-string": "1.0.0",
  "dependencies": [
    {
      "name": "imgui",
      "features": ["win32-binding", "dx11-binding", "docking-experimental"]
    },
    "implot",
    "sqlite3",
    "simdjson",
    "yaml-cpp",
    "cpp-httplib"
  ]
}
```

### Configuración de Compilación (`CMakeLists.txt`)
```cmake
cmake_minimum_required(VERSION 3.28)
project(iracing-gr86-companion LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Opciones de advertencias y rigor técnico
if(MSVC)
    add_compile_options(/W4 /WX /permissive- /utf-8 /arch:AVX2)
else()
    add_compile_options(-Wall -Wextra -Werror -pedantic -mavx2)
endif()

# Localización de paquetes vía vcpkg
find_package(imgui CONFIG REQUIRED)
find_package(implot CONFIG REQUIRED)
find_package(sqlite3 CONFIG REQUIRED)
find_package(simdjson CONFIG REQUIRED)
find_package(yaml-cpp CONFIG REQUIRED)
find_package(httplib CONFIG REQUIRED)

# Fuentes del proyecto
add_executable(iracing-gr86-companion
    src/main.cpp
    src/core/irsdk_client.cpp
    src/ui/dx11_overlay.cpp
    src/ui/ui_controller.cpp
    src/ui/hud_renderer.cpp
    src/ui/motec_views.cpp
    src/analysis/ghost_manager.cpp
    src/analysis/coaching_engine.cpp
    src/analysis/setup_diagnostics.cpp
    src/analysis/tire_calculator.cpp
    src/audio/tts_engine.cpp
    src/ai/llm_advisor.cpp
    src/db/storage_repository.cpp
)

target_link_libraries(iracing-gr86-companion PRIVATE
    imgui::imgui
    implot::implot
    sqlite3::sqlite3
    simdjson::simdjson
    yaml-cpp::yaml-cpp
    httplib::httplib
    d3d11
    dxgi
    dwmapi
    winmm
)

target_include_directories(iracing-gr86-companion PRIVATE src)
```

---

## 4. Guardrails Técnicos No Negociables
1. **Sin Excepciones en el Hot Path:** Compilar con soporte de excepciones solo para inicialización; en bucles de telemetría utilizar `std::expected<T, E>` o códigos de error planos.
2. **Evitar False Sharing:** Todas las estructuras que sean leídas y escritas por hilos diferentes deben estar separadas y alineadas con `alignas(64)`.
3. **No Pasar Punteros Raw con Propiedad:** Utilizar semántica de movimiento (*move semantics*), `std::unique_ptr` para recursos pesados de inicialización, y referencias/spans para lectura.
4. **Validación Numérica en Cálculos Físicos:** Proteger todas las divisiones y funciones trigonométricas contra `NaN` e `Inf` (e.g. en el cálculo del slip angle o aceleración lateral).
