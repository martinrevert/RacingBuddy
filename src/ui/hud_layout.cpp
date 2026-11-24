#include "ui/hud_layout.hpp"

#include <simdjson.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

namespace rb::ui {
namespace {

[[nodiscard]] float ReadPointCoord(simdjson::ondemand::object root,
                                   std::string_view widgetKey,
                                   std::string_view coordKey,
                                   float fallback) {
    auto wField = root.find_field_unordered(widgetKey);
    if (wField.error()) return fallback;
    simdjson::ondemand::object wObj;
    if (wField.get_object().get(wObj) != simdjson::SUCCESS) return fallback;
    auto cField = wObj.find_field_unordered(coordKey);
    if (cField.error()) return fallback;
    double val = 0.0;
    if (cField.get_double().get(val) == simdjson::SUCCESS && std::isfinite(val)) {
        return static_cast<float>(val);
    }
    return fallback;
}

[[nodiscard]] bool ReadWidgetVisible(simdjson::ondemand::object root,
                                     std::string_view widgetKey,
                                     bool fallback) {
    auto wField = root.find_field_unordered(widgetKey);
    if (wField.error()) return fallback;
    simdjson::ondemand::object wObj;
    if (wField.get_object().get(wObj) != simdjson::SUCCESS) return fallback;
    auto vField = wObj.find_field_unordered("visible");
    if (vField.error()) return fallback;
    bool val = fallback;
    if (vField.get_bool().get(val) == simdjson::SUCCESS) {
        return val;
    }
    return fallback;
}

} // namespace

void HudLayoutConfig::ClampPoint(NormalizedPoint& pt) noexcept {
    pt.x = std::clamp(std::isfinite(pt.x) ? pt.x : 0.5f, 0.03f, 0.97f);
    pt.y = std::clamp(std::isfinite(pt.y) ? pt.y : 0.5f, 0.02f, 0.96f);
}

void HudLayoutConfig::ClampAll() noexcept {
    ClampPoint(deltaBar);
    ClampPoint(pedals);
    ClampPoint(coachingToast);
    ClampPoint(pttIndicator);
}

void HudLayoutConfig::ResetDefaults() noexcept {
    *this = HudLayoutConfig{};
}

Result<HudLayoutConfig> LoadHudLayoutFile(const std::filesystem::path& filePath) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open()) {
        return ErrorCode::NotFound;
    }

    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string content = ss.str();
    if (content.empty()) {
        return ErrorCode::ParseError;
    }

    try {
        simdjson::ondemand::parser parser;
        const simdjson::padded_string padded(content);
        auto doc = parser.iterate(padded);
        simdjson::ondemand::object root;
        if (doc.get_object().get(root) != simdjson::SUCCESS) {
            return ErrorCode::ParseError;
        }

        HudLayoutConfig cfg{};
        cfg.deltaBar.x = ReadPointCoord(root, "delta_bar", "x", cfg.deltaBar.x);
        cfg.deltaBar.y = ReadPointCoord(root, "delta_bar", "y", cfg.deltaBar.y);
        cfg.showDeltaBar = ReadWidgetVisible(root, "delta_bar", cfg.showDeltaBar);
        cfg.pedals.x = ReadPointCoord(root, "pedals", "x", cfg.pedals.x);
        cfg.pedals.y = ReadPointCoord(root, "pedals", "y", cfg.pedals.y);
        cfg.showPedals = ReadWidgetVisible(root, "pedals", cfg.showPedals);
        cfg.coachingToast.x = ReadPointCoord(root, "coaching_toast", "x", cfg.coachingToast.x);
        cfg.coachingToast.y = ReadPointCoord(root, "coaching_toast", "y", cfg.coachingToast.y);
        cfg.showCoachingToast = ReadWidgetVisible(root, "coaching_toast", cfg.showCoachingToast);
        cfg.pttIndicator.x = ReadPointCoord(root, "ptt_indicator", "x", cfg.pttIndicator.x);
        cfg.pttIndicator.y = ReadPointCoord(root, "ptt_indicator", "y", cfg.pttIndicator.y);
        cfg.showPttIndicator = ReadWidgetVisible(root, "ptt_indicator", cfg.showPttIndicator);
        cfg.ClampAll();
        return cfg;
    } catch (...) {
        return ErrorCode::ParseError;
    }
}

Result<void> SaveHudLayoutFile(const std::filesystem::path& filePath,
                               const HudLayoutConfig& config) {
    if (filePath.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(filePath.parent_path(), ec);
    }

    HudLayoutConfig clamped = config;
    clamped.ClampAll();

    char buf[768];
    std::snprintf(
        buf,
        sizeof(buf),
        "{\n"
        "  \"version\": 2,\n"
        "  \"delta_bar\": { \"x\": %.6f, \"y\": %.6f, \"visible\": %s },\n"
        "  \"pedals\": { \"x\": %.6f, \"y\": %.6f, \"visible\": %s },\n"
        "  \"coaching_toast\": { \"x\": %.6f, \"y\": %.6f, \"visible\": %s },\n"
        "  \"ptt_indicator\": { \"x\": %.6f, \"y\": %.6f, \"visible\": %s }\n"
        "}\n",
        clamped.deltaBar.x, clamped.deltaBar.y, clamped.showDeltaBar ? "true" : "false",
        clamped.pedals.x, clamped.pedals.y, clamped.showPedals ? "true" : "false",
        clamped.coachingToast.x, clamped.coachingToast.y, clamped.showCoachingToast ? "true" : "false",
        clamped.pttIndicator.x, clamped.pttIndicator.y, clamped.showPttIndicator ? "true" : "false");

    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return ErrorCode::IoError;
    }
    out << buf;
    if (!out) {
        return ErrorCode::IoError;
    }
    return Result<void>::Ok();
}

} // namespace rb::ui
