// Unit tests for RMS estimation (rms.cpp), independent of the event logic.
#include <math.h>
#include <unity.h>

#include "../support/waveform.h"
#include "rms.h"
#include "sampler.h"

using namespace shedwatch;
using testsupport::WaveParams;
using testsupport::WaveSource;

namespace {

const WindowLimits kCycleLimits = WindowLimits::forSamples(cfg::kSamplesPerCycle);

// RMS over `cycles` nominal cycles of a steady waveform.
RmsResult rmsOf(WaveSource& src, double rms_v, uint32_t cycles, const RmsCalibration& cal = RmsCalibration(),
                uint64_t first_index = 0) {
  const uint32_t n = cycles * cfg::kSamplesPerCycle;
  static uint16_t buf[4000];
  src.fill(buf, n, first_index, rms_v);
  WindowStats w;
  accumulateSamples(buf, n, cfg::kAdcClipLowMv, cfg::kAdcClipHighMv, w);
  return computeRms(w, cal, WindowLimits::forSamples(n));
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_nominal_230v_single_cycle() {
  WaveSource src;
  const RmsResult r = rmsOf(src, 230.0, 1);
  TEST_ASSERT_TRUE(r.valid);
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 230.0f, r.rms_v);  // 1 mV quantisation only
  TEST_ASSERT_FLOAT_WITHIN(2.0f, 1650.0f, r.mean_mv);
}

void test_reduced_amplitude_180v() {
  WaveSource src;
  const RmsResult r = rmsOf(src, 180.0, 1);
  TEST_ASSERT_TRUE(r.valid);
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 180.0f, r.rms_v);
}

void test_severe_reduction_40v() {
  WaveSource src;
  const RmsResult r = rmsOf(src, 40.0, 1);
  TEST_ASSERT_TRUE(r.valid);
  TEST_ASSERT_FLOAT_WITHIN(0.6f, 40.0f, r.rms_v);
}

void test_complete_interruption_reads_zero_and_is_valid() {
  WaveSource src;
  const RmsResult r = rmsOf(src, 0.0, 1);
  // Bias present, no AC: a genuine interruption, not a front-end fault.
  TEST_ASSERT_TRUE(r.valid);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, r.rms_v);
}

void test_dc_offset_is_removed() {
  WaveParams lo;
  lo.fe.bias_mv = 1500.0;
  WaveParams hi;
  hi.fe.bias_mv = 1800.0;
  WaveSource a(lo), b(hi);
  const RmsResult ra = rmsOf(a, 230.0, 10);
  const RmsResult rb = rmsOf(b, 230.0, 10);
  TEST_ASSERT_TRUE(ra.valid);
  TEST_ASSERT_TRUE(rb.valid);
  TEST_ASSERT_FLOAT_WITHIN(0.3f, ra.rms_v, rb.rms_v);
  TEST_ASSERT_FLOAT_WITHIN(2.0f, 1500.0f, ra.mean_mv);
  TEST_ASSERT_FLOAT_WITHIN(2.0f, 1800.0f, rb.mean_mv);
}

void test_noise_floor_removed_in_quadrature() {
  WaveParams p;
  p.noise_mv = 8.0;
  WaveSource src(p);
  RmsCalibration none;
  none.noise_floor_mv = 0.0f;
  RmsCalibration matched;
  matched.noise_floor_mv = 8.0f;
  // Zero-voltage window over 10 cycles: noise alone.
  const RmsResult raw = rmsOf(src, 0.0, 10, none);
  const RmsResult corrected = rmsOf(src, 0.0, 10, matched, 400);
  TEST_ASSERT_FLOAT_WITHIN(1.0f, 8.0f * cfg::kDefaultGainVPerMv, raw.rms_v);  // ~4.6 V of "voltage" from noise
  TEST_ASSERT_TRUE(corrected.rms_v < 1.5f);
  // At nominal voltage, noise contributes negligibly either way.
  const RmsResult nominal = rmsOf(src, 230.0, 10, matched, 800);
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 230.0f, nominal.rms_v);
}

void test_constant_input_has_exactly_zero_variance() {
  uint16_t buf[cfg::kSamplesPerCycle];
  for (auto& x : buf) x = 1651;
  WindowStats w;
  accumulateSamples(buf, cfg::kSamplesPerCycle, cfg::kAdcClipLowMv, cfg::kAdcClipHighMv, w);
  RmsCalibration cal;
  cal.noise_floor_mv = 0.0f;
  const RmsResult r = computeRms(w, cal, kCycleLimits);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, r.ac_rms_mv);
  TEST_ASSERT_EQUAL_FLOAT(1651.0f, r.mean_mv);
}

void test_empty_window_is_invalid() {
  WindowStats w;
  const RmsResult r = computeRms(w, RmsCalibration(), kCycleLimits);
  TEST_ASSERT_FALSE(r.valid);
  TEST_ASSERT_TRUE(r.flags & kRmsEmpty);
}

