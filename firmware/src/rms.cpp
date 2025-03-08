#include "rms.h"

#include <math.h>

#include "sampler.h"

namespace shedwatch {

void WindowStats::add(const WindowStats& other) {
  n += other.n;
  sum += other.sum;
  sum_sq += other.sum_sq;
  if (other.min_mv < min_mv) min_mv = other.min_mv;
  if (other.max_mv > max_mv) max_mv = other.max_mv;
  clipped = static_cast<uint16_t>(clipped + other.clipped);
  frame_flags |= other.frame_flags;
  frames = static_cast<uint16_t>(frames + other.frames);
}

void accumulateSamples(const uint16_t* samples, size_t count, uint16_t clip_low_mv,
                       uint16_t clip_high_mv, WindowStats& stats) {
  if (samples == nullptr) {
    return;
  }
  for (size_t i = 0; i < count; ++i) {
    const uint16_t x = samples[i];
    stats.sum += x;
    stats.sum_sq += static_cast<uint64_t>(x) * x;
    if (x < stats.min_mv) stats.min_mv = x;
    if (x > stats.max_mv) stats.max_mv = x;
    if (x <= clip_low_mv || x >= clip_high_mv) ++stats.clipped;
  }
  stats.n += static_cast<uint32_t>(count);
}

bool RmsCalibration::isValid() const {
  if (!(gain_v_per_mv > 0.0f) || gain_v_per_mv > 10.0f) return false;
  if (!(fabsf(quadratic_v_per_mv2) <= 1e-2f)) return false;  // also rejects NaN
  if (!(noise_floor_mv >= 0.0f) || noise_floor_mv > 50.0f) return false;
  return true;
}

RmsResult computeRms(const WindowStats& stats, const RmsCalibration& cal, const WindowLimits& limits) {
  RmsResult r;
  if (stats.n == 0) {
    r.flags = kRmsEmpty;
    return r;
  }
  if (stats.n > kMaxWindowSamples) {
    r.flags = kRmsTooLong;
    return r;
  }
  if (limits.expected_samples != 0 && stats.n != limits.expected_samples) {
    r.flags |= kRmsWrongLength;
  }
  if (stats.frame_flags & kFrameInvalidMask) {
    r.flags |= kRmsFrameFault;
  }
  if (!cal.isValid()) {
    r.flags |= kRmsBadCalibration;
  }

  const double n = static_cast<double>(stats.n);
  const uint64_t a = static_cast<uint64_t>(stats.n) * stats.sum_sq;
  const uint64_t b = stats.sum * stats.sum;
  const uint64_t numerator = a > b ? a - b : 0;  // >= 0 by Cauchy-Schwarz; guard anyway
  const double variance = static_cast<double>(numerator) / (n * n);
  const double mean = static_cast<double>(stats.sum) / n;
  const double nf = cal.noise_floor_mv;
  const double corrected = variance > nf * nf ? sqrt(variance - nf * nf) : 0.0;

  r.mean_mv = static_cast<float>(mean);
  r.ac_rms_mv = static_cast<float>(sqrt(variance));
  r.rms_v = cal.apply(static_cast<float>(corrected));
  if (r.rms_v < 0.0f) r.rms_v = 0.0f;

  if (mean < limits.bias_min_mv || mean > limits.bias_max_mv) {
    r.flags |= kRmsBiasOutOfRange;
  }
  if (stats.clipped > 0) {
    r.flags |= kRmsClipped;
  }
  r.valid = (r.flags & kRmsInvalidMask) == 0;
  return r;
}

// -------------------------------------------------------- HalfCycleRmsTracker

bool HalfCycleRmsTracker::push(const WindowStats& half_cycle, bool gap_before, RmsResult& out) {
  if (gap_before) {
    have_prev_ = false;
  }
  if (!have_prev_) {
    prev_ = half_cycle;
    have_prev_ = true;
    return false;
  }
  WindowStats window = prev_;
  window.add(half_cycle);
  out = computeRms(window, cal_, limits_);
  prev_ = half_cycle;
  return true;
}

// -------------------------------------------------------- AggregateRmsTracker

void AggregateRmsTracker::reset() {
  acc_.clear();
  count_ = 0;
  tainted_ = false;
}

bool AggregateRmsTracker::push(const WindowStats& half_cycle, bool gap_before, RmsResult& out) {
  if (gap_before && count_ > 0) {
    tainted_ = true;
  }
  acc_.add(half_cycle);
  ++count_;
  if (count_ < half_cycles_) {
    return false;
  }
  out = computeRms(acc_, cal_, limits_);
  if (tainted_) {
    out.flags |= kRmsFrameFault;
    out.valid = false;
  }
  reset();
  return true;
}

// --------------------------------------------------------- FrequencyEstimator

void FrequencyEstimator::reset() {
  armed_ = false;
  have_prev_ = false;
  crossings_ = 0;
  first_crossing_ = 0.0;
  last_crossing_ = 0.0;
}

void FrequencyEstimator::push(const uint16_t* samples, size_t count, uint64_t first_index) {
  if (samples == nullptr) {
    return;
  }
  if (have_prev_ && first_index != prev_index_ + 1) {
    reset();  // discontinuity: crossing times would be meaningless
  }
  for (size_t i = 0; i < count; ++i) {
    const float x = static_cast<float>(samples[i]) - reference_mv_;
    const uint64_t index = first_index + i;
    if (x < -static_cast<float>(hysteresis_mv_)) {
      armed_ = true;
    } else if (armed_ && have_prev_ && prev_x_ < 0.0f && x >= 0.0f) {
      // Linear interpolation of the crossing instant between samples.
      const double t = static_cast<double>(prev_index_) + static_cast<double>(-prev_x_) / (x - prev_x_);
      if (crossings_ == 0) first_crossing_ = t;
      last_crossing_ = t;
      ++crossings_;
      armed_ = false;
    }
    prev_x_ = x;
    prev_index_ = index;
    have_prev_ = true;
  }
}

bool FrequencyEstimator::estimate(float& hz) {
  if (crossings_ < 2) {
    return false;
  }
  const double span_samples = last_crossing_ - first_crossing_;
  if (span_samples <= 0.0) {
    return false;
  }
  hz = static_cast<float>(static_cast<double>(crossings_ - 1) * sample_rate_hz_ / span_samples);
  first_crossing_ = last_crossing_;
  crossings_ = 1;
  return true;
}

}  // namespace shedwatch
