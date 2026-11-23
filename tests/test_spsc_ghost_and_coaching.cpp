#include "analysis/coaching_engine.hpp"
#include "analysis/ghost_manager.hpp"
#include "core/atomic_snapshot.hpp"
#include "core/spsc_queue.hpp"
#include "core/telemetry_pipeline.hpp"
#include "test_telemetry_fixtures.hpp"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <cstdlib>
#include <new>
#include <thread>
#include <vector>

namespace {

std::atomic<bool> gTrackAllocs{false};
std::atomic<size_t> gAllocCount{0};

} // namespace

// Global operator new hook used ONLY to assert zero heap allocations in the 60 Hz hot path.
void* operator new(std::size_t sz) {
    if (gTrackAllocs.load(std::memory_order_relaxed)) {
        gAllocCount.fetch_add(1, std::memory_order_relaxed);
    }
    if (void* p = std::malloc(sz == 0 ? 1 : sz)) return p;
    throw std::bad_alloc();
}

void operator delete(void* p) noexcept {
    std::free(p);
}

void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}

namespace {

rb::GhostManager BuildSimpleCornerGhost(float trackLenM) {
    rb::GhostManager gm;
    std::vector<rb::GhostSample> samples;
    // 1000m track: straight 0..200m, brake 200..300m, turn-in 260..380m (apex 320m), throttle 340..600m
    // Plus second corner: brake 650..730m, turn-in 700..800m (apex 750m), throttle 770..900m
    for (int m = 0; m < 1000; m += 5) {
        const float pct = static_cast<float>(m) / trackLenM;
        rb::GhostSample s{};
        s.lapDistPct = pct;
        s.lapDistMeters = static_cast<float>(m);
        s.elapsedTimeSec = static_cast<float>(m) / 30.0f;
        s.speedMs = 38.0f;
        s.throttle = 1.0f;
        s.brake = 0.0f;

        if (m >= 200 && m <= 300) {
            s.brake = 0.75f;
            s.throttle = 0.0f;
            s.speedMs = 38.0f - 0.16f * static_cast<float>(m - 200);
        }
        if (m >= 260 && m <= 380) {
            s.steerAngleRad = 0.45f;
            s.latAccelMs2 = 9.5f;
            if (m > 300 && m < 340) {
                s.throttle = 0.0f;
                s.speedMs = 22.0f + 0.12f * static_cast<float>(m - 300);
            }
        }
        if (m >= 340 && m <= 420) {
            s.throttle = 0.65f;
        }

        // Second corner
        if (m >= 650 && m <= 730) {
            s.brake = 0.72f;
            s.throttle = 0.0f;
            s.speedMs = 36.0f - 0.15f * static_cast<float>(m - 650);
        }
        if (m >= 700 && m <= 800) {
            s.steerAngleRad = 0.40f;
            s.latAccelMs2 = 8.5f;
            if (m > 730 && m < 770) {
                s.throttle = 0.0f;
            }
        }
        if (m >= 770 && m <= 850) {
            s.throttle = 0.60f;
        }

        samples.push_back(s);
    }
    REQUIRE(gm.SetActiveGhost(191, 35.0f, samples).has_value());
    return gm;
}

} // namespace

TEST_CASE("SPSCQueue and TripleBuffer maintain lock-free integrity under multi-threaded load", "[phase5][lockfree]") {
    rb::SPSCQueue<uint64_t, 1024> q;
    rb::TripleBuffer<rb::TelemetrySnapshot> tb;

    constexpr uint64_t kCount = 50000;
    std::atomic<bool> producerDone{false};

    std::thread prod([&]() {
        for (uint64_t i = 1; i <= kCount; ++i) {
            while (!q.push(i)) {
                std::this_thread::yield();
            }
            rb::TelemetrySnapshot s{};
            s.tickNumber = i;
            s.speedMs = static_cast<float>(i);
            s.deltaToGhostSec = static_cast<float>(i) * 0.001f;
            tb.Publish(s);
        }
        producerDone.store(true, std::memory_order_release);
    });

    uint64_t expected = 1;
    uint64_t lastSnapTick = 0;
    while (expected <= kCount) {
        uint64_t val = 0;
        if (q.pop(val)) {
            REQUIRE(val == expected);
            ++expected;
        }
        const auto snap = tb.ReadLatest();
        // Verify no torn read (speedMs always equals tickNumber)
        REQUIRE(snap.speedMs == static_cast<float>(snap.tickNumber));
        REQUIRE(snap.tickNumber >= lastSnapTick);
        lastSnapTick = snap.tickNumber;
    }

    prod.join();
    REQUIRE(producerDone.load());
}