void test_wrong_length_window_is_invalid() {
  WaveSource src;
  uint16_t buf[cfg::kSamplesPerCycle];
  src.fill(buf, 30, 0, 230.0);
  WindowStats w;
  accumulateSamples(buf, 30, cfg::kAdcClipLowMv, cfg::kAdcClipHighMv, w);
  const RmsResult r = computeRms(w, RmsCalibration(), kCycleLimits);
  TEST_ASSERT_FALSE(r.valid);
  TEST_ASSERT_TRUE(r.flags & kRmsWrongLength);
}

void test_missing_bias_is_a_fault_not_an_interruption() {
  // Disconnected front end: ADC reads ~0 mV. Must not be reported as 0 V.
  uint16_t buf[cfg::kSamplesPerCycle] = {0};
  WindowStats w;
  accumulateSamples(buf, cfg::kSamplesPerCycle, cfg::kAdcClipLowMv, cfg::kAdcClipHighMv, w);
  const RmsResult r = computeRms(w, RmsCalibration(), kCycleLimits);
  TEST_ASSERT_FALSE(r.valid);
  TEST_ASSERT_TRUE(r.flags & kRmsBiasOutOfRange);
}

void test_overvoltage_clipping_is_flagged_but_valid() {
  WaveSource src;
  const RmsResult r = rmsOf(src, 400.0, 1);  // peaks beyond the linear ADC range
  TEST_ASSERT_TRUE(r.valid);
  TEST_ASSERT_TRUE(r.flags & kRmsClipped);
}

void test_invalid_frame_propagates() {
  WaveSource src;
  uint16_t buf[cfg::kSamplesPerCycle];
  src.fill(buf, cfg::kSamplesPerCycle, 0, 230.0);
  WindowStats w;
  accumulateSamples(buf, cfg::kSamplesPerCycle, cfg::kAdcClipLowMv, cfg::kAdcClipHighMv, w);
  w.frame_flags = kFrameAdcError;
  const RmsResult r = computeRms(w, RmsCalibration(), kCycleLimits);
  TEST_ASSERT_FALSE(r.valid);
  TEST_ASSERT_TRUE(r.flags & kRmsFrameFault);
}

void test_invalid_calibration_rejected() {
  WaveSource src;
  RmsCalibration bad;
  bad.gain_v_per_mv = -1.0f;
  TEST_ASSERT_FALSE(bad.isValid());
  const RmsResult r = rmsOf(src, 230.0, 1, bad);
  TEST_ASSERT_FALSE(r.valid);
  TEST_ASSERT_TRUE(r.flags & kRmsBadCalibration);
}

void test_quadratic_calibration_term() {
  RmsCalibration cal;
  cal.gain_v_per_mv = 0.4f;
  cal.quadratic_v_per_mv2 = 1e-5f;
  TEST_ASSERT_TRUE(cal.isValid());
  TEST_ASSERT_FLOAT_WITHIN(1e-3f, 0.4f * 500.0f + 1e-5f * 250000.0f, cal.apply(500.0f));
}

void test_off_nominal_frequency_error_is_bounded() {
  // Windows are fixed at 40 samples, so at 49.5 Hz a window covers 0.99 cycle.
  // Worst case over phase must stay well inside the 2 % hysteresis band.
  float worst = 0.0f;
  for (int k = 0; k < 16; ++k) {
    WaveParams p;
    p.freq_hz = 49.5;
    p.phase_rad = k * testsupport::kPi / 8.0;
    WaveSource src(p);
    const RmsResult r = rmsOf(src, 230.0, 1);
    const float err = fabsf(r.rms_v - 230.0f) / 230.0f;
    if (err > worst) worst = err;
  }
  TEST_ASSERT_TRUE(worst < 0.01f);
}

void test_true_rms_includes_harmonics() {
  WaveParams p;
  p.third_harmonic_pu = 0.10;
  WaveSource src(p);
  const RmsResult r = rmsOf(src, 200.0, 10);
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 200.0f * sqrtf(1.0f + 0.01f), r.rms_v);
}

void test_half_cycle_tracker_refreshes_every_half_cycle() {
  WaveSource src;
  HalfCycleRmsTracker tracker(RmsCalibration(), kCycleLimits);
  uint16_t buf[cfg::kSamplesPerHalfCycle];
  int outputs = 0;
  RmsResult r;
  for (uint64_t k = 0; k < 10; ++k) {
    src.fill(buf, cfg::kSamplesPerHalfCycle, k * cfg::kSamplesPerHalfCycle, 230.0);
    WindowStats half;
    accumulateSamples(buf, cfg::kSamplesPerHalfCycle, cfg::kAdcClipLowMv, cfg::kAdcClipHighMv, half);
    if (tracker.push(half, false, r)) {
      ++outputs;
      TEST_ASSERT_FLOAT_WITHIN(0.5f, 230.0f, r.rms_v);
    }
  }
  TEST_ASSERT_EQUAL_INT(9, outputs);  // first half-cycle only primes the window
}

