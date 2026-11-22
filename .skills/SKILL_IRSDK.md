# SKILL: iRacing Telemetry SDK (irsdk_client.cpp) y Sincronización de Memoria Compartida

## 1. Visión General Técnica
El SDK de iRacing (`irsdk`) permite a aplicaciones externas acceder a un segmento de memoria compartida en Windows (`CreateFileMapping` / `MapViewOfFile`) que se actualiza a **60 Hz**. iRacing utiliza una arquitectura de **triple búfering** interno para que los lectores externos puedan capturar estados consistentes sin interferir con el motor de físicas de la simulación.

---

## 2. Arquitectura de Memoria Compartida de iRacing

### Mecanismo de Sincronización y Doble Evento
1. **Archivo en Memoria:** Nombre de archivo mapeado: `"Local\\IRSDKMemMapFileName"`.
2. **Evento de Notificación:** Evento Win32: `"Local\\IRSDKDataValidEvent"`. El hilo lector debe bloquearse eficientemente con `WaitForSingleObject` con un timeout de 30 ms en lugar de realizar sondeos continuos (*polling* / *busy-waiting*):

```cpp
#include <windows.h>
#include "irsdk_defines.h"

class IRSDKReader {
public:
    bool Connect() {
        hMemMapFile_ = OpenFileMappingA(FILE_MAP_READ, FALSE, IRSDK_MEMMAPFILENAME);
        if (!hMemMapFile_) return false;

        pHeader_ = (const irsdk_header*)MapViewOfFile(hMemMapFile_, FILE_MAP_READ, 0, 0, 0);
        if (!pHeader_) return false;

        hDataValidEvent_ = OpenEventA(SYNCHRONIZE, FALSE, IRSDK_DATAVALIDEVENTNAME);
        return hDataValidEvent_ != nullptr;
    }

    bool WaitForNewData(DWORD timeoutMs = 30) {
        if (!hDataValidEvent_) return false;
        DWORD res = WaitForSingleObject(hDataValidEvent_, timeoutMs);
        return res == WAIT_OBJECT_0;
    }

private:
    HANDLE hMemMapFile_ = nullptr;
    HANDLE hDataValidEvent_ = nullptr;
    const irsdk_header* pHeader_ = nullptr;
};
```

---

## 3. Lectura Consistente del Triple Búfer (Tick Checking)

El encabezado principal (`irsdk_header`) contiene un arreglo de 4 buffers (`irsdk_varBuf`). Tres de ellos ciclan a 60 Hz. Para evitar leer un buffer que iRacing está sobreescribiendo, se utiliza la técnica de verificación de tick:

```cpp
bool ReadLatestBuffer(const irsdk_header* header, char* destBuffer, int destSize) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        int curTick = -1;
        int latestBufferIdx = -1;

        // 1. Identificar el búfer con el tick más reciente
        for (int i = 0; i < header->numBuf; ++i) {
            if (header->varBuf[i].tickCount > curTick) {
                curTick = header->varBuf[i].tickCount;
                latestBufferIdx = i;
            }
        }

        if (latestBufferIdx < 0) return false;

        const auto& targetBuf = header->varBuf[latestBufferIdx];
        const char* srcPtr = (const char*)header + targetBuf.bufOffset;

        // 2. Copiar memoria
        std::memcpy(destBuffer, srcPtr, std::min(destSize, header->bufLen));

        // 3. Verificar si el tick no cambió durante la copia
        if (targetBuf.tickCount == curTick) {
            return true; // Lectura atómica y consistente exitosa
        }
    }
    return false; // Colisión de lectura por escritura concurrente
}
```

---

## 4. Caché de Desplazamientos de Variables (Offsets)

Buscar variables por nombre con `strcmp` a 60 Hz es prohibitivo. Se deben resolver y almacenar en caché los desplazamientos (*offsets*) de memoria una sola vez al conectar o cuando el encabezado incremente su versión (`header->varHeaderOffset`):

```cpp
struct ChannelOffsets {
    int lapDistPct = -1;
    int lapDist = -1;
    int speed = -1;
    int throttle = -1;
    int brake = -1;
    int steeringWheelAngle = -1;
    int yawRate = -1;
    int latAccel = -1;
    int longAccel = -1;
    int roll = -1;
    int pitch = -1;
    int isInPitLane = -1;
    int onTrack = -1;
    int lap = -1;
    int trackTemp = -1;
    int airTemp = -1;
    // Temperaturas de neumáticos (LF, RF, LR, RR - O, M, I)
    int lfTempCL = -1, lfTempCM = -1, lfTempCR = -1;
    int rfTempCL = -1, rfTempCM = -1, rfTempCR = -1;
    int lrTempCL = -1, lrTempCM = -1, lrTempCR = -1;
    int rrTempCL = -1, rrTempCM = -1, rrTempCR = -1;
    // Presiones en frío y en caliente
    int lfPressure = -1, rfPressure = -1, lrPressure = -1, rrPressure = -1;
};

void CacheOffsets(const irsdk_header* header, ChannelOffsets& offsets) {
    const irsdk_varHeader* varHeaders = (const irsdk_varHeader*)((const char*)header + header->varHeaderOffset);
    for (int i = 0; i < header->numVars; ++i) {
        const auto& v = varHeaders[i];
        if (strcmp(v.name, "LapDistPct") == 0) offsets.lapDistPct = v.offset;
        else if (strcmp(v.name, "Speed") == 0) offsets.speed = v.offset;
        else if (strcmp(v.name, "Throttle") == 0) offsets.throttle = v.offset;
        else if (strcmp(v.name, "Brake") == 0) offsets.brake = v.offset;
        else if (strcmp(v.name, "SteeringWheelAngle") == 0) offsets.steeringWheelAngle = v.offset;
        else if (strcmp(v.name, "YawRate") == 0) offsets.yawRate = v.offset;
        else if (strcmp(v.name, "IsInPitLane") == 0) offsets.isInPitLane = v.offset;
        // Mapeo exhaustivo del resto de variables requeridas
    }
}
```

---

## 5. Extracción y Parsing de SessionInfo (YAML)

El bloque `sessionInfo` contiene la configuración del setup del garaje, los límites del circuito, nombres de pilotos y tipos de sesiones.
* **Ubicación:** `(const char*)header + header->sessionInfoOffset`.
* **Detección de Cambios:** Monitorear `header->sessionInfoUpdateCounter`. Solo re-parsear cuando el contador aumente.
* **Técnica de Parseo:** Usar `yaml-cpp` o extracción quirúrgica de tokens clave en un hilo secundario para no bloquear el bucle de telemetría:
  * Extraer: `CarSetup -> Chassis -> Front -> AntiRollBar`, `BumpRubberLength`, `RearWingAngle`.

---

## 6. Guardrails Técnicos No Negociables
1. **Cero Polling Activo en CPU:** Nunca usar `while(true) { checkData(); }`. Usar siempre `WaitForSingleObject(hDataValidEvent, timeout)`.
2. **Control de Desconexión:** Si `WaitForSingleObject` retorna `WAIT_TIMEOUT` durante más de 1.5 segundos consecutivos, marcar estado `DISCONNECTED`, limpiar buffers y reintentar conexión con `OpenFileMapping`.
3. **Validación de Versión del SDK:** Comprobar siempre `header->ver == IRSDK_VER` y `header->status & irsdk_stConnected`.
4. **Protección contra Lecturas Truncadas:** Validar que el puntero mapeado sea válido antes de desreferenciar cualquier offset.
