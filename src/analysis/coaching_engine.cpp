#include "analysis/coaching_engine.hpp"

#include <algorithm>
#include <cmath>

namespace rb {
namespace {

constexpr float kWrapThreshold = 0.5f;
constexpr float kMinBrakeOnset = 0.10f;
constexpr float kMaxBrakeCheckWindowM = 55.0f;

} // namespace

void CoachingEngine::RebuildCornerMapFromGhost(const GhostManager& ghost, float trackLengthMeters) noexcept {
    cornerCount_ = 0;
    corners_ = {};
    ResetLapState();

    const auto& samples = ghost.Samples();
    if (samples.size() < 10 || trackLengthMeters <= 1.0f) return;

    bool inCorner = false;
    CornerAnchor cur{};
    float minSpeedMs = 1e9f;
    std::size_t apexIdx = 0;
    std::size_t cornerStartIdx = 0;

    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto& s = samples[i];
        const bool cornerActive = (s.brake > kMinBrakeOnset) ||
                                  (std::fabs(s.latAccelMs2) > 4.0f) ||
                                  (std::fabs(s.steerAngleRad) > 0.14f);

        if (cornerActive && !inCorner) {
            inCorner = true;
            cur = CornerAnchor{};
            cur.startPct = s.lapDistPct;
            cornerStartIdx = i;
            minSpeedMs = s.speedMs;
            apexIdx = i;
        }

        if (inCorner) {
            if (!cur.hasBrakeZone && s.brake > kMinBrakeOnset) {
                cur.hasBrakeZone = true;
                cur.brakeOnsetMeters = s.lapDistPct * trackLengthMeters;
            }
            if (!cur.hasTurnInZone && std::fabs(s.steerAngleRad) > 0.14f) {
                cur.hasTurnInZone = true;
                cur.turnInOnsetMeters = s.lapDistPct * trackLengthMeters;
            }
            if (s.speedMs < minSpeedMs) {
                minSpeedMs = s.speedMs;
                apexIdx = i;
            }
        }

        if (inCorner && (!cornerActive || i + 1 == samples.size())) {
            // Merge tiny gaps (< 0.02 LapDistPct)
            bool mergesAhead = false;
            if (!cornerActive) {
                for (std::size_t j = i + 1; j < samples.size(); ++j) {
                    if ((samples[j].lapDistPct - s.lapDistPct) > 0.02f) break;
                    if (samples[j].brake > kMinBrakeOnset || std::fabs(samples[j].latAccelMs2) > 4.0f) {
                        mergesAhead = true;
                        break;
                    }
                }
            }
            if (mergesAhead) continue;

            inCorner = false;
            cur.endPct = s.lapDistPct;
            if ((cur.endPct - cur.startPct) >= 0.02f && cornerCount_ < kMaxTrackCorners) {
                cur.apexMeters = samples[apexIdx].lapDistPct * trackLengthMeters;
                for (std::size_t k = apexIdx; k <= i; ++k) {
                    if (samples[k].throttle > 0.40f) {
                        cur.hasThrottleZone = true;
                        cur.throttleOnsetMeters = samples[k].lapDistPct * trackLengthMeters;
                        break;
                    }
                }
                if (!cur.hasThrottleZone && cur.hasTurnInZone) {
                    cur.hasThrottleZone = true;
                    cur.throttleOnsetMeters = std::min(trackLengthMeters, cur.apexMeters + 12.0f);
                }
                (void)cornerStartIdx;
                corners_[cornerCount_++] = cur;
            }
        }
    }
}

void CoachingEngine::ResetLapState() noexcept {
    brakeAlertFired_.fill(false);
    turnInAlertFired_.fill(false);
    throttleAlertFired_.fill(false);
    currentCornerIdx_ = 0;
    absStartTimeSec_ = -1.0;
    absAlertFiredThisZone_ = false;
    activeBannerEvent_ = CoachingEventCode::None;
    bannerExpiresAtSec_ = 0.0;
}

uint8_t CoachingEngine::FindCornerForDistPct(float distPct) const noexcept {
    for (std::size_t i = 0; i < cornerCount_; ++i) {
        if (distPct >= corners_[i].startPct && distPct <= corners_[i].endPct) {
            return static_cast<uint8_t>(i);
        }
    }
    // Outside defined corner bounds: return nearest upcoming corner within 70m (~0.02 pct)
    for (std::size_t i = 0; i < cornerCount_; ++i) {
        if (distPct < corners_[i].startPct && (corners_[i].startPct - distPct) <= 0.025f) {
            return static_cast<uint8_t>(i);
        }
    }
    return static_cast<uint8_t>(kMaxTrackCorners - 1);
}

