#pragma once

#include "cars/car_profile.hpp"

#include <string_view>
#include <vector>

namespace rb {

// Central registry of all modular car plugins under src/cars/.
class CarRegistry {
public:
  // Returns all registered car modules (excluding the fallback Generic module unless requested).
  [[nodiscard]] static const std::vector<const ICarModule*>& AllModules() noexcept;

  // Returns the default car module (Toyota GR86 Cup).
  [[nodiscard]] static const ICarModule& DefaultModule() noexcept;

  // Resolves a module by CarId (falls back to DefaultModule if Unknown, GenericModule if Generic).
  [[nodiscard]] static const ICarModule& ResolveByCarId(CarId id) noexcept;

  // Resolves a module by persistent car_key string (e.g., "toyota_gr86", "generic").
  [[nodiscard]] static const ICarModule& ResolveByCarKey(std::string_view carKey) noexcept;

  // Auto-detects the active car module from iRacing SessionInfo CarPath / CarScreenName.
  // Returns GenericModule for unrecognized non-empty car metadata, or DefaultModule if both are empty.
  [[nodiscard]] static const ICarModule& DetectFromMetadata(
      std::string_view carPath,
      std::string_view carScreenName) noexcept;
};

} // namespace rb
