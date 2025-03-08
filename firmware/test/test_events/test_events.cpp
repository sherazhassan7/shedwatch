// Unit tests for the event state machine (events.cpp), driven directly with
// RMS sequences so they are independent of the RMS estimator.
#include <unity.h>

#include <vector>

#include "events.h"

using namespace shedwatch;

namespace {

constexpr uint32_t kStep = 10;  // ms between Urms(1/2) updates at 50 Hz

struct Driver {
  EventDetector det;
  uint64_t t = 0;
  std::vector<VoltageEvent> out;

  explicit Driver(const EventThresholds& th = EventThresholds()) : det(th) {}

  void hold(float v, uint32_t ms, bool valid = true) {
    for (uint32_t k = 0; k < ms / kStep; ++k) {
      t += kStep;
      det.update(t, v, valid);
      collect();
    }
  }
  void collect() {
    VoltageEvent e;
    while (det.popEvent(e)) out.push_back(e);
  }
  void close() {
    det.forceClose(t);
    collect();
  }
};

}  // namespace

void setUp() {}
void tearDown() {}

void test_thresholds_default_valid_and_derived_levels() {
  EventThresholds th;
  TEST_ASSERT_TRUE(th.isValid());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 207.0f, th.sagStartV());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 211.6f, th.sagEndV());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 23.0f, th.interruptionStartV());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 27.6f, th.interruptionEndV());
  EventThresholds bad;
  bad.interruption_start_pu = 0.95f;
  TEST_ASSERT_FALSE(bad.isValid());
}

void test_nominal_supply_produces_no_events() {
  Driver d;
  d.hold(230.0f, 10000);
  d.hold(212.0f, 5000);  // low but above the sag threshold
  d.close();
  TEST_ASSERT_EQUAL_UINT32(0, d.out.size());
  TEST_ASSERT_EQUAL(VoltageState::Normal, d.det.state());
}

void test_sag_onset_continuation_termination() {
  Driver d;
  d.hold(230.0f, 1000);
  d.hold(185.0f, 300);
  TEST_ASSERT_EQUAL(VoltageState::Sag, d.det.state());
  d.hold(230.0f, 50);
  TEST_ASSERT_EQUAL(VoltageState::Restored, d.det.state());
  TEST_ASSERT_EQUAL_UINT32(0, d.out.size());  // released only after the hold period
  d.hold(230.0f, 1500);
  TEST_ASSERT_EQUAL(VoltageState::Normal, d.det.state());
  TEST_ASSERT_EQUAL_UINT32(1, d.out.size());
  const VoltageEvent& e = d.out[0];
  TEST_ASSERT_EQUAL(EventType::Sag, e.type);
  TEST_ASSERT_EQUAL_UINT32(300, e.durationMs());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 185.0f, e.min_rms_v);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 19.565f, depthPercent(e, 230.0f));
  TEST_ASSERT_EQUAL_INT32(-1, e.recovery_ms);
  TEST_ASSERT_EQUAL(EndReason::Recovered, e.end_reason);
  TEST_ASSERT_EQUAL_UINT32(1, e.sequence);
  TEST_ASSERT_EQUAL_STRING("instantaneous", durationCategory(e.type, e.durationMs()));
}

void test_sag_shorter_than_minimum_is_suppressed() {
  Driver d;
  d.hold(230.0f, 500);
  d.hold(190.0f, 10);  // one update below threshold
  d.hold(230.0f, 2000);
  TEST_ASSERT_EQUAL_UINT32(0, d.out.size());
  TEST_ASSERT_EQUAL_UINT32(1, d.det.suppressedCount());
}

void test_hysteresis_prevents_chatter() {
  Driver d;
  d.hold(230.0f, 500);
  // Oscillates between 206 V (below start) and 210 V (inside the hysteresis
  // band, below 211.6 V): one continuous sag, not many.
  for (int k = 0; k < 50; ++k) {
    d.hold(206.0f, 20);
    d.hold(210.0f, 20);
  }
  d.hold(230.0f, 2000);
  TEST_ASSERT_EQUAL_UINT32(1, d.out.size());
  TEST_ASSERT_EQUAL_UINT32(2000, d.out[0].durationMs());
}

void test_interruption_with_immediate_recovery() {
  Driver d;
  d.hold(230.0f, 1000);
  d.hold(0.5f, 5000);
  d.hold(229.0f, 2000);
  TEST_ASSERT_EQUAL_UINT32(1, d.out.size());
  const VoltageEvent& e = d.out[0];
  TEST_ASSERT_EQUAL(EventType::Interruption, e.type);
  TEST_ASSERT_EQUAL_UINT32(5000, e.durationMs());
  TEST_ASSERT_EQUAL_UINT32(0, e.pre_event_sag_ms);
  TEST_ASSERT_EQUAL_INT32(0, e.recovery_ms);
  TEST_ASSERT_EQUAL_STRING("temporary", durationCategory(e.type, e.durationMs()));
}

