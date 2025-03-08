#include "sampler.h"

namespace shedwatch {

// ------------------------------------------------------------------ FrameRing

bool FrameRing::push(const SampleFrame& frame) {
  const uint32_t head = head_.load(std::memory_order_relaxed);
  const uint32_t tail = tail_.load(std::memory_order_acquire);
  if (head - tail >= kCapacity) {
    return false;
  }
  slots_[head & (kCapacity - 1)] = frame;
  head_.store(head + 1, std::memory_order_release);
  return true;
}

bool FrameRing::pop(SampleFrame& frame) {
  const uint32_t tail = tail_.load(std::memory_order_relaxed);
  const uint32_t head = head_.load(std::memory_order_acquire);
  if (head == tail) {
    return false;
  }
  frame = slots_[tail & (kCapacity - 1)];
  tail_.store(tail + 1, std::memory_order_release);
  return true;
}

uint32_t FrameRing::size() const {
  return head_.load(std::memory_order_acquire) - tail_.load(std::memory_order_acquire);
}

void FrameRing::clear() {
  head_.store(0, std::memory_order_relaxed);
  tail_.store(0, std::memory_order_relaxed);
}

// ------------------------------------------------------------- FrameAssembler

FrameAssembler::FrameAssembler(FrameRing& ring, uint32_t period_us, uint32_t jitter_tolerance_us)
    : ring_(ring), period_us_(period_us), tolerance_us_(jitter_tolerance_us) {
  reset();
}

void FrameAssembler::reset() {
  current_ = SampleFrame{};
  next_index_ = 0;
  last_us_ = 0;
  have_last_ = false;
  pending_flags_ = 0;
  dropped_frames_ = 0;
  missed_ticks_ = 0;
}

void FrameAssembler::pushSample(uint16_t millivolts, bool adc_ok, uint64_t now_us) {
  uint16_t anomaly = 0;
  if (have_last_) {
    const uint64_t dt = now_us >= last_us_ ? now_us - last_us_ : 0;
    // Number of whole sampling periods elapsed, rounded to nearest.
    const uint64_t periods = (dt + period_us_ / 2) / period_us_;
    if (periods >= 2) {
      const uint64_t skipped = periods - 1;
      missed_ticks_ += skipped;
      next_index_ += skipped;
      anomaly |= kFrameMissedTick;
    } else {
      const uint64_t err = dt > period_us_ ? dt - period_us_ : period_us_ - dt;
      if (err > tolerance_us_) {
        anomaly |= kFrameTimingJitter;
      }
    }
  }

  if (current_.count == 0) {
    current_.first_index = next_index_;
    current_.start_us = now_us;
    current_.flags = pending_flags_;
    pending_flags_ = 0;
    // A skipped tick between frames is a discontinuity before this frame,
    // not a defect inside it.
    if (anomaly & kFrameMissedTick) {
      current_.flags |= kFrameGapBefore;
      anomaly &= static_cast<uint16_t>(~kFrameMissedTick);
    }
  }
  current_.flags |= anomaly;

  if (!adc_ok || millivolts > cfg::kAdcMaxPlausibleMv) {
    current_.flags |= kFrameAdcError;
    millivolts = 0;
  }
  current_.samples[current_.count++] = millivolts;
  ++next_index_;
  last_us_ = now_us;
  have_last_ = true;

  if (current_.count == SampleFrame::kCapacity) {
    commit();
  }
}

void FrameAssembler::flushPartial() {
  if (current_.count > 0 && current_.count < SampleFrame::kCapacity) {
    current_.flags |= kFrameIncomplete;
    commit();
  }
}

void FrameAssembler::commit() {
  current_.end_index = next_index_;
  if (!ring_.push(current_)) {
    ++dropped_frames_;
    pending_flags_ |= kFrameGapBefore;
  }
  current_.count = 0;
  current_.flags = 0;
}

// -------------------------------------------------------------------- Sampler

bool Sampler::next(SampleFrame& frame, bool& valid) {
  if (!ring_.pop(frame)) {
    return false;
  }
  if (have_expected_ && frame.first_index != expected_index_) {
    frame.flags |= kFrameGapBefore;
  }
  if (frame.count != SampleFrame::kCapacity) {
    frame.flags |= kFrameIncomplete;
  }
  expected_index_ = frame.end_index;
  have_expected_ = true;

  if (frame.flags & kFrameGapBefore) {
    ++stats_.gaps;
  }
  valid = (frame.flags & kFrameInvalidMask) == 0;
  if (valid) {
    ++stats_.frames_valid;
  } else {
    ++stats_.frames_invalid;
  }
  return true;
}

void Sampler::reset() {
  expected_index_ = 0;
  have_expected_ = false;
  stats_ = Stats{};
}

uint64_t frameEndMs(const SampleFrame& frame, uint32_t period_us) {
  const uint64_t span_us = (frame.end_index - frame.first_index) * static_cast<uint64_t>(period_us);
  return (frame.start_us + span_us) / 1000ULL;
}

}  // namespace shedwatch

