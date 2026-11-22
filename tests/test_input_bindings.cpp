#include "core/input_bindings.hpp"
#include "core/input_manager.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>

TEST_CASE("Default AppSettings leave all shortcuts unbound so user assigns them", "[settings][input]") {
    rb::AppSettings defaults{};
    REQUIRE(defaults.toggleHudBinding.kind == rb::InputDeviceKind::Unbound);
    REQUIRE(defaults.toggleHudEditBinding.kind == rb::InputDeviceKind::Unbound);
    REQUIRE(defaults.pushToTalkBinding.kind == rb::InputDeviceKind::Unbound);
    REQUIRE_FALSE(defaults.toggleHudBinding.IsBound());
    REQUIRE_FALSE(defaults.toggleHudEditBinding.IsBound());
    REQUIRE_FALSE(defaults.pushToTalkBinding.IsBound());
    REQUIRE(rb::FormatBindingLabel(defaults.toggleHudBinding) == "Sin asignar");
    REQUIRE(rb::FormatBindingLabel(defaults.toggleHudEditBinding) == "Sin asignar");
    REQUIRE(rb::FormatBindingLabel(defaults.pushToTalkBinding) == "Sin asignar");

    defaults.toggleHudBinding.kind = rb::InputDeviceKind::Keyboard;
    defaults.toggleHudBinding.virtualKey = 'J';
    defaults.ResetShortcutDefaults();
    REQUIRE_FALSE(defaults.toggleHudBinding.IsBound());
    REQUIRE_FALSE(defaults.startInHudMode);
    REQUIRE(defaults.unitSystem == rb::UnitSystem::Metric);
}

TEST_CASE("UnitSystem converts Metric (kPa/C/kmh/mm/Nmm/L) and Imperial (psi/F/mph/in/lbsin/gal)", "[settings][units]") {
    REQUIRE(rb::FormatPressureValue(30.0f, rb::UnitSystem::Metric) == "207 kPa");
    REQUIRE(rb::FormatPressureValue(30.0f, rb::UnitSystem::Imperial) == "30.0 psi");
    REQUIRE(rb::TempCToDisplay(25.0f, rb::UnitSystem::Metric) == Catch::Approx(25.0f));
    REQUIRE(rb::TempCToDisplay(25.0f, rb::UnitSystem::Imperial) == Catch::Approx(77.0f));
    REQUIRE(rb::FormatLengthFineValue(25.4f, rb::UnitSystem::Imperial) == "1.00 in");
    REQUIRE(rb::FormatSpringValue(43.8f, rb::UnitSystem::Metric) == "43.8 N/mm");
    REQUIRE(rb::FormatSpringValue(43.8f, rb::UnitSystem::Imperial) == "250 lbs/in");
}

TEST_CASE("AppSettings persists keyboard and steering wheel/joystick bindings to JSON", "[settings][input]") {
    const auto cfgPath = std::filesystem::temp_directory_path() / "rb_settings_test" / "settings.json";
    std::error_code ec;
    std::filesystem::remove_all(cfgPath.parent_path(), ec);

    rb::AppSettings cfg{};
    cfg.startInHudMode = true;
    cfg.unitSystem = rb::UnitSystem::Imperial;
    cfg.toggleHudBinding = rb::InputBinding{rb::InputDeviceKind::Keyboard, 'G', true, false, false, "", "", -1};
    cfg.toggleHudEditBinding = rb::InputBinding{
        rb::InputDeviceKind::GamepadJoystick, 0, false, false, false,
        "12345678-1234-1234-1234-1234567890ab", "Simagic GT Neo", 6};
    cfg.pushToTalkBinding = rb::InputBinding{
        rb::InputDeviceKind::GamepadJoystick, 0, false, false, false,
        "abcdef01-1234-1234-1234-1234567890ab", "Moza R9 Wheel", 11};
    cfg.audioDuckingEnabled = false;
    cfg.audioDuckingAttenuation = 0.30f;
    cfg.preferPiperTts = true;

    REQUIRE(rb::SaveAppSettingsFile(cfgPath, cfg).has_value());

    const auto loadedRes = rb::LoadAppSettingsFile(cfgPath);
    std::filesystem::remove_all(cfgPath.parent_path(), ec);

    REQUIRE(loadedRes.has_value());
    const auto& loaded = loadedRes.value();

    REQUIRE(loaded.toggleHudBinding.kind == rb::InputDeviceKind::Keyboard);
    REQUIRE(loaded.toggleHudBinding.ctrl);
    REQUIRE(loaded.toggleHudBinding.virtualKey == 'G');
    REQUIRE(rb::FormatBindingLabel(loaded.toggleHudBinding) == "Ctrl+G");

    REQUIRE(loaded.toggleHudEditBinding.kind == rb::InputDeviceKind::GamepadJoystick);
    REQUIRE(loaded.toggleHudEditBinding.deviceName == "Simagic GT Neo");
    REQUIRE(loaded.toggleHudEditBinding.buttonIndex == 6);
    REQUIRE(rb::FormatBindingLabel(loaded.toggleHudEditBinding) == "Simagic GT Neo [Boton 7]");

    REQUIRE(loaded.pushToTalkBinding.kind == rb::InputDeviceKind::GamepadJoystick);
    REQUIRE(loaded.pushToTalkBinding.buttonIndex == 11);
    REQUIRE(rb::FormatBindingLabel(loaded.pushToTalkBinding) == "Moza R9 Wheel [Boton 12]");

    REQUIRE(loaded.startInHudMode);
    REQUIRE(loaded.unitSystem == rb::UnitSystem::Imperial);
    REQUIRE_FALSE(loaded.audioDuckingEnabled);
    REQUIRE(loaded.audioDuckingAttenuation == Catch::Approx(0.30f));
    REQUIRE(loaded.preferPiperTts);
}

TEST_CASE("InputManager correctly classifies modifier virtual keys", "[settings][input]") {
    REQUIRE(rb::InputManager::IsModifierKeyVk(0x10)); // VK_SHIFT
    REQUIRE(rb::InputManager::IsModifierKeyVk(0x11)); // VK_CONTROL
    REQUIRE(rb::InputManager::IsModifierKeyVk(0x12)); // VK_MENU (Alt)
    REQUIRE_FALSE(rb::InputManager::IsModifierKeyVk('H'));
}
