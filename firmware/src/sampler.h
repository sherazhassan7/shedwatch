// Sample acquisition.
//
// The acquisition path is split in two:
//   * FrameAssembler / FrameRing / Sampler: platform-independent logic that
//     groups timestamped samples into half-cycle frames, detects timing
//     anomalies and sample loss, and validates frames on the consumer side.
//   * Esp32AdcSampler: the ESP32 hardware backend (esp_timer + ADC1), compiled
//     only for ESP32 targets.
// The producer (timer callback) and consumer (main loop) communicate through
// a single-producer/single-consumer ring of fixed-size frames, so no memory
// is allocated after start-up.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <atomic>

#include "config.h"

namespace shedwatch {

enum FrameFlag : uint16_t {
  kFrameGapBefore = 1u << 0,     // samples lost between the previous frame and this one
  kFrameAdcError = 1u << 1,      // an ADC conversion failed or returned an implausible value
  kFrameMissedTick = 1u << 2,    // a sampling instant inside this frame was skipped
  kFrameTimingJitter = 1u << 3,  // an interval deviated by more than the tolerance (warning)
  kFrameIncomplete = 1u << 4,    // fewer samples than one half-cycle
};

// Flags that make a frame unusable for RMS estimation. A gap *before* a frame
// does not invalidate the frame's own samples; it only prevents windows from
// spanning the discontinuity.
constexpr uint16_t kFrameInvalidMask = kFrameAdcError | kFrameMissedTick | kFrameIncomplete;

struct SampleFrame {
  static constexpr size_t kCapacity = cfg::kSamplesPerHalfCycle;
  uint64_t first_index;  // global index of samples[0]
  uint64_t end_index;    // index one past the last sample (accounts for missed ticks)
  uint64_t start_us;     // monotonic time of samples[0], microseconds since boot
  uint16_t samples[kCapacity];  // ADC pin voltage, millivolts
  uint16_t count;
  uint16_t flags;
};

// Lock-free single-producer/single-consumer ring.
class FrameRing {
 public:
  static constexpr uint32_t kCapacity = cfg::kFrameRingCapacity;

  bool push(const SampleFrame& frame);
  bool pop(SampleFrame& frame);
  uint32_t size() const;
  // Only valid while the producer is stopped.
  void clear();

 private:
  SampleFrame slots_[kCapacity] = {};
  std::atomic<uint32_t> head_{0};
  std::atomic<uint32_t> tail_{0};
};

// Producer side. pushSample() is called once per sampling tick with the
// conversion result and the monotonic time at which it was taken.
class FrameAssembler {
 public:
  explicit FrameAssembler(FrameRing& ring, uint32_t period_us = cfg::kSamplePeriodUs,
                          uint32_t jitter_tolerance_us = cfg::kSampleTimingToleranceUs);

  void pushSample(uint16_t millivolts, bool adc_ok, uint64_t now_us);
  // Commits a partially filled frame (flagged incomplete), e.g. before stopping.
  void flushPartial();
  void reset();

  uint32_t droppedFrames() const { return dropped_frames_; }
  uint64_t missedTicks() const { return missed_ticks_; }

 private:
  void commit();

  FrameRing& ring_;
  SampleFrame current_ = {};
  uint64_t next_index_ = 0;
  uint64_t last_us_ = 0;
  bool have_last_ = false;
  uint16_t pending_flags_ = 0;
  uint32_t dropped_frames_ = 0;
  uint64_t missed_ticks_ = 0;
  uint32_t period_us_;
  uint32_t tolerance_us_;
};

// Consumer side: pops frames and performs continuity and completeness checks.
class Sampler {
 public:
  struct Stats {
    uint32_t frames_valid = 0;
    uint32_t frames_invalid = 0;
    uint32_t gaps = 0;
  };

  explicit Sampler(FrameRing& ring) : ring_(ring) {}

  // Returns false when no frame is available. On success, `valid` reports
  // whether the frame may be used for RMS estimation.
  bool next(SampleFrame& frame, bool& valid);
  void reset();
  const Stats& stats() const { return stats_; }

 private:
  FrameRing& ring_;
  uint64_t expected_index_ = 0;
  bool have_expected_ = false;
  Stats stats_;
};

// Monotonic timestamp (ms) at the end of a frame: the instant at which a
// window ending with this frame becomes available.
uint64_t frameEndMs(const SampleFrame& frame, uint32_t period_us = cfg::kSamplePeriodUs);

}  // namespace shedwatch

#if defined(ARDUINO_ARCH_ESP32)
#include <esp_adc_cal.h>
#include <esp_timer.h>

namespace shedwatch {

// ESP32 backend: a periodic esp_timer (task dispatch) reads ADC1 and feeds
// the FrameAssembler. The battery channel is read from the same callback at
// a reduced rate so that ADC1 has a single owner.
class Esp32AdcSampler {
 public:
  explicit Esp32AdcSampler(FrameAssembler& assembler) : assembler_(assembler) {}

  bool begin(int voltage_channel, int aux_channel);
  bool start();
  void stop();
  uint16_t auxMillivolts() const { return aux_mv_.load(std::memory_order_relaxed); }
  esp_adc_cal_value_t characterisationSource() const { return cal_source_; }

 private:
  static void onTimer(void* arg);

  FrameAssembler& assembler_;
  esp_timer_handle_t timer_ = nullptr;
  esp_adc_cal_characteristics_t chars_ = {};
  esp_adc_cal_value_t cal_source_ = ESP_ADC_CAL_VAL_DEFAULT_VREF;
  uint16_t lut_[4096] = {};
  int voltage_channel_ = -1;
  int aux_channel_ = -1;
  int aux_divider_ = 0;
  std::atomic<uint16_t> aux_mv_{0};
};

}  // namespace shedwatch
#endif
