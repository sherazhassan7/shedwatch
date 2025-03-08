#include "pipeline.h"

#include <math.h>

namespace shedwatch {

MeasurementPipeline::MeasurementPipeline(const EventThresholds& thresholds, const RmsCalibration& calibration)
    : detector_(thresholds),
      cycle_(calibration, WindowLimits::forSamples(cfg::kSamplesPerCycle)),
      aggregate_(calibration, WindowLimits::forSamples(cfg::kSamplesPerHalfCycle * cfg::kHalfCyclesPerAggregate)),
      frequency_(cfg::kSampleRateHz, cfg::kZeroCrossHysteresisMv) {}

void MeasurementPipeline::setCalibration(const RmsCalibration& calibration) {
  cycle_.setCalibration(calibration);
  aggregate_.setCalibration(calibration);
}

void MeasurementPipeline::resetSummary(uint64_t start_ms) {
  acc_ = MinuteSummary();
  acc_.start_mono_ms = start_ms;
  acc_.v_min = INFINITY;
  acc_.v_max = -INFINITY;
  sum_v_ = 0.0;
  sum_hz_ = 0.0;
  n_hz_ = 0;
  summary_windows_ = 0;
  summary_active_ = true;
}

void MeasurementPipeline::emitSummary(bool partial) {
  if (!summary_active_) return;
  MinuteSummary s = acc_;
  if (s.windows_valid > 0) {
    s.v_mean = static_cast<float>(sum_v_ / s.windows_valid);
  } else {
    s.v_min = s.v_mean = s.v_max = NAN;
  }
  s.freq_hz = n_hz_ > 0 ? static_cast<float>(sum_hz_ / n_hz_) : NAN;
  if (partial) s.flags |= kSummaryPartial;
  // Single-slot hand-off: if the application has not collected the previous
  // summary it is overwritten (the loop drains summaries every iteration).
  ready_ = s;
  summary_ready_ = true;
  summary_active_ = false;
}

bool MeasurementPipeline::popSummary(MinuteSummary& s) {
  if (!summary_ready_) return false;
  s = ready_;
  summary_ready_ = false;
  return true;
}

void MeasurementPipeline::flushSummary() {
  if (summary_active_ && summary_windows_ > 0) emitSummary(true);
}

void MeasurementPipeline::processFrame(const SampleFrame& frame, bool frame_valid) {
  WindowStats half;
  accumulateSamples(frame.samples, frame.count, cfg::kAdcClipLowMv, cfg::kAdcClipHighMv, half);
  half.frame_flags = frame.flags;
  half.frames = 1;

  const bool gap = (frame.flags & kFrameGapBefore) != 0;
  if (gap) {
    detector_.markDataGap();
    frequency_.reset();
    if (summary_active_) acc_.flags |= kSummaryDataGap;
  }
  if (!summary_active_) {
    resetSummary(frame.start_us / 1000ULL);
  }

  // Event path: one-cycle RMS refreshed every half-cycle.
  const uint64_t t_ms = frameEndMs(frame);
  RmsResult r;
  if (cycle_.push(half, gap, r)) {
    last_cycle_ = r;
    if (!r.valid) ++cycle_invalid_;
    detector_.update(t_ms, r.rms_v, r.valid);
    if (r.valid && (r.flags & kRmsClipped)) detector_.addOpenFlags(kEventClipping);
  }

  // Diagnostic frequency path.
  if (frame_valid) {
    frequency_.push(frame.samples, frame.count, frame.first_index);
  } else {
    frequency_.reset();
  }

  // Aggregation path: 10-cycle RMS feeding the one-minute summary.
  RmsResult agg;
  if (aggregate_.push(half, gap, agg)) {
    if (agg.valid) {
      ++acc_.windows_valid;
      sum_v_ += agg.rms_v;
      if (agg.rms_v < acc_.v_min) acc_.v_min = agg.rms_v;
      if (agg.rms_v > acc_.v_max) acc_.v_max = agg.rms_v;
      frequency_.setReference(agg.mean_mv);
      float hz = 0.0f;
      if (frequency_.estimate(hz) && hz > 40.0f && hz < 60.0f) {
        sum_hz_ += hz;
        ++n_hz_;
      }
    } else {
      ++acc_.windows_invalid;
    }
    if (agg.flags & kRmsClipped) acc_.flags |= kSummaryClipping;
    if (++summary_windows_ >= cfg::kAggregatesPerSummary) {
      emitSummary(false);
    }
  }
}

}  // namespace shedwatch
