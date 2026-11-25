#include "ui/telemetry_views.hpp"
#include "analysis/telemetry_interpreter.hpp"
#include "core/i18n.hpp"
#include "ui/help_widget.hpp"

#include <imgui.h>
#include <implot.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace rb::ui {
namespace {

constexpr float kTwoPi = 6.28318530718f;

void RenderGlossaryHelpButton(const char *glossaryKey) {
  RenderSectionHelpButton(glossaryKey, true);
}

} // namespace

void DecimateMinMax(const std::vector<float> &srcX,
                    const std::vector<float> &srcY, std::size_t maxBuckets,
                    std::vector<float> &outX, std::vector<float> &outY) {
  const std::size_t n = std::min(srcX.size(), srcY.size());
  if (n == 0 || maxBuckets == 0) {
    outX.clear();
    outY.clear();
    return;
  }

  if (n <= maxBuckets * 2) {
    outX.assign(srcX.begin(), srcX.begin() + static_cast<std::ptrdiff_t>(n));
    outY.assign(srcY.begin(), srcY.begin() + static_cast<std::ptrdiff_t>(n));
    return;
  }

  outX.clear();
  outY.clear();
  if (outX.capacity() < maxBuckets * 2) {
    outX.reserve(maxBuckets * 2);
    outY.reserve(maxBuckets * 2);
  }

  const double bucketSize =
      static_cast<double>(n) / static_cast<double>(maxBuckets);
  for (std::size_t b = 0; b < maxBuckets; ++b) {
    const std::size_t start =
        static_cast<std::size_t>(static_cast<double>(b) * bucketSize);
    const std::size_t end = std::min(
        n, static_cast<std::size_t>(static_cast<double>(b + 1) * bucketSize));
    if (start >= end)
      continue;

    std::size_t minIdx = start;
    std::size_t maxIdx = start;
    float minVal = srcY[start];
    float maxVal = srcY[start];

    for (std::size_t i = start + 1; i < end; ++i) {
      const float y = srcY[i];
      if (y < minVal) {
        minVal = y;
        minIdx = i;
      }
      if (y > maxVal) {
        maxVal = y;
        maxIdx = i;
      }
    }

    if (minIdx == maxIdx) {
      outX.push_back(srcX[minIdx]);
      outY.push_back(srcY[minIdx]);
    } else if (minIdx < maxIdx) {
      outX.push_back(srcX[minIdx]);
      outY.push_back(srcY[minIdx]);
      outX.push_back(srcX[maxIdx]);
      outY.push_back(srcY[maxIdx]);
    } else {
      outX.push_back(srcX[maxIdx]);
      outY.push_back(srcY[maxIdx]);
      outX.push_back(srcX[minIdx]);
      outY.push_back(srcY[minIdx]);
    }
  }
}

void TelemetryWorkbenchView::SetLapData(const LapTelemetryData *lap,
                                        const MathChannelsData *math,
                                        const GhostManager *ghost) {
  lap_ = lap;
  math_ = math;
  ghost_ = ghost;
  lastLapPtr_ = nullptr; // Force buffer rebuild outside Render steady state
  if (lap_ && !lap_->empty()) {
    const float totalMeters = lap_->trackLengthMeters > 1.0f
                                  ? lap_->trackLengthMeters
                                  : lap_->lapDistMeters.back();
    xMin_ = 0.0;
    xMax_ = static_cast<double>(DistMetersToDisplay(totalMeters, unitSystem_));
    cursorDistM_ = -1.0;
    pendingAxisReset_ = true;
  }
}

void TelemetryWorkbenchView::SetUnitSystem(UnitSystem unitSystem) noexcept {
  if (unitSystem_ == unitSystem)
    return;
  unitSystem_ = unitSystem;
  lastLapPtr_ = nullptr;
  ResetZoom();
}

void TelemetryWorkbenchView::FocusDistanceRange(float startMeters,
                                                float endMeters,
                                                float cursorMeters) noexcept {
  xMin_ = std::max(
      0.0, static_cast<double>(DistMetersToDisplay(startMeters, unitSystem_)));
  xMax_ = std::max(xMin_ + 50.0, static_cast<double>(DistMetersToDisplay(
                                     endMeters, unitSystem_)));
  cursorDistM_ = static_cast<double>(cursorMeters);
  pendingAxisFocus_ = true;
}

void TelemetryWorkbenchView::ResetZoom() noexcept {
  if (!lap_ || lap_->empty())
    return;
  const float totalMeters = lap_->trackLengthMeters > 1.0f
                                ? lap_->trackLengthMeters
                                : lap_->lapDistMeters.back();
  xMin_ = 0.0;
  xMax_ = static_cast<double>(DistMetersToDisplay(totalMeters, unitSystem_));
  pendingAxisReset_ = true;
}

