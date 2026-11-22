#include "core/telemetry_types.hpp"

#include <simdjson.h>
#include <sqlite3.h>
#include <yaml-cpp/yaml.h>
#include <zlib.h>

#include <string>

namespace rb {

RuntimeCheckSummary RunCoreRuntimeSelfCheck() noexcept {
    RuntimeCheckSummary summary{};
    summary.sqliteVersion = sqlite3_libversion();
    summary.zlibVersion = zlibVersion();

    try {
        const YAML::Node node = YAML::Load("CarSetup:\n  RearWing: 10\n");
        summary.yamlOk = node["CarSetup"] && node["CarSetup"]["RearWing"].as<int>() == 10;
    } catch (...) {
        summary.yamlOk = false;
    }

    try {
        simdjson::ondemand::parser parser;
        const simdjson::padded_string json = R"({"vehicle":"Toyota GR86","brakeBias":50.0})"_padded;
        auto doc = parser.iterate(json);
        const double bias = doc["brakeBias"].get_double().value();
        summary.simdjsonOk = (bias == 50.0);
    } catch (...) {
        summary.simdjsonOk = false;
    }

    return summary;
}

} // namespace rb