void test_half_cycle_tracker_restarts_after_gap() {
  WaveSource src;
  HalfCycleRmsTracker tracker(RmsCalibration(), kCycleLimits);
  uint16_t buf[cfg::kSamplesPerHalfCycle];
  WindowStats half;
  src.fill(buf, cfg::kSamplesPerHalfCycle, 0, 230.0);
  accumulateSamples(buf, cfg::kSamplesPerHalfCycle, cfg::kAdcClipLowMv, cfg::kAdcClipHighMv, half);
  RmsResult r;
  TEST_ASSERT_FALSE(tracker.push(half, false, r));
  TEST_ASSERT_TRUE(tracker.push(half, false, r));
  TEST_ASSERT_FALSE(tracker.push(half, true, r));  // gap: window must not straddle it
  TEST_ASSERT_TRUE(tracker.push(half, false, r));
}

void test_aggregate_tracker_ten_cycles_and_gap_taint() {
  WaveSource src;
  AggregateRmsTracker agg(RmsCalibration(), WindowLimits::forSamples(400));
  uint16_t buf[cfg::kSamplesPerHalfCycle];
  RmsResult r;
  int produced = 0;
  for (uint64_t k = 0; k < 40; ++k) {
    src.fill(buf, cfg::kSamplesPerHalfCycle, k * cfg::kSamplesPerHalfCycle, 220.0);
    WindowStats half;
    accumulateSamples(buf, cfg::kSamplesPerHalfCycle, cfg::kAdcClipLowMv, cfg::kAdcClipHighMv, half);
    const bool gap = (k == 25);
    if (agg.push(half, gap, r)) {
      ++produced;
      if (produced == 1) {
        TEST_ASSERT_TRUE(r.valid);
        TEST_ASSERT_FLOAT_WITHIN(0.3f, 220.0f, r.rms_v);
      } else {
        TEST_ASSERT_FALSE(r.valid);  // second window contained the gap
      }
    }
  }
  TEST_ASSERT_EQUAL_INT(2, produced);
}

void test_frequency_estimator_tracks_off_nominal() {
  const double freqs[] = {49.5, 50.0, 50.3};
  for (double f : freqs) {
    WaveParams p;
    p.freq_hz = f;
    p.noise_mv = 2.0;
    WaveSource src(p);
    FrequencyEstimator fe(cfg::kSampleRateHz, cfg::kZeroCrossHysteresisMv);
    fe.setReference(1650.0f);
    uint16_t buf[400];
    src.fill(buf, 400, 0, 230.0);
    fe.push(buf, 400, 0);
    float hz = 0.0f;
    TEST_ASSERT_TRUE(fe.estimate(hz));
    TEST_ASSERT_FLOAT_WITHIN(0.02f, static_cast<float>(f), hz);
  }
}

void test_frequency_estimator_no_signal() {
  WaveSource src;
  FrequencyEstimator fe(cfg::kSampleRateHz, cfg::kZeroCrossHysteresisMv);
  fe.setReference(1650.0f);
  uint16_t buf[400];
  src.fill(buf, 400, 0, 0.0);
  fe.push(buf, 400, 0);
  float hz = 0.0f;
  TEST_ASSERT_FALSE(fe.estimate(hz));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_nominal_230v_single_cycle);
  RUN_TEST(test_reduced_amplitude_180v);
  RUN_TEST(test_severe_reduction_40v);
  RUN_TEST(test_complete_interruption_reads_zero_and_is_valid);
  RUN_TEST(test_dc_offset_is_removed);
  RUN_TEST(test_noise_floor_removed_in_quadrature);
  RUN_TEST(test_constant_input_has_exactly_zero_variance);
  RUN_TEST(test_empty_window_is_invalid);
  RUN_TEST(test_wrong_length_window_is_invalid);
  RUN_TEST(test_missing_bias_is_a_fault_not_an_interruption);
  RUN_TEST(test_overvoltage_clipping_is_flagged_but_valid);
  RUN_TEST(test_invalid_frame_propagates);
  RUN_TEST(test_invalid_calibration_rejected);
  RUN_TEST(test_quadratic_calibration_term);
  RUN_TEST(test_off_nominal_frequency_error_is_bounded);
  RUN_TEST(test_true_rms_includes_harmonics);
  RUN_TEST(test_half_cycle_tracker_refreshes_every_half_cycle);
  RUN_TEST(test_half_cycle_tracker_restarts_after_gap);
  RUN_TEST(test_aggregate_tracker_ten_cycles_and_gap_taint);
  RUN_TEST(test_frequency_estimator_tracks_off_nominal);
  RUN_TEST(test_frequency_estimator_no_signal);
  return UNITY_END();
}
