#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace rb {

enum class UnitSystem : uint8_t {
    Metric = 0,   // iRacing Metric: kPa, C, km/h, m, mm, mm/s, N/mm, L
    Imperial = 1  // iRacing English/Imperial: psi, F, mph, ft, in, in/s, lbs/in, gal
};

[[nodiscard]] inline UnitSystem ParseUnitSystem(std::string_view text,
                                                UnitSystem fallback = UnitSystem::Metric) noexcept {
    std::string lower;
    lower.reserve(text.size());
    for (unsigned char c : text) {
        lower.push_back(static_cast<char>(std::tolower(c)));
    }
    if (lower == "imperial" || lower == "english" || lower == "en" || lower == "psi") {
        return UnitSystem::Imperial;
    }
    if (lower == "metric" || lower == "metrico" || lower == "kpa" || lower == "si") {
        return UnitSystem::Metric;
    }
    return fallback;
}

[[nodiscard]] constexpr const char* FormatUnitSystemName(UnitSystem sys) noexcept {
    return (sys == UnitSystem::Imperial) ? "imperial" : "metric";
}

// Conversion factors matching iRacing telemetry & garage units
inline constexpr float kPsiToKpa = 6.894757f;
inline constexpr float kKmhToMph = 0.6213712f;
inline constexpr float kMetersToFeet = 3.2808399f;
inline constexpr float kMmPerInch = 25.4f;
inline constexpr float kNmmPerLbIn = 0.1751268f;
inline constexpr float kLitersPerGal = 3.7854118f;

[[nodiscard]] constexpr float PressurePsiToDisplay(float psi, UnitSystem sys) noexcept {
    return (sys == UnitSystem::Metric) ? (psi * kPsiToKpa) : psi;
}

[[nodiscard]] constexpr float TempCToDisplay(float celsius, UnitSystem sys) noexcept {
    return (sys == UnitSystem::Imperial) ? (celsius * 1.8f + 32.0f) : celsius;
}

[[nodiscard]] constexpr float TempDeltaCToDisplay(float deltaC, UnitSystem sys) noexcept {
    return (sys == UnitSystem::Imperial) ? (deltaC * 1.8f) : deltaC;
}

[[nodiscard]] constexpr float SpeedKmhToDisplay(float kmh, UnitSystem sys) noexcept {
    return (sys == UnitSystem::Imperial) ? (kmh * kKmhToMph) : kmh;
}

[[nodiscard]] constexpr float DistMetersToDisplay(float meters, UnitSystem sys) noexcept {
    return (sys == UnitSystem::Imperial) ? (meters * kMetersToFeet) : meters;
}

[[nodiscard]] constexpr float DisplayToDistMeters(float displayDist, UnitSystem sys) noexcept {
    return (sys == UnitSystem::Imperial) ? (displayDist / kMetersToFeet) : displayDist;
}

[[nodiscard]] constexpr float LengthMmToDisplay(float mm, UnitSystem sys) noexcept {
    return (sys == UnitSystem::Imperial) ? (mm / kMmPerInch) : mm;
}

[[nodiscard]] constexpr float DamperVelMmsToDisplay(float mmPerSec, UnitSystem sys) noexcept {
    return (sys == UnitSystem::Imperial) ? (mmPerSec / kMmPerInch) : mmPerSec;
}

[[nodiscard]] constexpr float SpringNmmToDisplay(float nPerMm, UnitSystem sys) noexcept {
    return (sys == UnitSystem::Imperial) ? (nPerMm / kNmmPerLbIn) : nPerMm;
}

[[nodiscard]] constexpr float FuelLitersToDisplay(float liters, UnitSystem sys) noexcept {
    return (sys == UnitSystem::Imperial) ? (liters / kLitersPerGal) : liters;
}

[[nodiscard]] constexpr const char* PressureUnitLabel(UnitSystem sys) noexcept {
    return (sys == UnitSystem::Metric) ? "kPa" : "psi";
}

[[nodiscard]] constexpr const char* TempUnitLabel(UnitSystem sys) noexcept {
    return (sys == UnitSystem::Metric) ? "C" : "F";
}