void test_sag_escalating_to_interruption_is_one_event() {
  Driver d;
  d.hold(230.0f, 1000);
  d.hold(170.0f, 800);   // sag phase
  d.hold(2.0f, 120000);  // supply lost for 2 min
  d.hold(230.0f, 2000);
  TEST_ASSERT_EQUAL_UINT32(1, d.out.size());
  const VoltageEvent& e = d.out[0];
  TEST_ASSERT_EQUAL(EventType::Interruption, e.type);
  TEST_ASSERT_EQUAL_UINT32(800, e.pre_event_sag_ms);
  TEST_ASSERT_EQUAL_UINT32(120000, e.durationMs());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 2.0f, e.min_rms_v);
  TEST_ASSERT_EQUAL_STRING("sustained", durationCategory(e.type, e.durationMs()));
}

void test_delayed_recovery_is_measured() {
  Driver d;
  d.hold(230.0f, 1000);
  d.hold(0.0f, 3000);
  d.hold(195.0f, 2500);  // supply back but depressed (e.g. cold-load pickup)
  d.hold(228.0f, 2000);
  TEST_ASSERT_EQUAL_UINT32(1, d.out.size());
  TEST_ASSERT_EQUAL(EventType::Interruption, d.out[0].type);
  TEST_ASSERT_EQUAL_INT32(2500, d.out[0].recovery_ms);
  TEST_ASSERT_FALSE(d.out[0].flags & kEventRecoveryIncomplete);
}

void test_recovery_timeout_yields_post_interruption_sag() {
  Driver d;
  d.hold(230.0f, 1000);
  d.hold(0.0f, 10000);
  const uint64_t restored_at = d.t + kStep;
  d.hold(190.0f, 90000);  // stays below 211.6 V for 90 s
  d.hold(230.0f, 2000);
  TEST_ASSERT_EQUAL_UINT32(2, d.out.size());
  const VoltageEvent& intr = d.out[0];
  const VoltageEvent& sag = d.out[1];
  TEST_ASSERT_EQUAL(EventType::Interruption, intr.type);
  TEST_ASSERT_EQUAL(EndReason::RecoveryTimeout, intr.end_reason);
  TEST_ASSERT_TRUE(intr.flags & kEventRecoveryIncomplete);
  TEST_ASSERT_EQUAL_INT32(-1, intr.recovery_ms);
  TEST_ASSERT_EQUAL(EventType::Sag, sag.type);
  TEST_ASSERT_TRUE(sag.flags & kEventPostInterruption);
  TEST_ASSERT_EQUAL_UINT64(restored_at, sag.start_ms);
  TEST_ASSERT_EQUAL_UINT32(90000, sag.durationMs());
  TEST_ASSERT_EQUAL_STRING("long_duration", durationCategory(sag.type, sag.durationMs()));
  TEST_ASSERT_EQUAL_UINT32(intr.sequence + 1, sag.sequence);
}

void test_reinterruption_before_recovery_supersedes() {
  Driver d;
  d.hold(230.0f, 1000);
  d.hold(0.0f, 2000);
  d.hold(120.0f, 200);  // brief partial restoration (e.g. reclose attempt)
  d.hold(0.0f, 4000);
  d.hold(230.0f, 2000);
  TEST_ASSERT_EQUAL_UINT32(2, d.out.size());
  TEST_ASSERT_EQUAL(EndReason::Superseded, d.out[0].end_reason);
  TEST_ASSERT_TRUE(d.out[0].flags & kEventRecoveryIncomplete);
  TEST_ASSERT_EQUAL(EventType::Interruption, d.out[1].type);
  TEST_ASSERT_EQUAL_UINT32(4000, d.out[1].durationMs());
}

void test_new_event_during_hold_releases_previous() {
  Driver d;
  d.hold(230.0f, 1000);
  d.hold(190.0f, 100);
  d.hold(230.0f, 300);  // inside the 1 s hold
  d.hold(180.0f, 100);
  TEST_ASSERT_EQUAL_UINT32(1, d.out.size());
  TEST_ASSERT_EQUAL_UINT32(100, d.out[0].durationMs());
  TEST_ASSERT_EQUAL(VoltageState::Sag, d.det.state());
  d.hold(230.0f, 2000);
  TEST_ASSERT_EQUAL_UINT32(2, d.out.size());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 180.0f, d.out[1].min_rms_v);
}

void test_invalid_updates_flag_event_without_changing_state() {
  Driver d;
  d.hold(230.0f, 1000);
  d.hold(185.0f, 100);
  d.hold(0.0f, 50, /*valid=*/false);  // invalid windows read as 0 V must be ignored
  TEST_ASSERT_EQUAL(VoltageState::Sag, d.det.state());
  d.hold(185.0f, 100);
  d.hold(230.0f, 2000);
  TEST_ASSERT_EQUAL_UINT32(1, d.out.size());
  TEST_ASSERT_EQUAL(EventType::Sag, d.out[0].type);
  TEST_ASSERT_TRUE(d.out[0].flags & kEventInvalidData);
  TEST_ASSERT_EQUAL_UINT32(5, d.out[0].invalid_updates);
}