bool CoachingEngine::ProcessSample(const TelemetrySample& sample,
                                   const GhostManager& ghost,
                                   float trackLengthMeters,
                                   CoachingEvent& outEvent) noexcept {
    if (sample.sessionTimeSec > bannerExpiresAtSec_) {
        activeBannerEvent_ = CoachingEventCode::None;
    }

    // Lap wrap reset
    if ((prevDistPct_ - sample.lapDistPct) > kWrapThreshold) {
        ResetLapState();
    }

    const float dt = (prevSessionTimeSec_ > 0.0)
                         ? std::clamp(static_cast<float>(sample.sessionTimeSec - prevSessionTimeSec_), 0.005f, 0.25f)
                         : (1.0f / 60.0f);
    const float steerRateRadS = (sample.steeringWheelAngleRad - prevSteerRad_) / dt;
    prevDistPct_ = sample.lapDistPct;
    prevSteerRad_ = sample.steeringWheelAngleRad;
    prevSessionTimeSec_ = sample.sessionTimeSec;

    if (!sample.onTrack || sample.isInPitLane || sample.speedMs < 5.0f || trackLengthMeters <= 1.0f) {
        absStartTimeSec_ = -1.0;
        absAlertFiredThisZone_ = false;
        return false;
    }

    const float currentDistM = sample.lapDistPct * trackLengthMeters;
    const uint8_t cIdx = FindCornerForDistPct(sample.lapDistPct);

    // Spatial corner state transition: reset old corner debounce flags when advancing to corner N+1
    if (cIdx != currentCornerIdx_) {
        if (currentCornerIdx_ < cornerCount_ && cIdx < cornerCount_ && cIdx > currentCornerIdx_) {
            brakeAlertFired_[currentCornerIdx_] = false;
            turnInAlertFired_[currentCornerIdx_] = false;
            throttleAlertFired_[currentCornerIdx_] = false;
        }
        currentCornerIdx_ = cIdx;
        absAlertFiredThisZone_ = false;
    }

    auto emit = [&](CoachingEventCode code, uint8_t priority, float deltaVal, float ttlSec) -> bool {
        outEvent = CoachingEvent{code, priority, cIdx, sample.lapDistPct, currentDistM, deltaVal, ttlSec};
        activeBannerEvent_ = code;
        bannerExpiresAtSec_ = sample.sessionTimeSec + 1.2;
        return true;
    };

    // 1. ABS intrusion monitoring (AGENTS.md Section 4D: 100% brake > 0.25 s + BrakeABSactive)
    if (sample.brake >= 0.95f && sample.brakeAbsActive) {
        if (absStartTimeSec_ < 0.0) {
            absStartTimeSec_ = sample.sessionTimeSec;
        } else if ((sample.sessionTimeSec - absStartTimeSec_) >= 0.25 && !absAlertFiredThisZone_) {
            absAlertFiredThisZone_ = true;
            return emit(CoachingEventCode::AbsAbuse, 1, static_cast<float>(sample.sessionTimeSec - absStartTimeSec_), 1.2f);
        }
    } else {
        absStartTimeSec_ = -1.0;
        if (sample.brake < 0.20f) {
            absAlertFiredThisZone_ = false;
        }
    }

    if (!ghost.HasActiveGhost() || cIdx >= cornerCount_) {
        return false;
    }

    const CornerAnchor& corner = corners_[cIdx];

    // 2. Braking events (max 1 per corner per lap)
    if (corner.hasBrakeZone && !brakeAlertFired_[cIdx]) {
        const float distToGhostBrake = corner.brakeOnsetMeters - currentDistM;
        if (sample.brake > 0.10f && distToGhostBrake > 6.0f && distToGhostBrake < kMaxBrakeCheckWindowM) {
            brakeAlertFired_[cIdx] = true;
            return emit(CoachingEventCode::BrakeEarly, 2, distToGhostBrake, 1.5f);
        }
        const float distPastGhostBrake = currentDistM - corner.brakeOnsetMeters;
        if (distPastGhostBrake > 5.0f && distPastGhostBrake < 40.0f && sample.brake < 0.05f && sample.speedMs > 18.0f) {
            brakeAlertFired_[cIdx] = true;
            return emit(CoachingEventCode::BrakeLate, 3, distPastGhostBrake, 1.2f);
        }
    }

    // 3. Turn-in events (max 1 per corner per lap)
    if (corner.hasTurnInZone && !turnInAlertFired_[cIdx]) {
        const float distToGhostTurn = corner.turnInOnsetMeters - currentDistM;
        if (std::fabs(steerRateRadS) > 0.85f && std::fabs(sample.steeringWheelAngleRad) > 0.14f &&
            distToGhostTurn > 6.0f && distToGhostTurn < 40.0f) {
            turnInAlertFired_[cIdx] = true;
            return emit(CoachingEventCode::TurnInEarly, 2, distToGhostTurn, 1.4f);
        }
        const float distPastGhostTurn = currentDistM - corner.turnInOnsetMeters;
        if (distPastGhostTurn > 6.0f && distPastGhostTurn < 35.0f && std::fabs(sample.steeringWheelAngleRad) < 0.08f) {
            turnInAlertFired_[cIdx] = true;
            return emit(CoachingEventCode::TurnInLate, 2, distPastGhostTurn, 1.4f);
        }
    }

    // 4. Throttle events (max 1 per corner per lap)
    if (corner.hasThrottleZone && !throttleAlertFired_[cIdx]) {
        if (sample.throttle > 0.20f && corner.hasTurnInZone && corner.apexMeters > corner.turnInOnsetMeters &&
            currentDistM >= corner.turnInOnsetMeters && currentDistM < (corner.apexMeters - 3.0f)) {
            throttleAlertFired_[cIdx] = true;
            return emit(CoachingEventCode::ThrottleEarly, 2, corner.apexMeters - currentDistM, 1.5f);
        }
        const float distPastGhostThrottle = currentDistM - corner.throttleOnsetMeters;
        if (distPastGhostThrottle > 6.0f && distPastGhostThrottle < 45.0f && sample.throttle < 0.20f) {
            throttleAlertFired_[cIdx] = true;
            return emit(CoachingEventCode::ThrottleLate, 2, distPastGhostThrottle, 1.5f);
        }
    }

    return false;
}

} // namespace rb
