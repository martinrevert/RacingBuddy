# SKILL: Motor de Inteligencia Artificial para Telemetria y Persistencia Relacional

## 1. Vision General Tecnica
El sistema integra una arquitectura hibrida de dos niveles:
1. Nivel 1 (Motor Determinista de Reglas en C++): Realiza el calculo numerico estricto de gradientes, contacto de topes de suspension, temperaturas OMI y equilibrio de subviraje/sobreviraje. Garantiza que jamas se recomiende un ajuste mecanicamente invalido o inexistente en el simulador.
2. Nivel 2 (Capa de Razonamiento AI - Local y Remota): Consume la salida estructurada del Nivel 1 para ofrecer explicaciones contextuales en lenguaje natural, estrategias para el piloto y diagnosticos comparativos entre stints.

---

## 2. Integracion de Modelos de Inteligencia Artificial

### A. Inferencia Local (Baja Latencia / Privacidad Offline)
- Opciones de Ejecucion:
  1. Servicio Local LLM (Loopback HTTP local) con modelos compactos cuantizados (e.g., Llama-3-8B o Qwen-2.5-7B).
  2. Motor nativo embebido en C++ enlazando bibliotecas de inferencia local de tensores/ONNX.
- Caso de Uso: Generacion instantanea de resumenes de stint al entrar al pitlane en menos de 1.5 segundos.

### B. Inferencia Remota (Cloud APIs - Analisis Profundo)
- Opciones de Conexion: Cliente asincrono en C++ sobre worker thread secundario comunicandose con endpoints de proveedores de lenguaje.
- Caso de Uso: Analisis de telemetria completa tras tandas de resistencia de 30+ vueltas, deteccion de patrones sutiles de degradacion y sugerencias de estilo de pilotaje.

### C. Contrato Estricto JSON (Schema)
Para evitar alucinaciones, la AI esta condicionada por un esquema JSON estricto con catalogo cerrado de parametros permitidos del Toyota GR86:
- component: Front ARB, Rear ARB, Front Bump Rubber, Front Spring Rate, Rear Spring Rate, Rear Wing Angle, Front Camber, Cold Tire Pressure.
- current_val
- proposed_val
- engineering_reasoning

---

## 3. Capa de Persistencia por Circuito (SQLite3)

Toda la telemetria procesada, vueltas ghost y perfiles de setup se indexan por circuito en la base de datos local:

```cpp
#include <sqlite3.h>
#include <string>
#include <vector>

class DatabaseManager {
public:
    bool Initialize(const std::string& dbPath) {
        if (sqlite3_open(dbPath.c_str(), &db_) != SQLITE_OK) return false;
        
        // Habilitar modo WAL para lecturas concurrentes sin bloqueo
        Execute("PRAGMA journal_mode = WAL;");
        Execute("PRAGMA synchronous = NORMAL;");
        
        CreateTables();
        return true;
    }

    bool SaveGhostLap(const std::string& trackId, float lapTime, const void* blobData, size_t blobSize) {
        const char* sql = "INSERT OR REPLACE INTO ghost_laps (track_id, lap_time, samples_blob) VALUES (?, ?, ?);";
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;

        sqlite3_bind_text(stmt, 1, trackId.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_double(stmt, 2, lapTime);
        sqlite3_bind_blob(stmt, 3, blobData, (int)blobSize, SQLITE_TRANSIENT);

        bool success = (sqlite3_step(stmt) == SQLITE_DONE);
        sqlite3_finalize(stmt);
        return success;
    }

private:
    sqlite3* db_ = nullptr;

    bool Execute(const char* query) {
        char* err = nullptr;
        return sqlite3_exec(db_, query, nullptr, nullptr, &err) == SQLITE_OK;
    }

    void CreateTables() {
        Execute("CREATE TABLE IF NOT EXISTS ghost_laps (track_id TEXT PRIMARY KEY, lap_time REAL, samples_blob BLOB);");
        Execute("CREATE TABLE IF NOT EXISTS setups (id INTEGER PRIMARY KEY, track_id TEXT, setup_name TEXT, yaml_data TEXT);");
        Execute("CREATE TABLE IF NOT EXISTS recommendations (id INTEGER PRIMARY KEY, track_id TEXT, timestamp DATETIME DEFAULT CURRENT_TIMESTAMP, json_payload TEXT);");
    }
};
```

---

## 4. Guardrails Tecnicos No Negociables
1. Validacion de Salida AI contra el Modelo Fisico: Nunca aplicar ni mostrar una recomendacion de la AI directamente en la interfaz sin antes pasarla por un filtro de validacion en C++ que verifique que el componente existe y el valor sugerido es alcanzable en el garaje del Toyota GR86.
2. Ejecucion Asincrona de Inferencia: Las llamadas a APIs remotas o procesos locales de IA deben realizarse en un hilo dedicado con std::future o colas de trabajo. Bloquear el hilo de renderizado o telemetria para esperar una respuesta de LLM esta estrictamente prohibido.
3. Manejo de Tiempos de Espera: Las peticiones a APIs de IA deben tener un timeout estricto de 10 segundos. Si expiran, se presenta inmediatamente el diagnostico del Nivel 1 determinista.
