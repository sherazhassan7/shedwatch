// End-to-end tests of the software signal path with synthetic 50 Hz
// waveforms: samples -> frames -> RMS -> events/summaries.
//
// Timing note: Urms(1/2) uses a one-cycle window refreshed every 10 ms, so a
// step change is detected on the first window that contains it. Measured
// durations therefore differ from the synthetic truth by up to about one
// cycle (20 ms); tolerances below reflect that.
#include <math.h>
#include <unity.h>

#include "../support/waveform.h"

using namespace shedwatch;
using testsupport::Harness;
using testsupport::Segment;
using testsupport::WaveParams;

void setUp() {}
void tearDown() {}

void test_nominal_waveform_no_events_and_minute_summary() {
  WaveParams p;
  p.noise_mv = 3.0;
  Harness h(p);
  h.run({{61.0, 230.0}});
  TEST_ASSERT_EQUAL_UINT32(0, h.events.size());
  TEST_ASSERT_EQUAL_UINT32(1, h.summaries.size());
  const MinuteSummary& s = h.summaries[0];
  TEST_ASSERT_EQUAL_UINT32(300, s.windows_valid);
  TEST_ASSERT_EQUAL_UINT32(0, s.windows_invalid);
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 230.0f, s.v_mean);
  TEST_ASSERT_TRUE(s.v_max - s.v_min < 1.0f);
  TEST_ASSERT_FLOAT_WITHIN(0.02f, 50.0f, s.freq_hz);
}

void test_sag_detected_with_duration_and_depth() {
  Harness h;
  h.run({{1.0, 230.0}, {0.300, 180.0}, {2.0, 230.0}});
  TEST_ASSERT_EQUAL_UINT32(1, h.events.size());
  const VoltageEvent& e = h.events[0];
  TEST_ASSERT_EQUAL(EventType::Sag, e.type);
  TEST_ASSERT_UINT32_WITHIN(20, 300, e.durationMs());
  TEST_ASSERT_FLOAT_WITHIN(1.0f, 180.0f, e.min_rms_v);
  TEST_ASSERT_UINT64_WITHIN(20, 1000, e.start_ms);
}

void test_severe_sag_to_twenty_percent() {
  Harness h;
  h.run({{1.0, 230.0}, {0.500, 46.0}, {2.0, 230.0}});
  TEST_ASSERT_EQUAL_UINT32(1, h.events.size());
  TEST_ASSERT_EQUAL(EventType::Sag, h.events[0].type);
  TEST_ASSERT_FLOAT_WITHIN(1.0f, 46.0f, h.events[0].min_rms_v);
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 80.0f, depthPercent(h.events[0], 230.0f));
}

void test_complete_interruption_and_recovery() {
  WaveParams p;
  p.noise_mv = 3.0;
  Harness h(p);
  h.run({{1.0, 230.0}, {3.0, 0.0}, {2.0, 230.0}});
  TEST_ASSERT_EQUAL_UINT32(1, h.events.size());
  const VoltageEvent& e = h.events[0];
  TEST_ASSERT_EQUAL(EventType::Interruption, e.type);
  TEST_ASSERT_UINT32_WITHIN(30, 3000, e.durationMs());
  TEST_ASSERT_TRUE(e.min_rms_v < 2.0f);
  // A step change yields at most one window of apparent "sag" either side.
  TEST_ASSERT_TRUE(e.pre_event_sag_ms <= 20);
  TEST_ASSERT_TRUE(e.recovery_ms >= 0 && e.recovery_ms <= 20);
}

void test_interruption_spanning_many_summaries() {
  Harness h;
  h.run({{30.0, 230.0}, {150.0, 0.0}, {5.0, 231.0}});
  TEST_ASSERT_EQUAL_UINT32(1, h.events.size());
  TEST_ASSERT_UINT32_WITHIN(30, 150000, h.events[0].durationMs());
  TEST_ASSERT_EQUAL_STRING("sustained", durationCategory(EventType::Interruption, h.events[0].durationMs()));
  TEST_ASSERT_EQUAL_UINT32(3, h.summaries.size());
  // The minute fully inside the interruption reads ~0 V and has no frequency.
  TEST_ASSERT_TRUE(h.summaries[1].v_max < 1.0f);
  TEST_ASSERT_TRUE(isnan(h.summaries[1].freq_hz));
}

void test_dc_offset_drift_causes_no_event() {
  WaveParams p;
  Harness h(p);
  h.run({{2.0, 230.0}});
  h.source.params().fe.bias_mv = 1800.0;  // abrupt bias step (e.g. reference drift)
  h.run({{2.0, 230.0}});
  TEST_ASSERT_EQUAL_UINT32(0, h.events.size());
}

void test_measurement_noise_causes_no_false_events() {
  WaveParams p;
  p.noise_mv = 15.0;  // ~9 V RMS equivalent at the mains side
  Harness h(p);
  h.run({{20.0, 230.0}});
  h.finish();
  TEST_ASSERT_EQUAL_UINT32(0, h.events.size());
  TEST_ASSERT_EQUAL_UINT32(0, h.pipeline.detector().suppressedCount());
}

void test_front_end_disconnection_is_not_an_interruption() {
  Harness h;
  h.run({{1.0, 230.0}});
  for (int k = 0; k < 4000; ++k) h.pushRaw(0);  // ADC input at 0 mV: bias lost
  h.run({{2.0, 230.0}});
  h.finish();
  TEST_ASSERT_EQUAL_UINT32(0, h.events.size());
  TEST_ASSERT_TRUE(h.pipeline.cycleWindowsInvalid() >= 199);
}

void test_lost_samples_flag_open_event() {
  Harness h;
  h.run({{1.0, 230.0}, {0.5, 0.0}});
  h.skip(40);  // 20 ms of samples lost during the interruption
  h.run({{0.5, 0.0}, {2.0, 230.0}});
  TEST_ASSERT_EQUAL_UINT32(1, h.events.size());
  TEST_ASSERT_TRUE(h.events[0].flags & kEventDataGap);
  TEST_ASSERT_UINT32_WITHIN(40, 1020, h.events[0].durationMs());
}

void test_recovery_spanning_multiple_windows() {
  Harness h;
  // Supply returns at 60 % and ramps back to nominal over 1.5 s.
  h.run({{1.0, 230.0}, {2.0, 0.0}, {0.5, 140.0}, {0.5, 180.0}, {0.5, 205.0}, {2.0, 230.0}});
  TEST_ASSERT_EQUAL_UINT32(1, h.events.size());
  TEST_ASSERT_EQUAL(EventType::Interruption, h.events[0].type);
  TEST_ASSERT_INT32_WITHIN(30, 1500, h.events[0].recovery_ms);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_nominal_waveform_no_events_and_minute_summary);
  RUN_TEST(test_sag_detected_with_duration_and_depth);
  RUN_TEST(test_severe_sag_to_twenty_percent);
  RUN_TEST(test_complete_interruption_and_recovery);
  RUN_TEST(test_interruption_spanning_many_summaries);
  RUN_TEST(test_dc_offset_drift_causes_no_event);
  RUN_TEST(test_measurement_noise_causes_no_false_events);
  RUN_TEST(test_front_end_disconnection_is_not_an_interruption);
  RUN_TEST(test_lost_samples_flag_open_event);
  RUN_TEST(test_recovery_spanning_multiple_windows);
  return UNITY_END();
}
