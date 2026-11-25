#include "cars/car_registry.hpp"
#include "cars/generic_car/generic_profile.hpp"
#include "cars/toyota_gr86/gr86_profile.hpp"

#include <algorithm>
#include <cctype>
#include <string>

namespace rb {
namespace {

[[nodiscard]] std::string ToLowerAscii(std::string_view sv) {
  std::string s(sv);
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return s;
}

} // namespace

const std::vector<const ICarModule*>& CarRegistry::AllModules() noexcept {
  // Register every dedicated car folder under src/cars/<car_key>/ here.
  static const std::vector<const ICarModule*> kModules = {
      &cars::toyota_gr86::GetToyotaGr86Module(),
  };
  return kModules;
}

const ICarModule& CarRegistry::DefaultModule() noexcept {
  return cars::toyota_gr86::GetToyotaGr86Module();
}

const ICarModule& CarRegistry::ResolveByCarId(CarId id) noexcept {
  if (id == CarId::Generic) {
    return cars::generic_car::GetGenericCarModule();
  }
  for (const ICarModule* mod : AllModules()) {
    if (mod != nullptr && mod->Spec().id == id) {
      return *mod;
    }
  }
  return DefaultModule();
}

const ICarModule& CarRegistry::ResolveByCarKey(std::string_view carKey) noexcept {
  const std::string keyLower = ToLowerAscii(carKey);
  if (keyLower.empty()) {
    return DefaultModule();
  }
  if (keyLower == "generic") {
    return cars::generic_car::GetGenericCarModule();
  }
  for (const ICarModule* mod : AllModules()) {
    if (mod != nullptr && ToLowerAscii(mod->Spec().carKey) == keyLower) {
      return *mod;
    }
  }
  return cars::generic_car::GetGenericCarModule();
}

const ICarModule& CarRegistry::DetectFromMetadata(
    std::string_view carPath,
    std::string_view carScreenName) noexcept {
  if (carPath.empty() && carScreenName.empty()) {
    return DefaultModule();
  }
  for (const ICarModule* mod : AllModules()) {
    if (mod != nullptr && mod->MatchesCarMetadata(carPath, carScreenName)) {
      return *mod;
    }
  }
  return cars::generic_car::GetGenericCarModule();
}

} // namespace rb