void TelemetryWorkbenchView::RebuildPreallocatedBuffers(
    std::size_t maxBuckets) {
  if (!lap_ || lap_->empty())
    return;

  const std::size_t n = lap_->size();
  const bool hasGhost = (ghost_ != nullptr && ghost_->HasActiveGhost());
  const float ghostTime = hasGhost ? ghost_->ActiveLapTimeSeconds() : -1.0f;

  if (lastLapPtr_ == lap_ && lastSampleCount_ == n &&
        lastBucketTarget_ == maxBuckets && lastBuiltUnitSystem_ == unitSystem_ &&
        std::fabs(lastGhostLapTime_ - ghostTime) < 1e-4f) {
          return; // Zero work & zero allocations on steady frames
        }

        lastLapPtr_ = lap_;
        lastSampleCount_ = n;
        lastBucketTarget_ = maxBuckets;
        lastBuiltUnitSystem_ = unitSystem_;
        lastGhostLapTime_ = ghostTime;

        rawDelta_.resize(n);
        rawGhostSpeed_.resize(n);
        rawAbsScaled_.resize(n);

        for (std::size_t i = 0; i < n; ++i) {
          rawAbsScaled_[i] = lap_->absActive[i] * 100.0f;
          if (hasGhost) {
            const float t = (i < lap_->sampleTimeSec.size())
                                ? lap_->sampleTimeSec[i]
                                : 0.0f;
            rawDelta_[i] =
                ghost_->ComputeTimeDeltaSeconds(lap_->lapDistPct[i], t);
            const auto gs = ghost_->SampleAtLapDistPct(lap_->lapDistPct[i]);
            rawGhostSpeed_[i] = SpeedKmhToDisplay(
                gs.has_value() ? (gs->speedMs * 3.6f) : lap_->speedKmh[i],
                unitSystem_);
          } else {
            rawDelta_[i] = 0.0f;
            rawGhostSpeed_[i] =
                SpeedKmhToDisplay(lap_->speedKmh[i], unitSystem_);
          }
        }

        DecimateMinMax(lap_->lapDistMeters, lap_->speedKmh, maxBuckets,
                       decDist_, decSpeed_);
        DecimateMinMax(lap_->lapDistMeters, rawDelta_, maxBuckets, decDeltaX_,
                       decDelta_);
        DecimateMinMax(lap_->lapDistMeters, rawGhostSpeed_, maxBuckets,
                       decGhostX_, decGhostSpeed_);
        DecimateMinMax(lap_->lapDistMeters, lap_->throttlePct, maxBuckets,
                       decPedalX_, decThrottle_);
        DecimateMinMax(lap_->lapDistMeters, lap_->brakePct, maxBuckets,
                       decBrakeX_, decBrake_);
        DecimateMinMax(lap_->lapDistMeters, rawAbsScaled_, maxBuckets, decAbsX_,
                       decAbs_);
        DecimateMinMax(lap_->lapDistMeters, lap_->steerAngleDeg, maxBuckets,
                       decSteerX_, decSteer_);
        DecimateMinMax(lap_->lapDistMeters, lap_->yawRateRadS, maxBuckets,
                       decYawX_, decYaw_);

        if (math_ && math_->tcCutPct.size() == n) {
          DecimateMinMax(lap_->lapDistMeters, math_->tcCutPct, maxBuckets,
                         decTcCutX_, decTcCut_);
        } else {
          decTcCutX_.clear();
          decTcCut_.clear();
        }
        if (lap_->rpm.size() == n) {
          DecimateMinMax(lap_->lapDistMeters, lap_->rpm, maxBuckets, decRpmX_,
                         decRpm_);
        } else {
          decRpmX_.clear();
          decRpm_.clear();
        }
        if (lap_->hasShiftIndicatorData && lap_->shiftIndicatorPct.size() == n) {
          DecimateMinMax(lap_->lapDistMeters, lap_->shiftIndicatorPct,
                         maxBuckets, decShiftIndX_, decShiftInd_);
        } else {
          decShiftIndX_.clear();
          decShiftInd_.clear();
        }
        if (lap_->hasBrakeAbsCutData && lap_->brakeAbsCutPct.size() == n) {
          DecimateMinMax(lap_->lapDistMeters, lap_->brakeAbsCutPct, maxBuckets,
                         decAbsCutX_, decAbsCut_);
        } else {
          decAbsCutX_.clear();
          decAbsCut_.clear();
        }
        earlyShiftX_.clear();
        earlyShiftY_.clear();
        lateShiftX_.clear();
        lateShiftY_.clear();
        if (math_ && math_->shiftEventDistMeters.size() == math_->shiftEventQuality.size()) {
          for (std::size_t k = 0; k < math_->shiftEventDistMeters.size(); ++k) {
            const float xDisp = DistMetersToDisplay(math_->shiftEventDistMeters[k], unitSystem_);
            if (math_->shiftEventQuality[k] == 1) {
              earlyShiftX_.push_back(xDisp);
              earlyShiftY_.push_back(92.0f);
            } else if (math_->shiftEventQuality[k] == 2) {
              lateShiftX_.push_back(xDisp);
              lateShiftY_.push_back(100.0f);
            }
          }
        }

        if (unitSystem_ == UnitSystem::Imperial) {
          auto scaleX = [](std::vector<float> &vec) {
            for (float &v : vec)
              v = DistMetersToDisplay(v, UnitSystem::Imperial);
          };
          scaleX(decDist_);
          scaleX(decDeltaX_);
          scaleX(decGhostX_);
          scaleX(decPedalX_);
          scaleX(decBrakeX_);
          scaleX(decAbsX_);
          scaleX(decSteerX_);
          scaleX(decYawX_);
          scaleX(decTcCutX_);
          scaleX(decRpmX_);
          scaleX(decShiftIndX_);
          scaleX(decAbsCutX_);
          for (float &s : decSpeed_)
            s = SpeedKmhToDisplay(s, UnitSystem::Imperial);
        }

        // G-G Friction Circle (stride-decimated to <= 1200 points for 144Hz GPU
        // efficiency)
        const std::size_t ggStep = std::max<std::size_t>(1, n / 1200);
        ggLat_.clear();
        ggLong_.clear();
        for (std::size_t i = 0; i < n; i += ggStep) {
          ggLat_.push_back(lap_->latAccelG[i]);
          ggLong_.push_back(lap_->longAccelG[i]);
        }

        const float radiusG = EstimateFrictionCircleRadiusG(*lap_);
        constexpr std::size_t kCirclePts = 96;
        ggEnvelopeX_.resize(kCirclePts + 1);
        ggEnvelopeY_.resize(kCirclePts + 1);
        for (std::size_t i = 0; i <= kCirclePts; ++i) {
          const float theta =
              kTwoPi * (static_cast<float>(i) / static_cast<float>(kCirclePts));
          ggEnvelopeX_[i] = radiusG * std::cos(theta);
          ggEnvelopeY_[i] = radiusG * std::sin(theta);
        }

        // 2D Track map split into gaining vs losing sectors relative to Ghost
        mapGainX_.clear();
        mapGainY_.clear();
        mapLossX_.clear();
        mapLossY_.clear();
        trackOutlineX_.clear();
        trackOutlineY_.clear();
        if (math_ && math_->trackMapX.size() == n) {
          trackOutlineX_.reserve(n);
          trackOutlineY_.reserve(n);
          for (std::size_t i = 0; i < n; ++i) {
            trackOutlineX_.push_back(
                DistMetersToDisplay(math_->trackMapX[i], unitSystem_));
            trackOutlineY_.push_back(
                DistMetersToDisplay(math_->trackMapY[i], unitSystem_));
          }

          const std::size_t mapStep = std::max<std::size_t>(1, n / 900);
          for (std::size_t i = 0; i < n; i += mapStep) {
            const float deltaSlope =
                (i >= mapStep) ? (rawDelta_[i] - rawDelta_[i - mapStep]) : 0.0f;
            const float mx =
                DistMetersToDisplay(math_->trackMapX[i], unitSystem_);
            const float my =
                DistMetersToDisplay(math_->trackMapY[i], unitSystem_);
            if (deltaSlope <= 0.0f) {
              mapGainX_.push_back(mx);
              mapGainY_.push_back(my);
            } else {
              mapLossX_.push_back(mx);
              mapLossY_.push_back(my);
            }
          }
        }

        damperBinCenters_.resize(kDamperHistogramBins);
        if (math_) {
          for (std::size_t b = 0; b < kDamperHistogramBins; ++b) {
            damperBinCenters_[b] = DamperVelMmsToDisplay(
                math_->damperHistograms[0].binCentersMmS[b], unitSystem_);
          }
          corners_ = SegmentLapCorners(*lap_, *math_, ghost_);
        } else {
          corners_.clear();
        }
  }

  void TelemetryWorkbenchView::Render() {
    const AppLanguage lang = GetActiveLanguage();
    if (!ImGui::Begin(Tr(lang,
                         "Estacion de Telemetria (Telemetry Workbench)###TelemetryWorkbenchWindow",
                         "Telemetry Workbench###TelemetryWorkbenchWindow"))) {
      ImGui::End();
      return;
    }

    if (!lap_ || lap_->empty()) {
      ImGui::TextDisabled("%s", Tr(lang,
                                   "Sin vuelta seleccionada. Selecciona una vuelta en el Gestor de Sesion.",
                                   "No lap selected. Select a lap in the Session Manager."));
      RenderSectionHelpButton("workbench_overview");
      ImGui::End();
      return;
    }

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float availWidth = std::max(300.0f, avail.x);
    const float availHeight = std::max(480.0f, avail.y);
    const std::size_t maxBuckets = static_cast<std::size_t>(
        std::clamp(availWidth * 0.5f, 200.0f, 1600.0f));
    RebuildPreallocatedBuffers(maxBuckets);

    const char *distUnit = DistanceUnitLabel(unitSystem_);
    const char *speedUnit = SpeedUnitLabel(unitSystem_);
    const char *dampUnit = DamperVelUnitLabel(unitSystem_);

    char distAxisLabel[48];
    char speedAxisLabel[48];
    char dampAxisLabel[48];
    char mapXAxisLabel[32];
    char mapYAxisLabel[32];
    std::snprintf(distAxisLabel, sizeof(distAxisLabel), Tr(lang, "Distancia (%s)", "Distance (%s)"),
                  distUnit);
    std::snprintf(speedAxisLabel, sizeof(speedAxisLabel), Tr(lang, "Velocidad (%s)", "Speed (%s)"),
                  speedUnit);
    std::snprintf(dampAxisLabel, sizeof(dampAxisLabel), Tr(lang, "Velocidad (%s)", "Velocity (%s)"),
                  dampUnit);
    std::snprintf(mapXAxisLabel, sizeof(mapXAxisLabel), "X (%s)", distUnit);
    std::snprintf(mapYAxisLabel, sizeof(mapYAxisLabel), "Y (%s)", distUnit);

    ImGui::Text(Tr(lang,
                   "Vuelta %d | Tiempo: %s | Distancia: %.0f %s | Muestras: %zu (Decimadas: %zu)",
                   "Lap %d | Time: %s | Distance: %.0f %s | Samples: %zu (Decimated: %zu)"),
                lap_->lapNumber, FormatLapTimeMmSsMs(lap_->lapTimeSeconds).c_str(),
                DistMetersToDisplay(lap_->trackLengthMeters, unitSystem_),
                distUnit, lap_->size(), decDist_.size());
    RenderSectionHelpButton("workbench_overview");
    ImGui::SameLine();
    if (ImGui::SmallButton(Tr(lang, "Reset Zoom", "Reset Zoom"))) {
      ResetZoom();
    }
    if (cursorDistM_ >= 0.0) {
      ImGui::SameLine();
      ImGui::TextColored(
          ImVec4(1.0f, 0.9f, 0.25f, 1.0f), "| Cursor: %.1f %s",
          DistMetersToDisplay(static_cast<float>(cursorDistM_), unitSystem_),
          distUnit);
    }

    ImGui::Separator();

    const float totalLenM = std::max(100.0f, lap_->trackLengthMeters);
    const double cursorPlotX =
        (cursorDistM_ >= 0.0)
            ? static_cast<double>(DistMetersToDisplay(
                  static_cast<float>(cursorDistM_), unitSystem_))
            : -1.0;
    const ImPlotCond axisCond = (pendingAxisReset_ || pendingAxisFocus_)
                                    ? ImPlotCond_Always
                                    : ImPlotCond_Once;

    const float hSpeed = std::clamp(availHeight * 0.20f, 130.0f, 220.0f);
    const float hPedal = std::clamp(availHeight * 0.16f, 115.0f, 185.0f);
    const float hSteer = std::clamp(availHeight * 0.14f, 105.0f, 160.0f);
    const float hBump = std::clamp(availHeight * 0.13f, 100.0f, 150.0f);

    auto lineSpec = [](ImVec4 col, float weight = 1.0f,
                       ImPlotItemFlags flags = ImPlotItemFlags_None) {
      ImPlotSpec s;
      s.LineColor = col;
      s.LineWeight = weight;
      s.Flags = flags;
      return s;
    };
    auto fillSpec = [](ImVec4 col) {
      ImPlotSpec s;
      s.FillColor = col;
      return s;
    };
    auto markerSpec = [](ImPlotMarker marker, float size, ImVec4 col) {
      ImPlotSpec s;
      s.Marker = marker;
      s.MarkerSize = size;
      s.MarkerFillColor = col;
      s.MarkerLineColor = col;
      return s;
    };

    // 1. Synchronized Speed & Delta Time
    ImGui::Text(Tr(lang,
                   "1. Velocidad (%s) vs Referencia y Delta Time (s)",
                   "1. Speed (%s) vs Reference & Delta Time (s)"),
                speedUnit);
    RenderGlossaryHelpButton("delta_speed");
    if (ImPlot::BeginPlot("##SpeedAndDelta", ImVec2(-1.0f, hSpeed),
                          ImPlotFlags_NoTitle)) {
      ImPlot::SetupAxis(ImAxis_X1, distAxisLabel);
      ImPlot::SetupAxis(ImAxis_Y1, speedAxisLabel);
      ImPlot::SetupAxis(ImAxis_Y2, "Delta (s)", ImPlotAxisFlags_Opposite);
      ImPlot::SetupAxisLimits(ImAxis_X1, xMin_, xMax_, axisCond);
      ImPlot::SetupAxisLimits(ImAxis_Y1, 0.0,
                              unitSystem_ == UnitSystem::Metric ? 230.0 : 145.0,
                              ImPlotCond_Once);
      ImPlot::SetupAxisLimits(ImAxis_Y2, -2.5, 2.5, ImPlotCond_Once);
      ImPlot::SetupAxisLinks(ImAxis_X1, &xMin_, &xMax_);

      ImPlot::SetAxes(ImAxis_X1, ImAxis_Y1);
      if (!decGhostX_.empty() && ghost_ && ghost_->HasActiveGhost()) {
        ImPlot::PlotLine(Tr(lang, "Referencia", "Reference"), decGhostX_.data(), decGhostSpeed_.data(),
                         static_cast<int>(decGhostX_.size()),
                         lineSpec(ImVec4(0.95f, 0.95f, 0.95f, 0.60f), 1.5f));
      }
      if (!decDist_.empty()) {
        ImPlot::PlotLine(Tr(lang, "Velocidad", "Speed"), decDist_.data(), decSpeed_.data(),
                         static_cast<int>(decDist_.size()),
                         lineSpec(ImVec4(0.20f, 0.82f, 1.0f, 1.0f), 2.0f));
      }

      if (!decDeltaX_.empty() && ghost_ && ghost_->HasActiveGhost()) {
        ImPlot::SetAxes(ImAxis_X1, ImAxis_Y2);
        ImPlot::PlotLine("Delta (s)", decDeltaX_.data(), decDelta_.data(),
                         static_cast<int>(decDeltaX_.size()),
                         lineSpec(ImVec4(1.0f, 0.72f, 0.20f, 0.9f), 1.6f));
      }

      if (ImPlot::IsPlotHovered()) {
        cursorDistM_ = std::clamp(
            static_cast<double>(DisplayToDistMeters(
                static_cast<float>(ImPlot::GetPlotMousePos().x), unitSystem_)),
            0.0, static_cast<double>(totalLenM));
      }
        if (cursorPlotX >= 0.0) {
          ImPlot::SetAxes(ImAxis_X1, ImAxis_Y1);
          ImPlot::PlotInfLines(
              "Cursor", &cursorPlotX, 1,
              lineSpec(ImVec4(1.0f, 0.92f, 0.2f, 0.85f), 1.5f));
        }
        ImPlot::EndPlot();
      }

      // 2. Synchronized Pedals & ABS Intervention
      ImGui::TextUnformatted(Tr(lang,
                                "2. Pedales (Acelerador / Freno) e Intervencion ABS",
                                "2. Pedals (Throttle / Brake) & ABS Intervention"));
      RenderGlossaryHelpButton("pedals_abs");
      if (ImPlot::BeginPlot("##PedalsAndAbs", ImVec2(-1.0f, hPedal),
                            ImPlotFlags_NoTitle)) {
        ImPlot::SetupAxis(ImAxis_X1, distAxisLabel);
        ImPlot::SetupAxis(ImAxis_Y1, "Pedal (%)");
        ImPlot::SetupAxisLimits(ImAxis_X1, xMin_, xMax_, axisCond);
        ImPlot::SetupAxisLimits(ImAxis_Y1, 0.0, 105.0, ImPlotCond_Always);
        ImPlot::SetupAxisLinks(ImAxis_X1, &xMin_, &xMax_);

        if (!decAbsX_.empty()) {
          ImPlot::PlotShaded(Tr(lang, "ABS Activo", "ABS Active"), decAbsX_.data(), decAbs_.data(),
                             static_cast<int>(decAbsX_.size()), 0.0,
                             fillSpec(ImVec4(1.0f, 0.80f, 0.0f, 0.30f)));
        }
        if (!decPedalX_.empty()) {
          ImPlot::PlotLine(Tr(lang, "Acelerador", "Throttle"), decPedalX_.data(), decThrottle_.data(),
                           static_cast<int>(decPedalX_.size()),
                           lineSpec(ImVec4(0.15f, 0.92f, 0.30f, 1.0f), 1.9f));
        }
        if (!decBrakeX_.empty()) {
          ImPlot::PlotLine(Tr(lang, "Freno", "Brake"), decBrakeX_.data(), decBrake_.data(),
                           static_cast<int>(decBrakeX_.size()),
                           lineSpec(ImVec4(0.95f, 0.18f, 0.18f, 1.0f), 1.9f));
        }

        if (ImPlot::IsPlotHovered()) {
          cursorDistM_ =
              std::clamp(static_cast<double>(DisplayToDistMeters(
                             static_cast<float>(ImPlot::GetPlotMousePos().x),
                             unitSystem_)),
                         0.0, static_cast<double>(totalLenM));
        }
          if (cursorPlotX >= 0.0) {
            ImPlot::PlotInfLines(
                "Cursor", &cursorPlotX, 1,
                lineSpec(ImVec4(1.0f, 0.92f, 0.2f, 0.85f), 1.5f));
          }
          ImPlot::EndPlot();
        }

        // 3. Synchronized Steering & Yaw Rate
        ImGui::TextUnformatted(Tr(lang,
                                  "3. Angulo de Direccion (deg) y Yaw Rate (rad/s)",
                                  "3. Steering Angle (deg) & Yaw Rate (rad/s)"));
        RenderGlossaryHelpButton("steering_yaw");
        if (ImPlot::BeginPlot("##SteerAndYaw", ImVec2(-1.0f, hSteer),
                              ImPlotFlags_NoTitle)) {
          ImPlot::SetupAxis(ImAxis_X1, distAxisLabel);
          ImPlot::SetupAxis(ImAxis_Y1, Tr(lang, "Volante (deg)", "Steering (deg)"));
          ImPlot::SetupAxis(ImAxis_Y2, "Yaw (rad/s)", ImPlotAxisFlags_Opposite);
          ImPlot::SetupAxisLimits(ImAxis_X1, xMin_, xMax_, axisCond);
          ImPlot::SetupAxisLimits(ImAxis_Y1, -90.0, 90.0, ImPlotCond_Once);
          ImPlot::SetupAxisLimits(ImAxis_Y2, -1.0, 1.0, ImPlotCond_Once);
          ImPlot::SetupAxisLinks(ImAxis_X1, &xMin_, &xMax_);

          ImPlot::SetAxes(ImAxis_X1, ImAxis_Y1);
          if (!decSteerX_.empty()) {
            ImPlot::PlotLine(Tr(lang, "Volante", "Steering"), decSteerX_.data(), decSteer_.data(),
                             static_cast<int>(decSteerX_.size()),
                             lineSpec(ImVec4(0.45f, 0.78f, 1.0f, 1.0f), 1.7f));
          }

          ImPlot::SetAxes(ImAxis_X1, ImAxis_Y2);
          if (!decYawX_.empty()) {
            ImPlot::PlotLine("Yaw Rate", decYawX_.data(), decYaw_.data(),
                             static_cast<int>(decYawX_.size()),
                             lineSpec(ImVec4(0.95f, 0.50f, 0.95f, 0.9f), 1.5f));
          }

          if (ImPlot::IsPlotHovered()) {
            cursorDistM_ =
                std::clamp(static_cast<double>(DisplayToDistMeters(
                               static_cast<float>(ImPlot::GetPlotMousePos().x),
                               unitSystem_)),
                           0.0, static_cast<double>(totalLenM));
          }
            if (cursorPlotX >= 0.0) {
              ImPlot::SetAxes(ImAxis_X1, ImAxis_Y1);
              ImPlot::PlotInfLines(
                  "Cursor", &cursorPlotX, 1,
                  lineSpec(ImVec4(1.0f, 0.92f, 0.2f, 0.85f), 1.5f));
            }
            ImPlot::EndPlot();
          }

          // 4. Throttle, Shift & Brake Coach (TC Cut / Shift Indicator / RPM / ABS Cut)
          ImGui::TextUnformatted(Tr(lang,
                                    "4. Coach de Aceleracion, Cambios & Frenos (TC / Shift / ABS / RPM)",
                                    "4. Throttle, Shift & Brake Coach (TC / Shift / ABS / RPM)"));
          RenderGlossaryHelpButton("throttle_shift_brake");
          if (math_) {
            ImGui::SameLine(0.0f, 12.0f);
            ImGui::TextDisabled(
                Tr(lang,
                   "TC Cut: %.1f%% | Cambios cortos: %d | Limitador: %.2fs | ABS Cut max: %.0f%% | FFB Clip: %.1f%%",
                   "TC Cut: %.1f%% | Early shifts: %d | Limiter: %.2fs | Peak ABS Cut: %.0f%% | FFB Clip: %.1f%%"),
                math_->tcCutActivePctOfThrottle,
                math_->earlyShiftCount,
                math_->revLimiterTimeSec,
                math_->maxBrakeAbsCutPct,
                math_->ffbClippingPct);
          }
          if (ImPlot::BeginPlot("##ThrottleShiftBrakeCoach", ImVec2(-1.0f, hBump + 42.0f),
                                ImPlotFlags_NoTitle)) {
            ImPlot::SetupLegend(ImPlotLocation_North, ImPlotLegendFlags_Horizontal | ImPlotLegendFlags_Outside);
            ImPlot::SetupAxis(ImAxis_X1, distAxisLabel);
            ImPlot::SetupAxis(ImAxis_Y1, Tr(lang, "Pedal / Cut / Shift (%)", "Pedal / Cut / Shift (%)"));
            ImPlot::SetupAxis(ImAxis_Y2, "RPM", ImPlotAxisFlags_Opposite);
            ImPlot::SetupAxisLimits(ImAxis_X1, xMin_, xMax_, axisCond);
            ImPlot::SetupAxisLimits(ImAxis_Y1, 0.0, 108.0, ImPlotCond_Always);
            ImPlot::SetupAxisLimits(ImAxis_Y2, 1500.0, 8000.0, ImPlotCond_Once);
            ImPlot::SetupAxisLinks(ImAxis_X1, &xMin_, &xMax_);

            ImPlot::SetAxes(ImAxis_X1, ImAxis_Y1);
            if (!decTcCutX_.empty()) {
              ImPlot::PlotShaded(Tr(lang, "Corte TC (%)", "TC Cut (%)"),
                                 decTcCutX_.data(), decTcCut_.data(),
                                 static_cast<int>(decTcCutX_.size()), 0.0,
                                 fillSpec(ImVec4(1.0f, 0.45f, 0.08f, 0.45f)));
            }
            if (!decAbsCutX_.empty()) {
              ImPlot::PlotShaded(Tr(lang, "Corte ABS (%)", "ABS Cut (%)"),
                                 decAbsCutX_.data(), decAbsCut_.data(),
                                 static_cast<int>(decAbsCutX_.size()), 0.0,
                                 fillSpec(ImVec4(1.0f, 0.85f, 0.10f, 0.35f)));
            }
            if (!decPedalX_.empty()) {
              ImPlot::PlotLine(Tr(lang, "Acelerador", "Throttle"),
                               decPedalX_.data(), decThrottle_.data(),
                               static_cast<int>(decPedalX_.size()),
                               lineSpec(ImVec4(0.18f, 0.92f, 0.35f, 0.90f), 1.5f));
            }
            if (!decBrakeX_.empty()) {
              ImPlot::PlotLine(Tr(lang, "Freno", "Brake"),
                               decBrakeX_.data(), decBrake_.data(),
                               static_cast<int>(decBrakeX_.size()),
                               lineSpec(ImVec4(0.95f, 0.25f, 0.25f, 0.90f), 1.5f));
            }
            if (!decShiftIndX_.empty()) {
              ImPlot::PlotLine(Tr(lang, "Indicador Cambio %", "Shift Indicator %"),
                               decShiftIndX_.data(), decShiftInd_.data(),
                               static_cast<int>(decShiftIndX_.size()),
                               lineSpec(ImVec4(0.35f, 0.88f, 1.0f, 0.85f), 1.3f));
            }
            if (!earlyShiftX_.empty()) {
              ImPlot::PlotScatter(Tr(lang, "Cambio Corto", "Early Shift"),
                                  earlyShiftX_.data(), earlyShiftY_.data(),
                                  static_cast<int>(earlyShiftX_.size()),
                                  markerSpec(ImPlotMarker_Down, 6.0f, ImVec4(1.0f, 0.72f, 0.15f, 1.0f)));
            }
            if (!lateShiftX_.empty()) {
              ImPlot::PlotScatter(Tr(lang, "Limitador RPM", "Rev Limiter"),
                                  lateShiftX_.data(), lateShiftY_.data(),
                                  static_cast<int>(lateShiftX_.size()),
                                  markerSpec(ImPlotMarker_Up, 6.0f, ImVec4(1.0f, 0.22f, 0.22f, 1.0f)));
            }

            if (!decRpmX_.empty()) {
              ImPlot::SetAxes(ImAxis_X1, ImAxis_Y2);
              ImPlot::PlotLine("RPM", decRpmX_.data(), decRpm_.data(),
                               static_cast<int>(decRpmX_.size()),
                               lineSpec(ImVec4(0.82f, 0.45f, 1.0f, 0.95f), 1.6f));
              const double optRpm = 7300.0;
              ImPlot::PlotInfLines(Tr(lang, "Cambio Optimo (7300)", "Optimal Shift (7300)"),
                                   &optRpm, 1,
                                   lineSpec(ImVec4(0.82f, 0.45f, 1.0f, 0.40f), 1.0f, ImPlotInfLinesFlags_Horizontal));
            }

            if (ImPlot::IsPlotHovered()) {
              cursorDistM_ = std::clamp(
                  static_cast<double>(DisplayToDistMeters(
                      static_cast<float>(ImPlot::GetPlotMousePos().x),
                      unitSystem_)),
                  0.0, static_cast<double>(totalLenM));
            }
            if (cursorPlotX >= 0.0) {
              ImPlot::SetAxes(ImAxis_X1, ImAxis_Y1);
              ImPlot::PlotInfLines(
                  "Cursor", &cursorPlotX, 1,
                  lineSpec(ImVec4(1.0f, 0.92f, 0.2f, 0.85f), 1.5f));
            }
            ImPlot::EndPlot();
          }

    pendingAxisReset_ = false;
    pendingAxisFocus_ = false;

    ImGui::Spacing();

    // Bottom engineering suite: 3-column horizontal grid when wide, stacked/2-col when narrow
    const float lowerPlotH = std::clamp(availHeight * 0.24f, 190.0f, 260.0f);
    const int lowerCols = (availWidth >= 660.0f) ? 3 : 1;
    if (lowerCols == 3) {
              const float colWidth =
                  std::max(210.0f, (availWidth - 16.0f) / 3.0f);
              ImGui::Columns(3, "LowerEngineeringGrid", false);
              ImGui::SetColumnWidth(0, colWidth);
    }

    // 5A. G-G Diagram
    ImGui::TextUnformatted(Tr(lang, "Circulo de Friccion (G-G)", "Friction Circle (G-G)"));
    RenderGlossaryHelpButton("friction_circle");
    if (ImPlot::BeginPlot("##GGCircle", ImVec2(-1.0f, lowerPlotH), ImPlotFlags_Equal | ImPlotFlags_NoTitle)) {
              ImPlot::SetupAxes("Lat G", "Long G");
              ImPlot::SetupAxesLimits(-1.6, 1.6, -1.6, 1.6, ImPlotCond_Once);
              if (!ggEnvelopeX_.empty()) {
                ImPlot::PlotLine(
                    Tr(lang, "Limite G", "G Limit"), ggEnvelopeX_.data(), ggEnvelopeY_.data(),
                    static_cast<int>(ggEnvelopeX_.size()),
                    lineSpec(ImVec4(0.6f, 0.6f, 0.6f, 0.45f), 1.2f));
              }
              if (!ggLat_.empty()) {
                ImPlot::PlotScatter(
                    Tr(lang, "Muestras", "Samples"), ggLat_.data(), ggLong_.data(),
                    static_cast<int>(ggLat_.size()),
                    markerSpec(ImPlotMarker_Circle, 2.2f,
                               ImVec4(0.2f, 0.85f, 1.0f, 0.65f)));
              }
              ImPlot::EndPlot();
    }

    if (lowerCols == 3) {
              const float colWidth =
                  std::max(210.0f, (availWidth - 16.0f) / 3.0f);
              ImGui::NextColumn();
              ImGui::SetColumnWidth(1, colWidth);
    }

    // 5B. Damper Velocity Histograms
    ImGui::TextUnformatted(Tr(lang, "Histograma Amortiguadores", "Damper Velocity Histogram"));
    RenderGlossaryHelpButton("damper_histogram");
              if (math_ && damperBinCenters_.size() == kDamperHistogramBins) {
                const auto &flHist = math_->damperHistograms[0];
                const auto &rlHist = math_->damperHistograms[2];
                if (ImPlot::BeginPlot("##DamperHist",
                                      ImVec2(-1.0f, lowerPlotH - 22.0f),
                                      ImPlotFlags_NoTitle)) {
                  ImPlot::SetupAxes(dampAxisLabel, Tr(lang, "% Tiempo", "% Time"));
                  const double histLim = (unitSystem_ == UnitSystem::Metric)
                                             ? 150.0
                                             : (150.0 / 25.4);
                  const double lowBound = (unitSystem_ == UnitSystem::Metric)
                                              ? 25.0
                                              : (25.0 / 25.4);
                  const double barWidth =
                      (unitSystem_ == UnitSystem::Metric) ? 8.5 : (8.5 / 25.4);
                  ImPlot::SetupAxesLimits(-histLim, histLim, 0.0, 40.0,
                                          ImPlotCond_Always);
                  const double lowBounds[2] = {-lowBound, lowBound};
                  ImPlot::PlotInfLines(
                      Tr(lang, "Baja Vel", "Low Speed"), lowBounds, 2,
                      lineSpec(ImVec4(1.0f, 0.85f, 0.25f, 0.6f), 1.0f));

            ImPlot::PlotBars(Tr(lang, "Delantero Izq", "Front Left"), damperBinCenters_.data(), flHist.pctTime.data(),
                             static_cast<int>(kDamperHistogramBins), barWidth,
                             fillSpec(ImVec4(0.2f, 0.75f, 1.0f, 0.7f)));
            ImPlot::PlotLine(Tr(lang, "Trasero Izq", "Rear Left"), damperBinCenters_.data(), rlHist.pctTime.data(),
                             static_cast<int>(kDamperHistogramBins),
                             lineSpec(ImVec4(1.0f, 0.55f, 0.2f, 0.9f), 1.5f));
            ImPlot::EndPlot();
                }
                ImGui::Text(Tr(lang,
                               "Simetria Baja Vel: FL %.1f%% | RL %.1f%%",
                               "Low-Speed Symmetry: FL %.1f%% | RL %.1f%%"),
                            flHist.lowSpeedAsymmetryRatio * 100.0f,
                            rlHist.lowSpeedAsymmetryRatio * 100.0f);
              }

              if (lowerCols == 3) {
                const float colWidth =
                    std::max(210.0f, (availWidth - 16.0f) / 3.0f);
                ImGui::NextColumn();
                ImGui::SetColumnWidth(2, colWidth);
              }

              // 5C. 2D Track Map
              ImGui::TextUnformatted(Tr(lang, "Mapa 2D del Circuito", "2D Track Map"));
              RenderGlossaryHelpButton("track_map");
                if (math_ && !trackOutlineX_.empty()) {
                  if (ImPlot::BeginPlot(
                          "##TrackMap2D", ImVec2(-1.0f, lowerPlotH),
                          ImPlotFlags_Equal | ImPlotFlags_NoTitle)) {
            ImPlot::SetupAxes(mapXAxisLabel, mapYAxisLabel);
            ImPlot::PlotLine(Tr(lang, "Circuito", "Track"), trackOutlineX_.data(), trackOutlineY_.data(),
                             static_cast<int>(trackOutlineX_.size()),
                             lineSpec(ImVec4(0.55f, 0.62f, 0.72f, 0.65f), 2.0f));

            if (!mapGainX_.empty()) {
                      ImPlot::PlotScatter(
                          Tr(lang, "Gana", "Gain"), mapGainX_.data(), mapGainY_.data(),
                          static_cast<int>(mapGainX_.size()),
                          markerSpec(ImPlotMarker_Circle, 2.5f,
                                     ImVec4(0.2f, 0.9f, 0.35f, 0.8f)));
            }
            if (!mapLossX_.empty()) {
                      ImPlot::PlotScatter(
                          Tr(lang, "Pierde", "Loss"), mapLossX_.data(), mapLossY_.data(),
                          static_cast<int>(mapLossX_.size()),
                          markerSpec(ImPlotMarker_Circle, 2.5f,
                                     ImVec4(0.95f, 0.25f, 0.25f, 0.8f)));
            }

            if (cursorDistM_ >= 0.0 && !lap_->lapDistMeters.empty()) {
                      auto it =
                          std::lower_bound(lap_->lapDistMeters.begin(),
                                           lap_->lapDistMeters.end(),
                                           static_cast<float>(cursorDistM_));
                const std::size_t idx = std::min(trackOutlineX_.size() - 1,
                                                 static_cast<std::size_t>(std::distance(lap_->lapDistMeters.begin(), it)));
                const float cx = trackOutlineX_[idx];
                const float cy = trackOutlineY_[idx];
                ImPlot::PlotScatter("Cursor", &cx, &cy, 1,
                                    markerSpec(ImPlotMarker_Diamond, 7.0f, ImVec4(1.0f, 0.92f, 0.1f, 1.0f)));
            }
            ImPlot::EndPlot();
                  }
                }

                if (lowerCols == 3) {
                  ImGui::Columns(1);
                }

                // 6. P2 Corner-by-Corner Breakdown Table (click any corner to zoom all ImPlot charts)
                if (!corners_.empty()) {
                  ImGui::Spacing();
                  ImGui::Separator();
                  char hdrBuf[128]{};
                  std::snprintf(hdrBuf, sizeof(hdrBuf),
                                Tr(lang,
                                   "Analisis Curva por Curva (%zu curvas detectadas - clic en Zoom para inspeccionar)###CornerBreakdownHdr",
                                   "Corner-by-Corner Breakdown (%zu corners detected - click Zoom to inspect)###CornerBreakdownHdr"),
                                corners_.size());
                  if (ImGui::CollapsingHeader(hdrBuf, ImGuiTreeNodeFlags_DefaultOpen)) {
                    const ImGuiTableFlags tFlags =
                        ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                        ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY;
                    const float tblH = std::min(240.0f, 32.0f + static_cast<float>(corners_.size()) * 24.0f);
                    if (ImGui::BeginTable("CornerBreakdownTable", 8, tFlags, ImVec2(0.0f, tblH))) {
                      ImGui::TableSetupScrollFreeze(0, 1);
                      ImGui::TableSetupColumn(Tr(lang, "Curva", "Corner"), ImGuiTableColumnFlags_WidthStretch, 0.70f);
                      ImGui::TableSetupColumn(Tr(lang, "Vertice", "Apex"), ImGuiTableColumnFlags_WidthStretch, 0.65f);
                      ImGui::TableSetupColumn(Tr(lang, "Delta (s)", "Delta (s)"), ImGuiTableColumnFlags_WidthStretch, 0.75f);
                      ImGui::TableSetupColumn(Tr(lang, "Vel. Min (Delta)", "Min Speed (Delta)"), ImGuiTableColumnFlags_WidthStretch, 1.15f);
                      ImGui::TableSetupColumn(Tr(lang, "Frenada (Delta)", "Brake Pt (Delta)"), ImGuiTableColumnFlags_WidthStretch, 0.90f);
                      ImGui::TableSetupColumn(Tr(lang, "Freno / ABS", "Brake / ABS"), ImGuiTableColumnFlags_WidthStretch, 0.95f);
                      ImGui::TableSetupColumn(Tr(lang, "Balance (K_US)", "Balance (K_US)"), ImGuiTableColumnFlags_WidthStretch, 0.90f);
                      ImGui::TableSetupColumn(Tr(lang, "Ver", "Inspect"), ImGuiTableColumnFlags_WidthStretch, 0.55f);
                      ImGui::TableHeadersRow();

                      for (std::size_t ci = 0; ci < corners_.size(); ++ci) {
                        const auto& c = corners_[ci];
                        ImGui::TableNextRow();
                        ImGui::PushID(static_cast<int>(ci));

                        // Col 0: Corner # + direction
                        ImGui::TableNextColumn();
                        ImGui::Text("T%d (%s)", c.cornerNumber,
                                    c.isRightTurn ? Tr(lang, "Der", "R") : Tr(lang, "Izq", "L"));

                        // Col 1: Apex distance
                        ImGui::TableNextColumn();
                        ImGui::Text("%.0f %s", DistMetersToDisplay(c.apexDistMeters, unitSystem_),
                                    DistanceUnitLabel(unitSystem_));

                        // Col 2: Sector time delta
                        ImGui::TableNextColumn();
                        if (c.hasReference) {
                          const ImVec4 dCol = (c.sectorTimeDeltaSec > 0.05f)
                                                  ? ImVec4(1.0f, 0.42f, 0.36f, 1.0f)
                                                  : (c.sectorTimeDeltaSec < -0.05f
                                                         ? ImVec4(0.32f, 0.92f, 0.52f, 1.0f)
                                                         : ImVec4(0.85f, 0.88f, 0.92f, 1.0f));
                          ImGui::TextColored(dCol, "%+.2f s", c.sectorTimeDeltaSec);
                        } else {
                          ImGui::TextDisabled("--");
                        }

                        // Col 3: Apex Min Speed + Delta vs Ref
                        ImGui::TableNextColumn();
                        const float minDisp = SpeedKmhToDisplay(c.minApexSpeedKmh, unitSystem_);
                        if (c.hasReference) {
                          const float spdDeltaDisp = SpeedKmhToDisplay(c.apexSpeedDeltaKmh, unitSystem_);
                          const ImVec4 sCol = (c.apexSpeedDeltaKmh < -2.5f)
                                                  ? ImVec4(1.0f, 0.48f, 0.36f, 1.0f)
                                                  : (c.apexSpeedDeltaKmh > 2.5f
                                                         ? ImVec4(0.32f, 0.92f, 0.52f, 1.0f)
                                                         : ImVec4(0.85f, 0.88f, 0.92f, 1.0f));
                          ImGui::TextColored(sCol, "%.0f %s (%+.1f)", minDisp, SpeedUnitLabel(unitSystem_), spdDeltaDisp);
                        } else {
                          ImGui::Text("%.0f %s", minDisp, SpeedUnitLabel(unitSystem_));
                        }

                        // Col 4: Brake point delta vs Ref
                        ImGui::TableNextColumn();
                        if (c.hasBrakePointDelta) {
                          const float bDisp = DistMetersToDisplay(c.brakePointDeltaM, unitSystem_);
                          ImGui::Text("%+.0f %s", bDisp, DistanceUnitLabel(unitSystem_));
                        } else {
                          ImGui::TextDisabled("--");
                        }

                        // Col 5: Peak Brake / ABS Cut
                        ImGui::TableNextColumn();
                        if (c.peakBrakePct > 5.0f) {
                          const ImVec4 aCol = (c.peakAbsCutPct > 30.0f)
                                                  ? ImVec4(1.0f, 0.65f, 0.25f, 1.0f)
                                                  : ImVec4(0.85f, 0.88f, 0.92f, 1.0f);
                          ImGui::TextColored(aCol, "%.0f%% / %.0f%%", c.peakBrakePct, c.peakAbsCutPct);
                        } else {
                          ImGui::TextDisabled(Tr(lang, "Sin freno", "No brake"));
                        }

                        // Col 6: Understeer / Oversteer Gradient
                        ImGui::TableNextColumn();
                        const ImVec4 uCol = (c.meanUndersteerDeg > 2.0f)
                                                ? ImVec4(1.0f, 0.74f, 0.28f, 1.0f)
                                                : (c.meanUndersteerDeg < -1.0f
                                                       ? ImVec4(0.38f, 0.78f, 1.0f, 1.0f)
                                                       : ImVec4(0.35f, 0.90f, 0.55f, 1.0f));
                        const char* uTag = (c.meanUndersteerDeg > 2.0f) ? "US"
                                           : (c.meanUndersteerDeg < -1.0f ? "OS" : "OK");
                        ImGui::TextColored(uCol, "%+.1f deg (%s)", c.meanUndersteerDeg, uTag);

                        // Col 7: Zoom button
                        ImGui::TableNextColumn();
                        if (ImGui::SmallButton(Tr(lang, "Zoom", "Zoom"))) {
                          FocusDistanceRange(std::max(0.0f, c.startDistMeters - 30.0f),
                                             c.endDistMeters + 40.0f,
                                             c.apexDistMeters);
                        }

                        ImGui::PopID();
                      }
                      ImGui::EndTable();
                    }
                  }
                }

                ImGui::End();
              }

} // namespace rb::ui
