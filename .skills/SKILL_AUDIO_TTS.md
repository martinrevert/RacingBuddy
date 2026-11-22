# SKILL: Motor de Audio TTS y Coaching por Voz de Baja Latencia

## 1. Visión General Técnica
El sistema de avisos por voz asiste al piloto en pista sin obligarlo a desviar la mirada del vértice de la curva. Requiere una latencia de síntesis y reproducción inferior a 120 ms para que el evento sonoro coincida con la zona de frenada o giro. Se apoya en una arquitectura de sintetizador local de fonemas optimizado y cola de prioridad con control espacial de debounce.

---

## 2. Cola de Prioridad y Descarte de Mensajes Obsoletos

Los eventos de coaching son volátiles: una indicación de *"Frena tarde"* pierde todo valor si el coche ya transitó el ápice de la curva. Por ello, la cola de audio debe descartar mensajes caducados:

```cpp
#include <string>
#include <queue>
#include <mutex>
#include <chrono>

enum class AudioPriority {
    CRITICAL_SAFETY = 3, // Bloqueo inminente, trompo
    TACTICAL_COACH  = 2, // Frena tarde, anticipa acelerador
    INFO_LAP_DELTA  = 1  // Resumen de tiempo de vuelta al cruzar meta
};

struct AudioCue {
    std::string phrase;
    AudioPriority priority;
    float emittedDistPct;
    std::chrono::steady_clock::time_point timestamp;
    float maxTtlSeconds; // Tiempo de vida máximo del mensaje
};

class AudioQueueManager {
public:
    void EnqueueCue(const AudioCue& cue) {
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.push(cue);
    }

    bool PopNextValidCue(AudioCue& outCue, float currentCarDistPct) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto now = std::chrono::steady_clock::now();

        while (!queue_.empty()) {
            AudioCue top = queue_.top();
            queue_.pop();

            // 1. Verificar caducidad temporal
            float elapsedSec = std::chrono::duration<float>(now - top.timestamp).count();
            if (elapsedSec > top.maxTtlSeconds) {
                continue; // Descartado por tiempo expirado
            }

            // 2. Verificar caducidad espacial (si el auto avanzó más del 3% de la pista desde el evento)
            float distDiff = currentCarDistPct - top.emittedDistPct;
            if (distDiff < 0.0f) distDiff += 1.0f; // Manejo de cruce de meta
            if (distDiff > 0.03f) {
                continue; // Descartado por distancia superada
            }

            outCue = top;
            return true;
        }
        return false;
    }

private:
    struct ComparePriority {
        bool operator()(const AudioCue& a, const AudioCue& b) {
            return static_cast<int>(a.priority) < static_cast<int>(b.priority);
        }
    };

    std::priority_queue<AudioCue, std::vector<AudioCue>, ComparePriority> queue_;
    std::mutex mutex_;
};
```

---

## 3. Debounce Espacial y Máquina de Estados por Curva

Para evitar que el piloto reciba ráfagas molestas de indicaciones sobre la misma maniobra:
1. **Identificador de Curva:** Se divide la pista en sectores basados en la geometría del circuito.
2. **Bandera de Activación:** Cada curva permite un máximo de 1 alerta de frenada y 1 alerta de aceleración por vuelta.
3. **Reinicio de Banderas:** Las banderas de la curva $N$ se reinician automáticamente cuando el vehículo alcanza la curva $N+1$.

---

## 4. Síntesis Local de Voz (Streaming PCM)

Se recomienda integrar motores locales compactos:
* **Piper TTS (C++ API):** Modelos ONNX cuantizados de 15 MB a 60 MB ejecutados directamente en CPU vía ONNX Runtime. Genera audio a más de 5x tiempo real en un hilo secundario.
* **Salida de Audio:** Interfaz directa mediante **Windows Core Audio (WASAPI)** o **PortAudio** en modo exclusivo/búfer de bajo retardo (buffer size de 256 a 512 muestras a 22050 Hz / 44100 Hz).
* **Diccionario de Expresiones Clave:**
  * `BRAKE_LATE` $\rightarrow$ *"Frena antes"* o *"Late brake"*
  * `BRAKE_EARLY` $\rightarrow$ *"Alarga frenada"*
  * `TURN_IN_LATE` $\rightarrow$ *"Gira antes"*
  * `THROTTLE_EARLY` $\rightarrow$ *"Espera acelerador"*
  * `THROTTLE_LATE` $\rightarrow$ *"Acelera antes"*

---

## 5. Guardrails Técnicos No Negociables
1. **Prohibido el Bloqueo del Motor de Físicas:** El hilo de audio TTS es estrictamente asíncrono. Ninguna llamada a APIs de sonido debe retener el bucle de 60 Hz de iRSDK.
2. **Prioridad Absoluta al Descarte:** Si el sintetizador se retrasa y se acumulan más de 2 frases tácticas en la cola, vaciar la cola inmediatamente conservando solo las alertas críticas.
3. **Volumen Dinámico Configurable:** El motor de audio debe implementar un atenuador de volumen (*ducking*) para que los sonidos del motor de iRacing no enmascaren la instrucción vocal.