// ------------------------------------------------------------ ESP32 backend
#if defined(ARDUINO_ARCH_ESP32)
#include <driver/adc.h>

namespace shedwatch {

bool Esp32AdcSampler::begin(int voltage_channel, int aux_channel) {
  voltage_channel_ = voltage_channel;
  aux_channel_ = aux_channel;
  if (adc1_config_width(ADC_WIDTH_BIT_12) != ESP_OK) {
    return false;
  }
  if (adc1_config_channel_atten(static_cast<adc1_channel_t>(voltage_channel_), ADC_ATTEN_DB_12) !=
      ESP_OK) {
    return false;
  }
  if (aux_channel_ >= 0 &&
      adc1_config_channel_atten(static_cast<adc1_channel_t>(aux_channel_), ADC_ATTEN_DB_12) !=
          ESP_OK) {
    return false;
  }
  // eFuse-based characterisation (two-point or Vref when burned in; default
  // Vref otherwise). A look-up table avoids a per-sample library call.
  cal_source_ = esp_adc_cal_characterize(ADC_UNIT_1, ADC_ATTEN_DB_12, ADC_WIDTH_BIT_12, 1100, &chars_);
  for (uint32_t raw = 0; raw < 4096; ++raw) {
    lut_[raw] = static_cast<uint16_t>(esp_adc_cal_raw_to_voltage(raw, &chars_));
  }

  esp_timer_create_args_t args = {};
  args.callback = &Esp32AdcSampler::onTimer;
  args.arg = this;
  args.dispatch_method = ESP_TIMER_TASK;
  args.name = "sw_adc";
  return esp_timer_create(&args, &timer_) == ESP_OK;
}

bool Esp32AdcSampler::start() {
  if (timer_ == nullptr) {
    return false;
  }
  return esp_timer_start_periodic(timer_, cfg::kSamplePeriodUs) == ESP_OK;
}

void Esp32AdcSampler::stop() {
  if (timer_ != nullptr) {
    esp_timer_stop(timer_);
  }
  assembler_.flushPartial();
}

void Esp32AdcSampler::onTimer(void* arg) {
  auto* self = static_cast<Esp32AdcSampler*>(arg);
  const uint64_t now_us = static_cast<uint64_t>(esp_timer_get_time());
  const int raw = adc1_get_raw(static_cast<adc1_channel_t>(self->voltage_channel_));
  const bool ok = raw >= 0 && raw <= 4095;
  self->assembler_.pushSample(ok ? self->lut_[raw] : 0, ok, now_us);

  if (self->aux_channel_ >= 0 && ++self->aux_divider_ >= cfg::kAuxSampleDivider) {
    self->aux_divider_ = 0;
    const int aux = adc1_get_raw(static_cast<adc1_channel_t>(self->aux_channel_));
    if (aux >= 0 && aux <= 4095) {
      self->aux_mv_.store(self->lut_[aux], std::memory_order_relaxed);
    }
  }
}

}  // namespace shedwatch
#endif