TEST_CASE("CoachingEngine hot path executes 10,000 ticks with ZERO heap allocations", "[phase5][guardrail][zero-alloc]") {
    constexpr float kLen = 1000.0f;
    const auto ghost = BuildSimpleCornerGhost(kLen);

    rb::CoachingEngine engine;
    engine.RebuildCornerMapFromGhost(ghost, kLen);
    REQUIRE(engine.CornerCount() >= 2);

    rb::SPSCQueue<rb::TelemetrySample, 1024> sampleQueue;
    rb::SPSCQueue<rb::CoachingEvent, 128> eventQueue;
    rb::TripleBuffer<rb::TelemetrySnapshot> publisher;

    gAllocCount.store(0, std::memory_order_relaxed);
    gTrackAllocs.store(true, std::memory_order_release);

    for (int tick = 0; tick < 10000; ++tick) {
        rb::TelemetrySample s{};
        s.tickCount = static_cast<uint64_t>(tick);
        s.sessionTimeSec = static_cast<double>(tick) / 60.0;
        s.lap = 1;
        s.lapDistPct = static_cast<float>(tick % 600) / 600.0f;
        s.lapDistMeters = s.lapDistPct * kLen;
        s.speedMs = 30.0f;
        s.brake = (s.lapDistMeters >= 190.0f && s.lapDistMeters <= 250.0f) ? 0.8f : 0.0f;
        s.throttle = 0.5f;
        s.onTrack = true;

        REQUIRE(sampleQueue.push(s));
        rb::TelemetrySample popped{};
        REQUIRE(sampleQueue.pop(popped));

        rb::CoachingEvent evt{};
        if (engine.ProcessSample(popped, ghost, kLen, evt)) {
            (void)eventQueue.push(evt);
        }

        rb::TelemetrySnapshot snap{};
        snap.tickNumber = popped.tickCount;
        snap.speedMs = popped.speedMs;
        publisher.Publish(snap);
        (void)publisher.ReadLatest();

        rb::CoachingEvent drain{};
        (void)eventQueue.pop(drain);
    }

    gTrackAllocs.store(false, std::memory_order_release);
    REQUIRE(gAllocCount.load(std::memory_order_acquire) == 0);
}

