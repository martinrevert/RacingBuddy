#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "ai/setup_guardrail.hpp"
#include "analysis/math_channels.hpp"
#include "analysis/setup_diagnostics.hpp"
#include "cars/car_registry.hpp"
#include "core/session_info_parser.hpp"
#include "db/storage_repository.hpp"

#include <filesystem>

TEST_CASE("CarRegistry modularly resolves Toyota GR86 and falls back to Generic for unprofiled cars",
          "[multicar][cars]") {
  const auto &gr86Mod = rb::CarRegistry::DetectFromMetadata("gr86", "Toyota GR86");
  REQUIRE(gr86Mod.Spec().id == rb::CarId::ToyotaGr86);
  REQUIRE(gr86Mod.Spec().carKey == "toyota_gr86");
  REQUIRE_FALSE(gr86Mod.Spec().hasAdjustableBrakeBias);
  REQUIRE(gr86Mod.Spec().wheelbaseMeters == Catch::Approx(2.575f));

  const auto &otherMod =
      rb::CarRegistry::DetectFromMetadata("audi90gto", "Audi 90 GTO");
  REQUIRE(otherMod.Spec().id == rb::CarId::Generic);
  REQUIRE(otherMod.Spec().carKey == "generic");
  REQUIRE(otherMod.Spec().hasAdjustableBrakeBias);
  REQUIRE(otherMod.Spec().hasAdjustableDifferentials);

  // Empty metadata falls back to default (Toyota GR86)
  REQUIRE(rb::CarRegistry::DetectFromMetadata("", "").Spec().id ==
          rb::CarId::ToyotaGr86);
  REQUIRE(rb::CarRegistry::ResolveByCarKey("toyota_gr86").Spec().id ==
          rb::CarId::ToyotaGr86);
  REQUIRE(rb::CarRegistry::ResolveByCarKey("generic").Spec().id ==
          rb::CarId::Generic);
}

TEST_CASE("AI guardrail and SessionInfo parser enforce per-car rules cleanly",
          "[multicar][guardrail]") {
  rb::SetupChangeProposal brakeBiasProp{"Brake Bias", "55.0%", "54.0%", "",
                                        "Shift bias rear for turn-in"};
  // GR86 module MUST reject Brake Bias changes
  REQUIRE_FALSE(
      rb::ai::ValidateAiProposalItem(brakeBiasProp, rb::CarId::ToyotaGr86)
          .has_value());
  // Generic car module allows non-GR86 parameters like Brake Bias
  REQUIRE(rb::ai::ValidateAiProposalItem(brakeBiasProp, rb::CarId::Generic)
              .has_value());

  // SessionInfo parser detects a non-GR86 car and does NOT lock brake bias to 50%
  const std::string otherCarYaml = R"YAML(
WeekendInfo:
  TrackID: 191
  TrackDisplayName: Watkins Glen
  TrackLength: 5.47 km
DriverInfo:
  DriverCarIdx: 0
  Drivers:
    - CarIdx: 0
      CarPath: audi90gto
      CarScreenName: Audi 90 GTO
CarSetup:
  Chassis:
    Front:
      ToeIn: -1.0 mm
)YAML";
  auto parsed = rb::ParseSessionInfoYaml(otherCarYaml);
  REQUIRE(parsed.has_value());
  REQUIRE(parsed.value().carId == rb::CarId::Generic);
  REQUIRE(parsed.value().carKey == "generic");
  REQUIRE_FALSE(parsed.value().isToyotaGr86);
}

TEST_CASE("StorageRepository isolates ghosts and tire calibrations by (track_id, car_key)",
          "[multicar][storage]") {
  const auto dbPath =
      std::filesystem::temp_directory_path() / "rb_test_multicar_isolation.db";
  std::error_code ec;
  std::filesystem::remove(dbPath, ec);
  std::filesystem::remove(dbPath.string() + "-wal", ec);
  std::filesystem::remove(dbPath.string() + "-shm", ec);

  rb::StorageRepository repo;
  REQUIRE(repo.Initialize(dbPath).has_value());

  rb::TrackInfo track{191, "Watkins Glen", "Boot", 5470.0f, 26.0f, 20.0f};
  REQUIRE(repo.UpsertTrack(track).has_value());

  auto makeGhost = [](float lapTimeSec) {
    std::vector<rb::GhostSample> samples;
    for (int i = 0; i <= 100; ++i) {
      rb::GhostSample s{};
      s.lapDistPct = static_cast<float>(i) / 100.0f;
      s.lapDistMeters = s.lapDistPct * 5470.0f;
      s.elapsedTimeSec = s.lapDistPct * lapTimeSec;
      s.speedMs = 5470.0f / lapTimeSec;
      samples.push_back(s);
    }
    return samples;
  };

  // Save a 124.0s GR86 ghost and a 105.0s Audi 90 GTO ghost on the SAME track_id
  REQUIRE(repo.SaveGhostLap(191, 124.0f, true, makeGhost(124.0f), "toyota_gr86")
              .has_value());
  REQUIRE(repo.SaveGhostLap(191, 105.0f, true, makeGhost(105.0f), "audi_90_gto")
              .has_value());

  auto gr86Best = repo.LoadBestGhostForTrack(191, "toyota_gr86");
  auto audiBest = repo.LoadBestGhostForTrack(191, "audi_90_gto");
  REQUIRE(gr86Best.has_value());
  REQUIRE(gr86Best.value().has_value());
  REQUIRE(gr86Best.value()->lapTimeSeconds == Catch::Approx(124.0f));

  REQUIRE(audiBest.has_value());
  REQUIRE(audiBest.value().has_value());
  REQUIRE(audiBest.value()->lapTimeSeconds == Catch::Approx(105.0f));

  // Save separate tire calibrations per car_key on the same track_id
  rb::TireCalibrationProfile gr86Cal{};
  gr86Cal.carKey = "toyota_gr86";
  gr86Cal.trackId = 191;
  gr86Cal.targetHotPsiFront = 27.5f;
  gr86Cal.targetHotPsiRear = 26.5f;
  REQUIRE(repo.SaveTireCalibration(gr86Cal).has_value());

  rb::TireCalibrationProfile audiCal{};
  audiCal.carKey = "audi_90_gto";
  audiCal.trackId = 191;
  audiCal.targetHotPsiFront = 24.0f;
  audiCal.targetHotPsiRear = 23.5f;
  REQUIRE(repo.SaveTireCalibration(audiCal).has_value());

  auto loadedGr86Cal = repo.LoadTireCalibration(191, "toyota_gr86");
  auto loadedAudiCal = repo.LoadTireCalibration(191, "audi_90_gto");
  REQUIRE(loadedGr86Cal.has_value());
  REQUIRE(loadedGr86Cal.value().has_value());
  REQUIRE(loadedGr86Cal.value()->targetHotPsiFront == Catch::Approx(27.5f));
  REQUIRE(loadedAudiCal.has_value());
  REQUIRE(loadedAudiCal.value().has_value());
  REQUIRE(loadedAudiCal.value()->targetHotPsiFront == Catch::Approx(24.0f));

  repo.Close();
  std::filesystem::remove(dbPath, ec);
  std::filesystem::remove(dbPath.string() + "-wal", ec);
  std::filesystem::remove(dbPath.string() + "-shm", ec);
}
