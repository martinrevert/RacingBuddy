#include "core/i18n.hpp"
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
    REQUIRE(defaults.geminiModel == "gemini-3.5-flash-lite");
}

TEST_CASE("UnitSystem converts Metric (kPa/C/kmh/mm/Nmm/L) and Imperial (psi/F/mph/in/lbsin/gal)", "[settings][units]") {
    REQUIRE(rb::FormatPressureValue(30.0f, rb::UnitSystem::Metric) == "207 kPa");
    REQUIRE(rb::FormatPressureValue(30.0f, rb::UnitSystem::Imperial) == "30.0 psi");
    REQUIRE(rb::TempCToDisplay(25.0f, rb::UnitSystem::Metric) == Catch::Approx(25.0f));
    REQUIRE(rb::TempCToDisplay(25.0f, rb::UnitSystem::Imperial) == Catch::Approx(77.0f));
    REQUIRE(rb::FormatLengthFineValue(25.4f, rb::UnitSystem::Imperial) == "1.00 in");
    REQUIRE(rb::FormatSpringValue(43.8f, rb::UnitSystem::Metric) == "43.8 N/mm");
    REQUIRE(rb::FormatSpringValue(43.8f, rb::UnitSystem::Imperial) == "250 lbs/in");
    REQUIRE(rb::FormatLapTimeMmSsMs(96.234f) == "01:36.234");
    REQUIRE(rb::FormatLapTimeMmSsMs(59.9999f) == "01:00.000");
    REQUIRE(rb::FormatLapTimeMmSsMs(125.005f) == "02:05.005");
    REQUIRE(rb::FormatLapTimeMmSsMs(0.0f) == "--:--.---");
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
    cfg.aiProviderIndex = 1;
    cfg.ollamaModel = "llama3.1:8b";
    cfg.ollamaEndpoint = "http://127.0.0.1:11434/api/chat";
    cfg.ollamaTimeoutSec = 90;
    cfg.geminiApiKey = "AIzaSyTestKey123456";
    cfg.geminiModel = "gemini-2.5-pro";
    cfg.geminiTimeoutSec = 45;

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
    REQUIRE(loaded.aiProviderIndex == 1);
    REQUIRE(loaded.ollamaModel == "llama3.1:8b");
    REQUIRE(loaded.ollamaTimeoutSec == 90);
    REQUIRE(loaded.geminiApiKey == "AIzaSyTestKey123456");
    REQUIRE(loaded.geminiModel == "gemini-2.5-pro");
    REQUIRE(loaded.geminiTimeoutSec == 45);
}

TEST_CASE("InputManager correctly classifies modifier virtual keys", "[settings][input]") {
    REQUIRE(rb::InputManager::IsModifierKeyVk(0x10)); // VK_SHIFT
    REQUIRE(rb::InputManager::IsModifierKeyVk(0x11)); // VK_CONTROL
    REQUIRE(rb::InputManager::IsModifierKeyVk(0x12)); // VK_MENU (Alt)
    REQUIRE_FALSE(rb::InputManager::IsModifierKeyVk('H'));
}

TEST_CASE("AppSettings persists Spanish/English language selection and localizes binding labels", "[settings][i18n]") {
    REQUIRE(rb::ParseAppLanguage("en") == rb::AppLanguage::English);
    REQUIRE(rb::ParseAppLanguage("English") == rb::AppLanguage::English);
    REQUIRE(rb::ParseAppLanguage("es") == rb::AppLanguage::Spanish);
    REQUIRE(std::string(rb::FormatAppLanguageCode(rb::AppLanguage::English)) == "en");
    REQUIRE(std::string(rb::FormatAppLanguageCode(rb::AppLanguage::Spanish)) == "es");

    rb::InputBinding empty{};
    REQUIRE(rb::FormatBindingLabel(empty, rb::AppLanguage::Spanish) == "Sin asignar");
    REQUIRE(rb::FormatBindingLabel(empty, rb::AppLanguage::English) == "Unbound");

    rb::InputBinding wheelBtn{};
    wheelBtn.kind = rb::InputDeviceKind::GamepadJoystick;
    wheelBtn.deviceName = "Simagic GT Neo";
    wheelBtn.buttonIndex = 6;
    REQUIRE(rb::FormatBindingLabel(wheelBtn, rb::AppLanguage::Spanish) == "Simagic GT Neo [Boton 7]");
    REQUIRE(rb::FormatBindingLabel(wheelBtn, rb::AppLanguage::English) == "Simagic GT Neo [Button 7]");

    const auto cfgPath = std::filesystem::temp_directory_path() / "rb_test_settings_i18n.json";
    std::error_code ec;
    std::filesystem::remove(cfgPath, ec);

    rb::AppSettings cfg{};
    cfg.language = rb::AppLanguage::English;
    REQUIRE(rb::SaveAppSettingsFile(cfgPath, cfg).has_value());

    const auto loadedRes = rb::LoadAppSettingsFile(cfgPath);
    REQUIRE(loadedRes.has_value());
    REQUIRE(loadedRes.value().language == rb::AppLanguage::English);

    std::filesystem::remove(cfgPath, ec);
}