TEST_CASE("CoachingEngine detects all 6 kinematic events, ABS intrusion >0.25s, and debounces per corner", "[phase5][coaching]") {
    constexpr float kLen = 1000.0f;
    const auto ghost = BuildSimpleCornerGhost(kLen);

    auto makeSample = [&](float distM, double tSec, float brake, float throttle, float steerRad, bool absOn) {
        rb::TelemetrySample s{};
        s.sessionTimeSec = tSec;
        s.lap = 1;
        s.lapDistPct = distM / kLen;
        s.lapDistMeters = distM;
        s.speedMs = 32.0f;
        s.brake = brake;
        s.throttle = throttle;
        s.steeringWheelAngleRad = steerRad;
        s.brakeAbsActive = absOn;
        s.onTrack = true;
        return s;
    };

    // 1. BrakeEarly (>6m before 200m) + debounce (second sample in same corner must NOT re-fire BrakeEarly)
    {
        rb::CoachingEngine eng;
        eng.RebuildCornerMapFromGhost(ghost, kLen);
        rb::CoachingEvent evt{};
        REQUIRE(eng.ProcessSample(makeSample(185.0f, 1.0, 0.25f, 0.0f, 0.0f, false), ghost, kLen, evt));
        REQUIRE(evt.code == rb::CoachingEventCode::BrakeEarly);
        REQUIRE_FALSE(eng.ProcessSample(makeSample(188.0f, 1.05, 0.45f, 0.0f, 0.0f, false), ghost, kLen, evt));

        // Advancing to corner 2 resets debounce and allows new braking event in corner 2 (ghost brake at 650m)
        REQUIRE(eng.ProcessSample(makeSample(638.0f, 5.0, 0.25f, 0.0f, 0.0f, false), ghost, kLen, evt));
        REQUIRE(evt.code == rb::CoachingEventCode::BrakeEarly);
    }

    // 2. BrakeLate (>5m after 200m with <5% brake)
    {
        rb::CoachingEngine eng;
        eng.RebuildCornerMapFromGhost(ghost, kLen);
        rb::CoachingEvent evt{};
        REQUIRE(eng.ProcessSample(makeSample(208.0f, 1.0, 0.0f, 0.0f, 0.0f, false), ghost, kLen, evt));
        REQUIRE(evt.code == rb::CoachingEventCode::BrakeLate);
    }

    // 3. TurnInEarly (sharp steer rate >6m before 260m)
    {
        rb::CoachingEngine eng;
        eng.RebuildCornerMapFromGhost(ghost, kLen);
        rb::CoachingEvent evt{};
        (void)eng.ProcessSample(makeSample(244.0f, 1.00, 0.5f, 0.0f, 0.00f, false), ghost, kLen, evt);
        REQUIRE(eng.ProcessSample(makeSample(245.0f, 1.02, 0.5f, 0.0f, 0.22f, false), ghost, kLen, evt));
        REQUIRE(evt.code == rb::CoachingEventCode::TurnInEarly);
    }

    // 4. TurnInLate (>6m after 260m with centered wheel)
    {
        rb::CoachingEngine eng;
        eng.RebuildCornerMapFromGhost(ghost, kLen);
        rb::CoachingEvent evt{};
        REQUIRE(eng.ProcessSample(makeSample(270.0f, 1.0, 0.3f, 0.0f, 0.02f, false), ghost, kLen, evt));
        REQUIRE(evt.code == rb::CoachingEventCode::TurnInLate);
    }

    // 5. ThrottleEarly (>20% before apex 320m after turn-in 260m)
    {
        rb::CoachingEngine eng;
        eng.RebuildCornerMapFromGhost(ghost, kLen);
        rb::CoachingEvent evt{};
        REQUIRE(eng.ProcessSample(makeSample(285.0f, 1.0, 0.0f, 0.35f, 0.35f, false), ghost, kLen, evt));
        REQUIRE(evt.code == rb::CoachingEventCode::ThrottleEarly);
    }

    // 6. ThrottleLate (>6m after 340m with <20% throttle)
    {
        rb::CoachingEngine eng;
        eng.RebuildCornerMapFromGhost(ghost, kLen);
        rb::CoachingEvent evt{};
        REQUIRE(eng.ProcessSample(makeSample(352.0f, 1.0, 0.0f, 0.05f, 0.20f, false), ghost, kLen, evt));
        REQUIRE(evt.code == rb::CoachingEventCode::ThrottleLate);
    }

    // 7. ABS Intrusion (>0.25s at 100% brake with BrakeABSactive)
    {
        rb::CoachingEngine eng;
        eng.RebuildCornerMapFromGhost(ghost, kLen);
        rb::CoachingEvent evt{};
        REQUIRE_FALSE(eng.ProcessSample(makeSample(100.0f, 1.00, 1.0f, 0.0f, 0.0f, true), ghost, kLen, evt));
        REQUIRE_FALSE(eng.ProcessSample(makeSample(103.0f, 1.15, 1.0f, 0.0f, 0.0f, true), ghost, kLen, evt));
        REQUIRE(eng.ProcessSample(makeSample(106.0f, 1.28, 1.0f, 0.0f, 0.0f, true), ghost, kLen, evt));
        REQUIRE(evt.code == rb::CoachingEventCode::AbsAbuse);
    }
}

TEST_CASE("TelemetryPipeline runs end-to-end 60Hz producer/consumer without dropping snapshots", "[phase5][pipeline]") {
    auto src = std::make_unique<rb::test_fixtures::TestTelemetryFixtureSource>(rb::test_fixtures::FixtureProfile::AbsAbuseAndLateBrakeLap, 191, 3660.0f);

    rb::TelemetryPipeline pipeline;
    pipeline.Start(std::move(src));

    // Wait briefly for samples to flow through Thread 1 -> SPSC -> Thread 2 -> TripleBuffer
    rb::TelemetrySnapshot snap{};
    for (int i = 0; i < 100; ++i) {
        snap = pipeline.ReadLatestSnapshot();
        if (snap.tickNumber > 100) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    REQUIRE(snap.connected);
    REQUIRE(snap.tickNumber > 0);
    REQUIRE(pipeline.DroppedSampleCount() == 0);

    pipeline.Stop();
}
