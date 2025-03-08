// RMS voltage estimation.
//
// Windows are summarised as integer sums (n, sum x, sum x^2) so that windows
// can be combined exactly and the variance about the window mean can be
// computed without floating-point cancellation:
//
//     var = (n * sum(x^2) - sum(x)^2) / n^2
//
// Subtracting the window mean removes the DC bias of the analog front end
// (DC-offset correction). The noise floor of the acquisition chain is then
// removed in quadrature and the calibration polynomial maps the AC RMS at the
// ADC pin (mV) to mains RMS voltage (V):
//
//     x = sqrt(max(0, var - nf^2)),   V = g1 * x + g2 * x^2
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "config.h"

namespace shedwatch {

struct WindowStats {
  uint32_t n = 0;
  uint64_t sum = 0;     // sum of samples, mV
  uint64_t sum_sq = 0;  // sum of squared samples, mV^2
  uint16_t min_mv = 0xFFFF;
  uint16_t max_mv = 0;
  uint16_t clipped = 0;      // samples outside the ADC's linear range
  uint16_t frame_flags = 0;  // OR of the contributing frames' FrameFlag bits
  uint16_t frames = 0;

  void clear() { *this = WindowStats{}; }
  void add(const WindowStats& other);
};

// Upper bound that keeps n * sum(x^2) inside uint64_t for 12-bit samples.
constexpr uint32_t kMaxWindowSamples = 65535;

void accumulateSamples(const uint16_t* samples, size_t count, uint16_t clip_low_mv,
                       uint16_t clip_high_mv, WindowStats& stats);

struct RmsCalibration {
  float gain_v_per_mv = cfg::kDefaultGainVPerMv;
  float quadratic_v_per_mv2 = cfg::kDefaultQuadraticVPerMv2;
  float noise_floor_mv = cfg::kDefaultNoiseFloorMv;

  bool isValid() const;
  float apply(float ac_rms_mv) const { return gain_v_per_mv * ac_rms_mv + quadratic_v_per_mv2 * ac_rms_mv * ac_rms_mv; }
};

struct WindowLimits {
  uint32_t expected_samples = 0;  // 0 disables the length check
  uint16_t bias_min_mv = cfg::kAdcBiasMinMv;
  uint16_t bias_max_mv = cfg::kAdcBiasMaxMv;
  uint16_t clip_low_mv = cfg::kAdcClipLowMv;
  uint16_t clip_high_mv = cfg::kAdcClipHighMv;

  static WindowLimits forSamples(uint32_t n) {
    WindowLimits l;
    l.expected_samples = n;
    return l;
  }
};

enum RmsFlag : uint16_t {
  kRmsEmpty = 1u << 0,
  kRmsWrongLength = 1u << 1,
  kRmsBiasOutOfRange = 1u << 2,  // front-end fault: mean far from the expected bias
  kRmsClipped = 1u << 3,         // warning: at least one sample outside the linear range
  kRmsFrameFault = 1u << 4,      // a contributing frame was invalid
  kRmsBadCalibration = 1u << 5,
  kRmsTooLong = 1u << 6,
};

constexpr uint16_t kRmsInvalidMask =
    kRmsEmpty | kRmsWrongLength | kRmsBiasOutOfRange | kRmsFrameFault | kRmsBadCalibration | kRmsTooLong;

struct RmsResult {
  float rms_v = 0.0f;      // calibrated mains RMS voltage
  float ac_rms_mv = 0.0f;  // AC RMS at the ADC pin before noise-floor removal
  float mean_mv = 0.0f;    // window mean (front-end bias estimate)
  uint16_t flags = 0;
  bool valid = false;
};

RmsResult computeRms(const WindowStats& stats, const RmsCalibration& cal, const WindowLimits& limits);

// Urms(1/2)-style tracker: RMS over one cycle (two half-cycle frames),
// refreshed every half-cycle. A gap in the sample stream restarts the window.
class HalfCycleRmsTracker {
 public:
  HalfCycleRmsTracker(const RmsCalibration& cal, const WindowLimits& limits)
      : cal_(cal), limits_(limits) {}

  bool push(const WindowStats& half_cycle, bool gap_before, RmsResult& out);
  void reset() { have_prev_ = false; }
  void setCalibration(const RmsCalibration& cal) { cal_ = cal; }

 private:
  RmsCalibration cal_;
  WindowLimits limits_;
  WindowStats prev_;
  bool have_prev_ = false;
};

// Fixed aggregation over `half_cycles` half-cycle frames (10 cycles by
// default). Partial windows interrupted by a gap are reported as invalid.
class AggregateRmsTracker {
 public:
  AggregateRmsTracker(const RmsCalibration& cal, const WindowLimits& limits,
                      uint32_t half_cycles = cfg::kHalfCyclesPerAggregate)
      : cal_(cal), limits_(limits), half_cycles_(half_cycles) {}

  bool push(const WindowStats& half_cycle, bool gap_before, RmsResult& out);
  void reset();
  void setCalibration(const RmsCalibration& cal) { cal_ = cal; }

 private:
  RmsCalibration cal_;
  WindowLimits limits_;
  uint32_t half_cycles_;
  WindowStats acc_;
  uint32_t count_ = 0;
  bool tainted_ = false;
};

// Diagnostic frequency estimate from interpolated positive-going zero
// crossings about a reference level (the window mean). Hysteresis prevents
// noise near the crossing from producing extra crossings.
class FrequencyEstimator {
 public:
  FrequencyEstimator(uint32_t sample_rate_hz, uint16_t hysteresis_mv)
      : sample_rate_hz_(sample_rate_hz), hysteresis_mv_(hysteresis_mv) {}

  void setReference(float mean_mv) { reference_mv_ = mean_mv; }
  void push(const uint16_t* samples, size_t count, uint64_t first_index);
  // Frequency over crossings seen since the previous call. Requires at least
  // two crossings; the last crossing is retained to keep estimates contiguous.
  bool estimate(float& hz);
  void reset();

 private:
  uint32_t sample_rate_hz_;
  uint16_t hysteresis_mv_;
  float reference_mv_ = cfg::kAdcBiasNominalMv;
  bool armed_ = false;
  bool have_prev_ = false;
  float prev_x_ = 0.0f;
  uint64_t prev_index_ = 0;
  double first_crossing_ = 0.0;
  double last_crossing_ = 0.0;
  uint32_t crossings_ = 0;
};

}  // namespace shedwatch
