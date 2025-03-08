#include "power.h"

namespace shedwatch {

const char* supplyStateName(SupplyState s) {
  switch (s) {
    case SupplyState::Unknown: return "UNKNOWN";
    case SupplyState::External: return "EXTERNAL";
    case SupplyState::Battery: return "BATTERY";
    case SupplyState::BatteryLow: return "BATTERY_LOW";
    case SupplyState::BatteryCritical: return "BATTERY_CRITICAL";
  }
  return "UNKNOWN";
}

bool PowerThresholds::isValid() const {
  return critical_v > min_plausible_v && critical_v < low_v && low_v < low_clear_v &&
         low_clear_v < max_plausible_v;
}

float batteryVoltsFromDivider(uint16_t adc_mv, float divider_ratio) {
  return static_cast<float>(adc_mv) * divider_ratio / 1000.0f;
}

void PowerMonitor::update(uint64_t now_ms, const PowerSample& s) {
  // External supply: a change must persist for the debounce interval.
  if (!external_initialised_) {
    external_ = external_raw_ = s.external_present;
    external_raw_since_ms_ = now_ms;
    external_initialised_ = true;
  } else if (s.external_present != external_raw_) {
    external_raw_ = s.external_present;
    external_raw_since_ms_ = now_ms;
  } else if (external_raw_ != external_ && now_ms - external_raw_since_ms_ >= th_.external_debounce_ms) {
    external_ = external_raw_;
  }

  // Battery: reject implausible readings, then low-pass filter.
  if (s.battery_v < th_.min_plausible_v || s.battery_v > th_.max_plausible_v) {
    battery_fault_ = true;
  } else {
    battery_fault_ = false;
    if (!battery_initialised_) {
      battery_filtered_ = s.battery_v;
      battery_initialised_ = true;
    } else {
      battery_filtered_ += alpha_ * (s.battery_v - battery_filtered_);
    }
  }

  const SupplyState next = classify(now_ms);
  if (next != state_) {
    previous_ = state_;
    state_ = next;
    changed_ = true;
  }
}

SupplyState PowerMonitor::classify(uint64_t now_ms) {
  if (external_) {
    critical_pending_ = false;
    shutdown_requested_ = false;
    return SupplyState::External;
  }
  if (!battery_initialised_) {
    // Running without external supply and without a usable battery reading:
    // the logger cannot judge its reserve, so it reports BATTERY and relies on
    // the brown-out detector.
    return SupplyState::Battery;
  }
  const float v = battery_filtered_;
  if (v < th_.critical_v) {
    if (!critical_pending_) {
      critical_pending_ = true;
      critical_since_ms_ = now_ms;
    }
    if (now_ms - critical_since_ms_ >= th_.critical_hold_ms) {
      shutdown_requested_ = true;
      return SupplyState::BatteryCritical;
    }
    return SupplyState::BatteryLow;
  }
  critical_pending_ = false;
  if (v < th_.low_v) return SupplyState::BatteryLow;
  if (state_ == SupplyState::BatteryLow && v < th_.low_clear_v) return SupplyState::BatteryLow;
  return SupplyState::Battery;
}

bool PowerMonitor::consumeStateChange(SupplyState& previous) {
  if (!changed_) return false;
  changed_ = false;
  previous = previous_;
  return true;
}

}  // namespace shedwatch

#if defined(ARDUINO_ARCH_ESP32)
#include <Arduino.h>
#include <esp_sleep.h>

#include "sampler.h"

namespace shedwatch {

void Esp32PowerHardware::begin() { pinMode(external_pin_, INPUT); }

PowerSample Esp32PowerHardware::read() const {
  PowerSample s;
  s.external_present = digitalRead(external_pin_) == HIGH;
  s.battery_v = batteryVoltsFromDivider(sampler_.auxMillivolts(), ratio_);
  return s;
}

void Esp32PowerHardware::deepSleepUntilExternalPower() const {
  esp_sleep_enable_ext0_wakeup(static_cast<gpio_num_t>(external_pin_), 1);
  esp_deep_sleep_start();
}

}  // namespace shedwatch
#endif
