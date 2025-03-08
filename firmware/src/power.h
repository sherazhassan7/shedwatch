// Logger supply monitoring.
//
// The logger is powered from a 5 V adapter on the monitored premises and
// carries a Li-ion cell so that it keeps measuring through interruptions.
// PowerMonitor turns two raw observations (external supply present, battery
// voltage) into a debounced supply state and decides when the logger must
// shut down gracefully before the cell protection circuit disconnects it.
//
// The external-supply signal is also an independent corroboration of an
// interruption: if the measured voltage is below the interruption threshold
// while the adapter is still delivering power, the event is flagged.
#pragma once

#include <stdint.h>

#include "config.h"

namespace shedwatch {

enum class SupplyState : uint8_t { Unknown, External, Battery, BatteryLow, BatteryCritical };

const char* supplyStateName(SupplyState s);

struct PowerThresholds {
  float low_v = cfg::kBatteryLowV;
  float low_clear_v = cfg::kBatteryLowClearV;
  float critical_v = cfg::kBatteryCriticalV;
  uint32_t critical_hold_ms = cfg::kBatteryCriticalHoldMs;
  uint32_t external_debounce_ms = cfg::kExternalDebounceMs;
  float min_plausible_v = 2.5f;  // below: cell absent or divider fault
  float max_plausible_v = 4.5f;

  bool isValid() const;
};

struct PowerSample {
  bool external_present = false;
  float battery_v = 0.0f;
};

// Converts the divided battery voltage at the ADC pin to cell voltage.
float batteryVoltsFromDivider(uint16_t adc_mv, float divider_ratio);

class PowerMonitor {
 public:
  explicit PowerMonitor(const PowerThresholds& th = PowerThresholds(), float filter_alpha = 0.2f)
      : th_(th), alpha_(filter_alpha) {}

  void update(uint64_t now_ms, const PowerSample& sample);

  SupplyState state() const { return state_; }
  bool externalPresent() const { return external_; }
  float batteryV() const { return battery_filtered_; }
  bool batteryFault() const { return battery_fault_; }
  bool shutdownRequested() const { return shutdown_requested_; }
  // Returns true once per state change, reporting the previous state.
  bool consumeStateChange(SupplyState& previous);

 private:
  SupplyState classify(uint64_t now_ms);

  PowerThresholds th_;
  float alpha_;
  SupplyState state_ = SupplyState::Unknown;
  SupplyState previous_ = SupplyState::Unknown;
  bool changed_ = false;
  bool external_ = false;
  bool external_raw_ = false;
  bool external_initialised_ = false;
  uint64_t external_raw_since_ms_ = 0;
  float battery_filtered_ = 0.0f;
  bool battery_initialised_ = false;
  bool battery_fault_ = false;
  bool critical_pending_ = false;
  uint64_t critical_since_ms_ = 0;
  bool shutdown_requested_ = false;
};

}  // namespace shedwatch

#if defined(ARDUINO_ARCH_ESP32)
namespace shedwatch {

class Esp32AdcSampler;

// Reads the external-supply sense pin and the battery voltage published by
// the sampler's auxiliary ADC channel.
class Esp32PowerHardware {
 public:
  Esp32PowerHardware(const Esp32AdcSampler& sampler, int external_pin, float divider_ratio)
      : sampler_(sampler), external_pin_(external_pin), ratio_(divider_ratio) {}
  void begin();
  PowerSample read() const;
  // Configures wake on external supply return and enters deep sleep.
  [[noreturn]] void deepSleepUntilExternalPower() const;

 private:
  const Esp32AdcSampler& sampler_;
  int external_pin_;
  float ratio_;
};

}  // namespace shedwatch
#endif