void test_invalid_updates_alone_open_no_event() {
  Driver d;
  d.hold(230.0f, 500);
  d.hold(0.0f, 5000, /*valid=*/false);
  d.hold(230.0f, 500);
  TEST_ASSERT_EQUAL_UINT32(0, d.out.size());
  TEST_ASSERT_EQUAL(VoltageState::Normal, d.det.state());
}

void test_brief_drop_below_interruption_threshold_is_reported_as_sag() {
  Driver d;
  d.hold(230.0f, 1000);
  d.hold(150.0f, 40);
  d.hold(15.0f, 10);  // one update below 23 V: shorter than the 20 ms minimum
  d.hold(150.0f, 40);
  d.hold(230.0f, 2000);
  TEST_ASSERT_EQUAL_UINT32(1, d.out.size());
  TEST_ASSERT_EQUAL(EventType::Sag, d.out[0].type);
  TEST_ASSERT_TRUE(d.out[0].flags & kEventReclassified);
  TEST_ASSERT_EQUAL_UINT32(90, d.out[0].durationMs());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 15.0f, d.out[0].min_rms_v);
}

void test_force_close_truncates_open_interruption() {
  Driver d;
  d.hold(230.0f, 1000);
  d.hold(0.0f, 30000);
  d.close();
  TEST_ASSERT_EQUAL_UINT32(1, d.out.size());
  TEST_ASSERT_EQUAL(EndReason::Shutdown, d.out[0].end_reason);
  TEST_ASSERT_TRUE(d.out[0].flags & kEventTruncated);
  TEST_ASSERT_EQUAL_UINT32(29990, d.out[0].durationMs());
}

void test_event_spanning_many_windows_tracks_minimum() {
  Driver d;
  d.hold(230.0f, 500);
  for (int v = 200; v >= 150; v -= 5) d.hold(static_cast<float>(v), 100);
  for (int v = 150; v <= 205; v += 5) d.hold(static_cast<float>(v), 100);
  d.hold(230.0f, 2000);
  TEST_ASSERT_EQUAL_UINT32(1, d.out.size());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 150.0f, d.out[0].min_rms_v);
  TEST_ASSERT_EQUAL_UINT32(2300, d.out[0].durationMs());
  TEST_ASSERT_EQUAL_STRING("momentary", durationCategory(EventType::Sag, d.out[0].durationMs()));
}

void test_duration_categories_ieee1159_boundaries() {
  TEST_ASSERT_EQUAL_STRING("below_half_cycle", durationCategory(EventType::Sag, 5));
  TEST_ASSERT_EQUAL_STRING("instantaneous", durationCategory(EventType::Sag, 600));
  TEST_ASSERT_EQUAL_STRING("momentary", durationCategory(EventType::Sag, 601));
  TEST_ASSERT_EQUAL_STRING("temporary", durationCategory(EventType::Sag, 3001));
  TEST_ASSERT_EQUAL_STRING("long_duration", durationCategory(EventType::Sag, 60001));
  TEST_ASSERT_EQUAL_STRING("momentary", durationCategory(EventType::Interruption, 3000));
  TEST_ASSERT_EQUAL_STRING("temporary", durationCategory(EventType::Interruption, 60000));
  TEST_ASSERT_EQUAL_STRING("sustained", durationCategory(EventType::Interruption, 60001));
}

void test_sequence_numbers_are_contiguous() {
  Driver d;
  for (int k = 0; k < 5; ++k) {
    d.hold(230.0f, 2000);
    d.hold(180.0f, 100);
  }
  d.hold(230.0f, 2000);
  TEST_ASSERT_EQUAL_UINT32(5, d.out.size());
  for (uint32_t k = 0; k < 5; ++k) TEST_ASSERT_EQUAL_UINT32(k + 1, d.out[k].sequence);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_thresholds_default_valid_and_derived_levels);
  RUN_TEST(test_nominal_supply_produces_no_events);
  RUN_TEST(test_sag_onset_continuation_termination);
  RUN_TEST(test_sag_shorter_than_minimum_is_suppressed);
  RUN_TEST(test_hysteresis_prevents_chatter);
  RUN_TEST(test_interruption_with_immediate_recovery);
  RUN_TEST(test_sag_escalating_to_interruption_is_one_event);
  RUN_TEST(test_delayed_recovery_is_measured);
  RUN_TEST(test_recovery_timeout_yields_post_interruption_sag);
  RUN_TEST(test_reinterruption_before_recovery_supersedes);
  RUN_TEST(test_new_event_during_hold_releases_previous);
  RUN_TEST(test_invalid_updates_flag_event_without_changing_state);
  RUN_TEST(test_invalid_updates_alone_open_no_event);
  RUN_TEST(test_brief_drop_below_interruption_threshold_is_reported_as_sag);
  RUN_TEST(test_force_close_truncates_open_interruption);
  RUN_TEST(test_event_spanning_many_windows_tracks_minimum);
  RUN_TEST(test_duration_categories_ieee1159_boundaries);
  RUN_TEST(test_sequence_numbers_are_contiguous);
  return UNITY_END();
}
