// Measurement pipeline: half-cycle frames -> RMS -> events and summaries.
//
// Hardware-independent so that the complete signal path, from ADC samples to
// classified events, can be exercised on the host with synthetic waveforms.
//
//   frame (20 samples, 10 ms)
//     ├─ HalfCycleRmsTracker ─ Urms(1/2) every 10 ms ─▶ EventDetector ─▶ events
//     └─ AggregateRmsTracker ─ 10-cycle RMS every 200 ms ─▶ one-minute summary
//                                   └─ FrequencyEstimator (diagnostic)
#pragma once

#include <stdint.h>

#include "events.h"
#include "rms.h"
#include "sampler.h"

namespace shedwatch {

enum SummaryFlag : uint16_t {
  kSummaryClipping = 1u << 0,
  kSummaryDataGap = 1u << 1,
  kSummaryPartial = 1u << 2,  // emitted early (shutdown) with fewer windows
};

struct MinuteSummary {
  uint64_t start_mono_ms = 0;
  uint32_t windows_valid = 0;
  uint32_t windows_invalid = 0;
  float v_min = 0.0f;   // NaN when no valid window
  float v_mean = 0.0f;
  float v_max = 0.0f;
  float freq_hz = 0.0f; // NaN when no estimate
  uint16_t flags = 0;
};

class MeasurementPipeline {
 public:
  MeasurementPipeline(const EventThresholds& thresholds, const RmsCalibration& calibration);

  void setCalibration(const RmsCalibration& calibration);
  void processFrame(const SampleFrame& frame, bool frame_valid);

  bool popEvent(VoltageEvent& e) { return detector_.popEvent(e); }
  bool popSummary(MinuteSummary& s);
  // Emits the partially accumulated summary (e.g. before shutdown).
  void flushSummary();
  bool forceClose(uint64_t mono_ms) { return detector_.forceClose(mono_ms); }

  EventDetector& detector() { return detector_; }
  VoltageState state() const { return detector_.state(); }
  const RmsResult& lastCycleRms() const { return last_cycle_; }
  uint32_t cycleWindowsInvalid() const { return cycle_invalid_; }

 private:
  void resetSummary(uint64_t start_ms);
  void emitSummary(bool partial);

  EventDetector detector_;
  HalfCycleRmsTracker cycle_;
  AggregateRmsTracker aggregate_;
  FrequencyEstimator frequency_;
  RmsResult last_cycle_;
  uint32_t cycle_invalid_ = 0;

  bool summary_active_ = false;
  uint32_t summary_windows_ = 0;
  MinuteSummary acc_;
  double sum_v_ = 0.0;
  double sum_hz_ = 0.0;
  uint32_t n_hz_ = 0;
  bool summary_ready_ = false;
  MinuteSummary ready_;
};

}  // namespace shedwatch
