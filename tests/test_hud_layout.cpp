#include "ui/hud_layout.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>

TEST_CASE("HudLayoutConfig persists overlay coordinates across sessions and clamps bounds", "[hud][layout]") {
    const auto layoutPath = std::filesystem::temp_directory_path() / "rb_hud_layout_test" / "hud_layout.json";
    std::error_code ec;
    std::filesystem::remove_all(layoutPath.parent_path(), ec);

    rb::ui::HudLayoutConfig cfg{};
    cfg.deltaBar = {0.25f, 0.12f};
    cfg.pedals = {0.78f, 0.65f};
    cfg.coachingToast = {0.52f, 0.31f};
    cfg.pttIndicator = {-0.50f, 1.50f}; // Out of bounds -> should clamp cleanly
    cfg.showDeltaBar = false;
    cfg.showPedals = true;
    cfg.showCoachingToast = false;
    cfg.showPttIndicator = true;

    REQUIRE(rb::ui::SaveHudLayoutFile(layoutPath, cfg).has_value());

    const auto loadedRes = rb::ui::LoadHudLayoutFile(layoutPath);
    std::filesystem::remove_all(layoutPath.parent_path(), ec);

    REQUIRE(loadedRes.has_value());
    const auto& loaded = loadedRes.value();

    REQUIRE(loaded.deltaBar.x == Catch::Approx(0.25f));
    REQUIRE(loaded.deltaBar.y == Catch::Approx(0.12f));
    REQUIRE(loaded.pedals.x == Catch::Approx(0.78f));
    REQUIRE(loaded.pedals.y == Catch::Approx(0.65f));
    REQUIRE(loaded.coachingToast.x == Catch::Approx(0.52f));
    REQUIRE(loaded.coachingToast.y == Catch::Approx(0.31f));
    REQUIRE(loaded.pttIndicator.x == Catch::Approx(0.03f));
    REQUIRE(loaded.pttIndicator.y == Catch::Approx(0.96f));
    REQUIRE_FALSE(loaded.showDeltaBar);
    REQUIRE(loaded.showPedals);
    REQUIRE_FALSE(loaded.showCoachingToast);
    REQUIRE(loaded.showPttIndicator);

    auto resetCfg = loaded;
    resetCfg.ResetDefaults();
    REQUIRE(resetCfg.showDeltaBar);
    REQUIRE(resetCfg.showPedals);
    REQUIRE(resetCfg.showCoachingToast);
    REQUIRE(resetCfg.showPttIndicator);
}
