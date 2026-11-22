#include "core/session_info_parser.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

namespace rb {
namespace {

[[nodiscard]] std::string ToLowerAscii(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return out;
}

[[nodiscard]] std::string EnsureValidUtf8(std::string_view raw) {
    std::string out;
    out.reserve(raw.size() + 8);
    std::size_t i = 0;
    while (i < raw.size()) {
        const auto c = static_cast<unsigned char>(raw[i]);
        if (c < 0x80) {
            out.push_back(static_cast<char>(c));
            ++i;
            continue;
        }
        // Check valid multi-byte UTF-8 sequences
        if ((c & 0xE0) == 0xC0 && i + 1 < raw.size() &&
            (static_cast<unsigned char>(raw[i + 1]) & 0xC0) == 0x80 && c >= 0xC2) {
            out.append(raw.substr(i, 2));
            i += 2;
            continue;
        }
        if ((c & 0xF0) == 0xE0 && i + 2 < raw.size() &&
            (static_cast<unsigned char>(raw[i + 1]) & 0xC0) == 0x80 &&
            (static_cast<unsigned char>(raw[i + 2]) & 0xC0) == 0x80) {
            out.append(raw.substr(i, 3));
            i += 3;
            continue;
        }
        if ((c & 0xF8) == 0xF0 && i + 3 < raw.size() &&
            (static_cast<unsigned char>(raw[i + 1]) & 0xC0) == 0x80 &&
            (static_cast<unsigned char>(raw[i + 2]) & 0xC0) == 0x80 &&
            (static_cast<unsigned char>(raw[i + 3]) & 0xC0) == 0x80 && c <= 0xF4) {
            out.append(raw.substr(i, 4));
            i += 4;
            continue;
        }
        // Fallback: iRacing YAML uses Latin-1 / Windows-1252 (e.g. 0xFC -> 'ü')
        out.push_back(static_cast<char>(0xC0 | (c >> 6)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        ++i;
    }
    return out;
}

[[nodiscard]] float ParseLeadingFloat(std::string_view text, float fallback = 0.0f) noexcept {
    if (text.empty()) return fallback;
    std::string copy(text);
    char* endPtr = nullptr;
    const float val = std::strtof(copy.c_str(), &endPtr);
    if (endPtr == copy.c_str() || !std::isfinite(val)) {
        return fallback;
    }
    return val;
}

[[nodiscard]] float ParseLengthMeters(std::string_view text) noexcept {
    const float val = ParseLeadingFloat(text, 0.0f);
    const std::string lower = ToLowerAscii(text);
    if (lower.find("km") != std::string::npos) return val * 1000.0f;
    if (lower.find("mi") != std::string::npos) return val * 1609.344f;
    return val;
}

[[nodiscard]] float ParseTempCelsius(std::string_view text, float fallback = 25.0f) noexcept {
    const float val = ParseLeadingFloat(text, fallback);
    const std::string lower = ToLowerAscii(text);
    if (lower.find('f') != std::string::npos) {
        return (val - 32.0f) * (5.0f / 9.0f);
    }
    return val;
}

[[nodiscard]] float ParsePressurePsi(std::string_view text, float fallback = 25.0f) noexcept {
    const float val = ParseLeadingFloat(text, fallback);
    const std::string lower = ToLowerAscii(text);
    if (lower.find("kpa") != std::string::npos) {
        return val * 0.14503774f;
    }
    if (lower.find("bar") != std::string::npos) {
        return val * 14.503774f;
    }
    return val;
}

[[nodiscard]] float ParseDistanceMm(std::string_view text, float fallback = 0.0f) noexcept {
    const float val = ParseLeadingFloat(text, fallback);
    const std::string lower = ToLowerAscii(text);
    if (lower.find("in") != std::string::npos || lower.find('"') != std::string::npos) {
        return val * 25.4f;
    }
    return val;
}

[[nodiscard]] float ParseSpringRateNmm(std::string_view text, float fallback = 50.0f) noexcept {
    const float val = ParseLeadingFloat(text, fallback);
    const std::string lower = ToLowerAscii(text);
    if (lower.find("lb") != std::string::npos) {
        return val * 0.1751268f;
    }
    return val;
}

[[nodiscard]] float ParseFuelLiters(std::string_view text, float fallback = 25.0f) noexcept {
    const float val = ParseLeadingFloat(text, fallback);
    const std::string lower = ToLowerAscii(text);
    if (lower.find("gal") != std::string::npos) {
        return val * 3.78541f;
    }
    return val;
}

[[nodiscard]] std::array<float, 3> ParseTripleTempsC(const YAML::Node& node) {
    std::array<float, 3> out{70.0f, 70.0f, 70.0f};
    if (!node) return out;

    if (node.IsSequence()) {
        for (std::size_t i = 0; i < 3 && i < node.size(); ++i) {
            out[i] = ParseTempCelsius(node[i].as<std::string>("70 C"), 70.0f);
        }
        return out;
    }

    const std::string raw = node.as<std::string>("");
    std::stringstream ss(raw);
    std::string item;
    std::size_t idx = 0;
    while (std::getline(ss, item, ',') && idx < 3) {
        out[idx++] = ParseTempCelsius(item, 70.0f);
    }
    return out;
}

[[nodiscard]] std::array<float, 3> ParseTripleTreadPct(const YAML::Node& node) {
    std::array<float, 3> out{100.0f, 100.0f, 100.0f};
    if (!node) return out;

    if (node.IsSequence()) {
        for (std::size_t i = 0; i < 3 && i < node.size(); ++i) {
            out[i] = ParseLeadingFloat(node[i].as<std::string>("100"), 100.0f);
        }
        return out;
    }

    const std::string raw = node.as<std::string>("");
    std::stringstream ss(raw);
    std::string item;
    std::size_t idx = 0;
    while (std::getline(ss, item, ',') && idx < 3) {
        out[idx++] = ParseLeadingFloat(item, 100.0f);
    }
    return out;
}

void ParseTireCornerNode(const YAML::Node& cornerNode,
                         std::size_t cornerIdx,
                         gr86::GarageSetup& setup) {
    if (!cornerNode || !cornerNode.IsMap() || cornerIdx >= 4) return;
    if (cornerNode["StartingPressure"]) {
        setup.startingColdPsi[cornerIdx] = ParsePressurePsi(cornerNode["StartingPressure"].as<std::string>(), 25.0f);
    }
    if (cornerNode["LastHotPressure"]) {
        setup.lastHotPsi[cornerIdx] = ParsePressurePsi(cornerNode["LastHotPressure"].as<std::string>(), 30.0f);
    }
    if (cornerNode["LastTempsOMI"]) {
        setup.lastTempsOmiC[cornerIdx] = ParseTripleTempsC(cornerNode["LastTempsOMI"]);
    } else if (cornerNode["LastTempsIMO"]) {
        auto imo = ParseTripleTempsC(cornerNode["LastTempsIMO"]);
        setup.lastTempsOmiC[cornerIdx] = {imo[2], imo[1], imo[0]};
    }
    if (cornerNode["TreadRemaining"]) {
        setup.treadRemainingPct[cornerIdx] = ParseTripleTreadPct(cornerNode["TreadRemaining"]);
    }
}

[[nodiscard]] gr86::BrakePadCompound ParseBrakePadCompound(std::string_view text) noexcept {
    const std::string lower = ToLowerAscii(text);
    if (lower.find("high") != std::string::npos) return gr86::BrakePadCompound::HighFriction;
    if (lower.find("low") != std::string::npos) return gr86::BrakePadCompound::LowFriction;
    return gr86::BrakePadCompound::MediumFriction;
}

[[nodiscard]] gr86::FrontArbSize ParseFrontArbSize(std::string_view text) noexcept {
    const std::string lower = ToLowerAscii(text);
    if (lower.find("discon") != std::string::npos) return gr86::FrontArbSize::Disconnected;
    if (lower.find("stiff") != std::string::npos) return gr86::FrontArbSize::Stiff;
    return gr86::FrontArbSize::Soft;
}

[[nodiscard]] gr86::RearArbSize ParseRearArbSize(std::string_view text) noexcept {
    const std::string lower = ToLowerAscii(text);
    if (lower.find("discon") != std::string::npos) return gr86::RearArbSize::Disconnected;
    return gr86::RearArbSize::Soft;
}

[[nodiscard]] gr86::RearWingAngle ParseRearWingAngle(std::string_view text) noexcept {
    const int deg = static_cast<int>(std::lround(ParseLeadingFloat(text, 10.0f)));
    if (deg <= 7) return gr86::RearWingAngle::Deg5;
    if (deg >= 13) return gr86::RearWingAngle::Deg15;
    return gr86::RearWingAngle::Deg10;
}

} // namespace

Result<SessionMetadata> ParseSessionInfoYaml(std::string_view yamlText) {
    if (yamlText.empty()) {
        return ErrorCode::ParseError;
    }

    try {
        const YAML::Node root = YAML::Load(std::string(yamlText));
        if (!root || !root.IsMap()) {
            return ErrorCode::ParseError;
        }

        SessionMetadata meta{};

        if (const YAML::Node weekend = root["WeekendInfo"]; weekend && weekend.IsMap()) {
            if (weekend["TrackID"]) meta.track.trackId = weekend["TrackID"].as<int64_t>(0);
            if (weekend["TrackDisplayName"]) {
                meta.track.trackName = EnsureValidUtf8(weekend["TrackDisplayName"].as<std::string>(""));
            } else if (weekend["TrackName"]) {
                meta.track.trackName = EnsureValidUtf8(weekend["TrackName"].as<std::string>(""));
            }
            if (weekend["TrackConfigName"]) {
                meta.track.trackConfig = EnsureValidUtf8(weekend["TrackConfigName"].as<std::string>(""));
            }
            if (weekend["TrackLength"]) {
                meta.track.trackLengthMeters = ParseLengthMeters(weekend["TrackLength"].as<std::string>("0 m"));
            }
            if (weekend["TrackSurfaceTemp"]) {
                meta.track.trackTempC = ParseTempCelsius(weekend["TrackSurfaceTemp"].as<std::string>("25 C"), 25.0f);
            }
            if (weekend["TrackAirTemp"]) {
                meta.track.airTempC = ParseTempCelsius(weekend["TrackAirTemp"].as<std::string>("20 C"), 20.0f);
            }
        }

        if (const YAML::Node driverInfo = root["DriverInfo"]; driverInfo && driverInfo.IsMap()) {
            const int playerIdx = driverInfo["DriverCarIdx"] ? driverInfo["DriverCarIdx"].as<int>(0) : 0;
            if (const YAML::Node drivers = driverInfo["Drivers"]; drivers && drivers.IsSequence()) {
                for (const auto& drv : drivers) {
                    if (drv["CarIdx"] && drv["CarIdx"].as<int>(-1) == playerIdx) {
                        meta.carPath = drv["CarPath"] ? EnsureValidUtf8(drv["CarPath"].as<std::string>("")) : "";
                        meta.carScreenName = drv["CarScreenName"] ? EnsureValidUtf8(drv["CarScreenName"].as<std::string>("")) : "";
                        break;
                    }
                }
            }
        }

        const std::string carPathLower = ToLowerAscii(meta.carPath);
        const std::string carNameLower = ToLowerAscii(meta.carScreenName);
        meta.isToyotaGr86 = (carPathLower.find("gr86") != std::string::npos) ||
                            (carNameLower.find("gr86") != std::string::npos);

        if (const YAML::Node carSetup = root["CarSetup"]; carSetup && carSetup.IsMap()) {
            YAML::Emitter emitter;
            emitter << carSetup;
            meta.rawSetupYaml = emitter.c_str();

            const YAML::Node tiresNode = carSetup["Tires"] ? carSetup["Tires"] : carSetup["TiresAero"];
            if (tiresNode && tiresNode.IsMap()) {
                ParseTireCornerNode(tiresNode["LeftFront"], 0, meta.setup);
                ParseTireCornerNode(tiresNode["RightFront"], 1, meta.setup);
                ParseTireCornerNode(tiresNode["LeftRear"], 2, meta.setup);
                ParseTireCornerNode(tiresNode["RightRear"], 3, meta.setup);
            }

            if (const YAML::Node chassis = carSetup["Chassis"]; chassis && chassis.IsMap()) {
                if (const YAML::Node front = chassis["Front"]; front && front.IsMap()) {
                    if (front["ArbSize"]) meta.setup.frontArbSize = ParseFrontArbSize(front["ArbSize"].as<std::string>());
                    if (front["ArbSetting"]) meta.setup.frontArbSetting = static_cast<uint8_t>(std::clamp(front["ArbSetting"].as<int>(2), 1, 3));
                    if (front["BumpRubberLength"]) meta.setup.frontBumpRubberLengthMm = ParseDistanceMm(front["BumpRubberLength"].as<std::string>(), 20.0f);
                    if (front["BumpRubberGap"]) meta.setup.frontBumpRubberLengthMm = ParseDistanceMm(front["BumpRubberGap"].as<std::string>(), 20.0f);
                    if (front["SpringRate"]) meta.setup.frontSpringRateNmm = ParseSpringRateNmm(front["SpringRate"].as<std::string>(), 52.5f);
                    if (front["BumpStiffness"]) meta.setup.frontBumpClicks = static_cast<int8_t>(front["BumpStiffness"].as<int>(0));
                    if (front["ReboundStiffness"]) meta.setup.frontReboundClicks = static_cast<int8_t>(front["ReboundStiffness"].as<int>(0));
                    if (front["ToeIn"]) meta.setup.frontToeInMm = ParseDistanceMm(front["ToeIn"].as<std::string>(), -1.0f);
                    if (front["CrossWeight"]) meta.setup.crossWeightPct = ParseLeadingFloat(front["CrossWeight"].as<std::string>(), 50.0f);
                    if (front["NoseWeight"]) meta.setup.noseWeightPct = ParseLeadingFloat(front["NoseWeight"].as<std::string>(), 53.5f);
                }

                if (const YAML::Node rear = chassis["Rear"]; rear && rear.IsMap()) {
                    if (rear["ArbSize"]) meta.setup.rearArbSize = ParseRearArbSize(rear["ArbSize"].as<std::string>());
                    if (rear["ArbSetting"]) meta.setup.rearArbSetting = static_cast<uint8_t>(std::clamp(rear["ArbSetting"].as<int>(1), 1, 2));
                    if (rear["SpringRate"]) meta.setup.rearSpringRateNmm = ParseSpringRateNmm(rear["SpringRate"].as<std::string>(), 43.8f);
                    if (rear["BumpStiffness"]) meta.setup.rearBumpClicks = static_cast<int8_t>(rear["BumpStiffness"].as<int>(0));
                    if (rear["ReboundStiffness"]) meta.setup.rearReboundClicks = static_cast<int8_t>(rear["ReboundStiffness"].as<int>(0));
                    if (rear["ToeIn"]) meta.setup.rearToeInMm = std::max(0.0f, ParseDistanceMm(rear["ToeIn"].as<std::string>(), 2.0f));
                    if (rear["RearWingSetting"]) meta.setup.rearWingAngle = ParseRearWingAngle(rear["RearWingSetting"].as<std::string>());
                    if (rear["RearWingAngle"]) meta.setup.rearWingAngle = ParseRearWingAngle(rear["RearWingAngle"].as<std::string>());
                    if (rear["FuelLevel"]) meta.setup.fuelLevelLiters = ParseFuelLiters(rear["FuelLevel"].as<std::string>(), 25.0f);
                }

                auto parseWeightLbs = [](std::string_view text, float fallback) noexcept {
                    const float val = ParseLeadingFloat(text, fallback);
                    const std::string lower = ToLowerAscii(text);
                    if (lower.find("kg") != std::string::npos) return val * 2.2046226f;
                    if (lower.find("n") != std::string::npos && lower.find("in") == std::string::npos) return val * 0.2248089f;
                    return val;
                };

                if (const YAML::Node lf = chassis["LeftFront"]; lf && lf.IsMap()) {
                    ParseTireCornerNode(lf, 0, meta.setup);
                    if (lf["CornerWeight"]) meta.setup.cornerWeightLbs[0] = parseWeightLbs(lf["CornerWeight"].as<std::string>(), meta.setup.cornerWeightLbs[0]);
                    if (lf["RideHeight"]) meta.setup.rideHeightMm[0] = ParseDistanceMm(lf["RideHeight"].as<std::string>(), meta.setup.rideHeightMm[0]);
                    if (lf["Camber"]) meta.setup.frontCamberDeg = ParseLeadingFloat(lf["Camber"].as<std::string>(), -3.2f);
                    if (lf["ToeIn"]) meta.setup.frontToeInMm = ParseDistanceMm(lf["ToeIn"].as<std::string>(), meta.setup.frontToeInMm);
                    if (lf["SpringPerchOffset"]) {
                        const float mm = ParseDistanceMm(lf["SpringPerchOffset"].as<std::string>(), meta.setup.cornerSpringPerchOffsetMm[0]);
                        meta.setup.frontSpringPerchOffsetMm = mm;
                        meta.setup.cornerSpringPerchOffsetMm[0] = mm;
                    }
                    if (lf["SpringRate"]) meta.setup.frontSpringRateNmm = ParseSpringRateNmm(lf["SpringRate"].as<std::string>(), meta.setup.frontSpringRateNmm);
                    if (lf["BumpRubberLength"]) meta.setup.frontBumpRubberLengthMm = ParseDistanceMm(lf["BumpRubberLength"].as<std::string>(), 20.0f);
                    if (lf["BumpRubberGap"]) meta.setup.frontBumpRubberLengthMm = ParseDistanceMm(lf["BumpRubberGap"].as<std::string>(), meta.setup.frontBumpRubberLengthMm);
                    if (lf["BumpStiffness"]) meta.setup.frontBumpClicks = static_cast<int8_t>(lf["BumpStiffness"].as<int>(meta.setup.frontBumpClicks));
                    if (lf["LsCompDamping"]) meta.setup.frontBumpClicks = static_cast<int8_t>(lf["LsCompDamping"].as<int>(meta.setup.frontBumpClicks));
                    if (lf["BumpDamping"]) meta.setup.frontBumpClicks = static_cast<int8_t>(lf["BumpDamping"].as<int>(meta.setup.frontBumpClicks));
                    if (lf["ReboundStiffness"]) meta.setup.frontReboundClicks = static_cast<int8_t>(lf["ReboundStiffness"].as<int>(meta.setup.frontReboundClicks));
                    if (lf["LsRebDamping"]) meta.setup.frontReboundClicks = static_cast<int8_t>(lf["LsRebDamping"].as<int>(meta.setup.frontReboundClicks));
                    if (lf["ReboundDamping"]) meta.setup.frontReboundClicks = static_cast<int8_t>(lf["ReboundDamping"].as<int>(meta.setup.frontReboundClicks));
                }
                if (const YAML::Node rf = chassis["RightFront"]; rf && rf.IsMap()) {
                    ParseTireCornerNode(rf, 1, meta.setup);
                    if (rf["CornerWeight"]) meta.setup.cornerWeightLbs[1] = parseWeightLbs(rf["CornerWeight"].as<std::string>(), meta.setup.cornerWeightLbs[1]);
                    if (rf["RideHeight"]) meta.setup.rideHeightMm[1] = ParseDistanceMm(rf["RideHeight"].as<std::string>(), meta.setup.rideHeightMm[1]);
                    if (rf["SpringPerchOffset"]) meta.setup.cornerSpringPerchOffsetMm[1] = ParseDistanceMm(rf["SpringPerchOffset"].as<std::string>(), meta.setup.cornerSpringPerchOffsetMm[1]);
                }
                if (const YAML::Node lr = chassis["LeftRear"]; lr && lr.IsMap()) {
                    ParseTireCornerNode(lr, 2, meta.setup);
                    if (lr["CornerWeight"]) meta.setup.cornerWeightLbs[2] = parseWeightLbs(lr["CornerWeight"].as<std::string>(), meta.setup.cornerWeightLbs[2]);
                    if (lr["RideHeight"]) meta.setup.rideHeightMm[2] = ParseDistanceMm(lr["RideHeight"].as<std::string>(), meta.setup.rideHeightMm[2]);
                    if (lr["Camber"]) meta.setup.rearCamberDeg = ParseLeadingFloat(lr["Camber"].as<std::string>(), -2.8f);
                    if (lr["ToeIn"]) meta.setup.rearToeInMm = std::max(0.0f, ParseDistanceMm(lr["ToeIn"].as<std::string>(), meta.setup.rearToeInMm));
                    if (lr["SpringPerchOffset"]) {
                        const float mm = ParseDistanceMm(lr["SpringPerchOffset"].as<std::string>(), meta.setup.cornerSpringPerchOffsetMm[2]);
                        meta.setup.rearSpringPerchOffsetMm = mm;
                        meta.setup.cornerSpringPerchOffsetMm[2] = mm;
                    }
                    if (lr["SpringRate"]) meta.setup.rearSpringRateNmm = ParseSpringRateNmm(lr["SpringRate"].as<std::string>(), meta.setup.rearSpringRateNmm);
                    if (lr["BumpStiffness"]) meta.setup.rearBumpClicks = static_cast<int8_t>(lr["BumpStiffness"].as<int>(meta.setup.rearBumpClicks));
                    if (lr["LsCompDamping"]) meta.setup.rearBumpClicks = static_cast<int8_t>(lr["LsCompDamping"].as<int>(meta.setup.rearBumpClicks));
                    if (lr["BumpDamping"]) meta.setup.rearBumpClicks = static_cast<int8_t>(lr["BumpDamping"].as<int>(meta.setup.rearBumpClicks));
                    if (lr["ReboundStiffness"]) meta.setup.rearReboundClicks = static_cast<int8_t>(lr["ReboundStiffness"].as<int>(meta.setup.rearReboundClicks));
                    if (lr["LsRebDamping"]) meta.setup.rearReboundClicks = static_cast<int8_t>(lr["LsRebDamping"].as<int>(meta.setup.rearReboundClicks));
                    if (lr["ReboundDamping"]) meta.setup.rearReboundClicks = static_cast<int8_t>(lr["ReboundDamping"].as<int>(meta.setup.rearReboundClicks));
                }
                if (const YAML::Node rr = chassis["RightRear"]; rr && rr.IsMap()) {
                    ParseTireCornerNode(rr, 3, meta.setup);
                    if (rr["CornerWeight"]) meta.setup.cornerWeightLbs[3] = parseWeightLbs(rr["CornerWeight"].as<std::string>(), meta.setup.cornerWeightLbs[3]);
                    if (rr["RideHeight"]) meta.setup.rideHeightMm[3] = ParseDistanceMm(rr["RideHeight"].as<std::string>(), meta.setup.rideHeightMm[3]);
                    if (rr["SpringPerchOffset"]) meta.setup.cornerSpringPerchOffsetMm[3] = ParseDistanceMm(rr["SpringPerchOffset"].as<std::string>(), meta.setup.cornerSpringPerchOffsetMm[3]);
                }
            }

            if (const YAML::Node dials = carSetup["InCarDials"] ? carSetup["InCarDials"] : carSetup["Brakes"]; dials && dials.IsMap()) {
                if (dials["BrakePads"]) meta.setup.brakePads = ParseBrakePadCompound(dials["BrakePads"].as<std::string>());
                if (dials["AbsSetting"]) meta.setup.absSetting = static_cast<uint8_t>(std::clamp(dials["AbsSetting"].as<int>(2), 0, 3));
                if (dials["TcSetting"]) meta.setup.tcSetting = static_cast<uint8_t>(std::clamp(dials["TcSetting"].as<int>(1), 0, 3));
            }

            if (const YAML::Node aero = carSetup["TiresAero"]; aero && aero.IsMap()) {
                if (const YAML::Node wing = aero["AeroSettings"]; wing && wing.IsMap()) {
                    if (wing["RearWingAngle"]) meta.setup.rearWingAngle = ParseRearWingAngle(wing["RearWingAngle"].as<std::string>());
                    if (wing["RearWingSetting"]) meta.setup.rearWingAngle = ParseRearWingAngle(wing["RearWingSetting"].as<std::string>());
                }
            }

            // Immutable physical constraint for Toyota GR86 in iRacing
            meta.setup.brakeBiasPct = gr86::kLockedBrakeBiasPct;
        }

        return meta;
    } catch (...) {
        return ErrorCode::ParseError;
    }
}

std::string SerializeGr86SetupYaml(const gr86::GarageSetup& setup) {
    YAML::Emitter out;
    out << YAML::BeginMap;
    out << YAML::Key << "CarSetup" << YAML::Value << YAML::BeginMap;

    out << YAML::Key << "InCarDials" << YAML::Value << YAML::BeginMap;
    out << YAML::Key << "BrakePressureBias" << YAML::Value << "50.0%";
    out << YAML::Key << "BrakePads" << YAML::Value
        << (setup.brakePads == gr86::BrakePadCompound::HighFriction ? "High Friction"
            : setup.brakePads == gr86::BrakePadCompound::LowFriction ? "Low Friction"
                                                                     : "Medium Friction");
    out << YAML::Key << "AbsSetting" << YAML::Value << static_cast<int>(setup.absSetting);
    out << YAML::Key << "TcSetting" << YAML::Value << static_cast<int>(setup.tcSetting);
    out << YAML::EndMap;

    out << YAML::Key << "Chassis" << YAML::Value << YAML::BeginMap;

    out << YAML::Key << "Front" << YAML::Value << YAML::BeginMap;
    out << YAML::Key << "ArbSize" << YAML::Value
        << (setup.frontArbSize == gr86::FrontArbSize::Stiff ? "Stiff"
            : setup.frontArbSize == gr86::FrontArbSize::Disconnected ? "Disconnected"
                                                                     : "Soft");
    out << YAML::Key << "ArbSetting" << YAML::Value << static_cast<int>(setup.frontArbSetting);
    out << YAML::Key << "BumpRubberLengthMm" << YAML::Value << setup.frontBumpRubberLengthMm;
    out << YAML::Key << "SpringRateNmm" << YAML::Value << setup.frontSpringRateNmm;
    out << YAML::Key << "BumpStiffness" << YAML::Value << static_cast<int>(setup.frontBumpClicks);
    out << YAML::Key << "ReboundStiffness" << YAML::Value << static_cast<int>(setup.frontReboundClicks);
    out << YAML::Key << "SpringPerchOffsetMm" << YAML::Value << setup.frontSpringPerchOffsetMm;
    out << YAML::Key << "CamberDeg" << YAML::Value << setup.frontCamberDeg;
    out << YAML::Key << "ToeInMm" << YAML::Value << setup.frontToeInMm;
    out << YAML::EndMap;

    out << YAML::Key << "Rear" << YAML::Value << YAML::BeginMap;
    out << YAML::Key << "ArbSize" << YAML::Value
        << (setup.rearArbSize == gr86::RearArbSize::Disconnected ? "Disconnected" : "Soft");
    out << YAML::Key << "ArbSetting" << YAML::Value << static_cast<int>(setup.rearArbSetting);
    out << YAML::Key << "SpringRateNmm" << YAML::Value << setup.rearSpringRateNmm;
    out << YAML::Key << "BumpStiffness" << YAML::Value << static_cast<int>(setup.rearBumpClicks);
    out << YAML::Key << "ReboundStiffness" << YAML::Value << static_cast<int>(setup.rearReboundClicks);
    out << YAML::Key << "SpringPerchOffsetMm" << YAML::Value << setup.rearSpringPerchOffsetMm;
    out << YAML::Key << "CamberDeg" << YAML::Value << setup.rearCamberDeg;
    out << YAML::Key << "ToeInMm" << YAML::Value << std::max(0.0f, setup.rearToeInMm);
    out << YAML::Key << "RearWingAngle" << YAML::Value << static_cast<int>(setup.rearWingAngle);
    out << YAML::Key << "FuelLevelL" << YAML::Value << setup.fuelLevelLiters;
    out << YAML::EndMap;

    out << YAML::EndMap; // Chassis
    out << YAML::EndMap; // CarSetup
    out << YAML::EndMap;
    return out.c_str();
}

} // namespace rb