[[nodiscard]] constexpr const char* SpeedUnitLabel(UnitSystem sys) noexcept {
    return (sys == UnitSystem::Metric) ? "km/h" : "mph";
}

[[nodiscard]] constexpr const char* DistanceUnitLabel(UnitSystem sys) noexcept {
    return (sys == UnitSystem::Metric) ? "m" : "ft";
}

[[nodiscard]] constexpr const char* LengthFineUnitLabel(UnitSystem sys) noexcept {
    return (sys == UnitSystem::Metric) ? "mm" : "in";
}

[[nodiscard]] constexpr const char* DamperVelUnitLabel(UnitSystem sys) noexcept {
    return (sys == UnitSystem::Metric) ? "mm/s" : "in/s";
}

[[nodiscard]] constexpr const char* SpringUnitLabel(UnitSystem sys) noexcept {
    return (sys == UnitSystem::Metric) ? "N/mm" : "lbs/in";
}

[[nodiscard]] constexpr const char* FuelUnitLabel(UnitSystem sys) noexcept {
    return (sys == UnitSystem::Metric) ? "L" : "gal";
}

[[nodiscard]] inline std::string FormatPressureValue(float psi, UnitSystem sys) {
    char buf[32];
    if (sys == UnitSystem::Metric) {
        std::snprintf(buf, sizeof(buf), "%.0f kPa", PressurePsiToDisplay(psi, sys));
    } else {
        std::snprintf(buf, sizeof(buf), "%.1f psi", psi);
    }
    return buf;
}

[[nodiscard]] inline std::string FormatPressureDelta(float deltaPsi, UnitSystem sys) {
    char buf[32];
    if (sys == UnitSystem::Metric) {
        std::snprintf(buf, sizeof(buf), "%+.0f kPa", PressurePsiToDisplay(deltaPsi, sys));
    } else {
        std::snprintf(buf, sizeof(buf), "%+.1f psi", deltaPsi);
    }
    return buf;
}

[[nodiscard]] inline std::string FormatWeightValue(float lbs, UnitSystem sys) {
    char buf[32];
    if (sys == UnitSystem::Metric) {
        std::snprintf(buf, sizeof(buf), "%.0f kg", lbs * 0.45359237f);
    } else {
        std::snprintf(buf, sizeof(buf), "%.0f lbs", lbs);
    }
    return buf;
}

[[nodiscard]] inline std::string FormatToeValue(float mm, UnitSystem sys) {
    char buf[32];
    if (sys == UnitSystem::Imperial) {
        std::snprintf(buf, sizeof(buf), "%+.3f in", mm / kMmPerInch);
    } else {
        std::snprintf(buf, sizeof(buf), "%+.1f mm", mm);
    }
    return buf;
}

[[nodiscard]] inline std::string FormatLapTimeMmSsMs(float seconds) {
    if (!std::isfinite(seconds) || seconds <= 0.0f) {
        return "--:--.---";
    }
    const long long totalMs = std::llround(static_cast<double>(seconds) * 1000.0);
    if (totalMs <= 0) {
        return "--:--.---";
    }
    const long long minutes = totalMs / 60000;
    const long long remMs = totalMs % 60000;
    const long long secs = remMs / 1000;
    const long long ms = remMs % 1000;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02lld:%02lld.%03lld", minutes, secs, ms);
    return buf;
}

[[nodiscard]] inline std::string FormatLengthFineValue(float mm, UnitSystem sys) {
    char buf[32];
    if (sys == UnitSystem::Metric) {
        std::snprintf(buf, sizeof(buf), "%.1f mm", mm);
    } else {
        std::snprintf(buf, sizeof(buf), "%.2f in", LengthMmToDisplay(mm, sys));
    }
    return buf;
}

[[nodiscard]] inline std::string FormatSpringValue(float nPerMm, UnitSystem sys) {
    char buf[32];
    if (sys == UnitSystem::Metric) {
        std::snprintf(buf, sizeof(buf), "%.1f N/mm", nPerMm);
    } else {
        std::snprintf(buf, sizeof(buf), "%.0f lbs/in", SpringNmmToDisplay(nPerMm, sys));
    }
    return buf;
}

} // namespace rb
