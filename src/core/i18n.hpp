#pragma once

#include <atomic>
#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>

namespace rb {

enum class AppLanguage : uint8_t {
    Spanish = 0,
    English = 1
};

inline namespace i18n_detail {
inline std::atomic<AppLanguage>& ActiveLanguageStorage() noexcept {
    static std::atomic<AppLanguage> s_lang{AppLanguage::Spanish};
    return s_lang;
}
} // namespace i18n_detail

[[nodiscard]] inline AppLanguage GetActiveLanguage() noexcept {
    return i18n_detail::ActiveLanguageStorage().load(std::memory_order_relaxed);
}

inline void SetActiveLanguage(AppLanguage lang) noexcept {
    i18n_detail::ActiveLanguageStorage().store(lang, std::memory_order_relaxed);
}

[[nodiscard]] inline AppLanguage ParseAppLanguage(std::string_view text,
                                                  AppLanguage fallback = AppLanguage::Spanish) noexcept {
    std::string lower;
    lower.reserve(text.size());
    for (unsigned char c : text) {
        lower.push_back(static_cast<char>(std::tolower(c)));
    }
    if (lower == "en" || lower == "en-us" || lower == "en_us" || lower == "en-gb" ||
        lower == "english" || lower == "ingles") {
        return AppLanguage::English;
    }
    if (lower == "es" || lower == "es-es" || lower == "es_es" || lower == "es-419" ||
        lower == "spanish" || lower == "espanol") {
        return AppLanguage::Spanish;
    }
    return fallback;
}

[[nodiscard]] constexpr const char* FormatAppLanguageCode(AppLanguage lang) noexcept {
    return (lang == AppLanguage::English) ? "en" : "es";
}

[[nodiscard]] constexpr const char* WhisperLanguageFlagValue(AppLanguage lang) noexcept {
    return (lang == AppLanguage::English) ? "en" : "es";
}

[[nodiscard]] constexpr bool IsEnglish(AppLanguage lang) noexcept {
    return lang == AppLanguage::English;
}

[[nodiscard]] inline bool IsEnglishActive() noexcept {
    return GetActiveLanguage() == AppLanguage::English;
}

[[nodiscard]] constexpr const char* Tr(AppLanguage lang,
                                       const char* esText,
                                       const char* enText) noexcept {
    return (lang == AppLanguage::English) ? enText : esText;
}

[[nodiscard]] inline const char* Tr(const char* esText, const char* enText) noexcept {
    return (GetActiveLanguage() == AppLanguage::English) ? enText : esText;
}

} // namespace rb
