// Shedwatch firmware: compile-time configuration.
//
// These values describe the logger documented in hardware/DESIGN.md. Check
// pin assignments and analog scaling against the board files before flashing
// a new board revision. Per-logger values
// (logger identifier, calibration coefficients) are read at runtime from
// /CONFIG.TXT on the microSD card; see firmware/docs/CALIBRATION.md.
#pragma once

#include <stddef.h>
#include <stdint.h>

#define SHEDWATCH_FIRMWARE_VERSION "0.1.0"
#define SHEDWATCH_LOG_SCHEMA_VERSION 1

namespace shedwatch {
namespace cfg {

// --------------------------------------------------------------- supply
// Declared input voltage (Udin in IEC 61000-4-30 terms) and nominal frequency
// of the LV supply in Lahore.
constexpr float kNominalVoltageV = 230.0f;
constexpr uint32_t kNominalFrequencyHz = 50;

// --------------------------------------------------------------- sampling
// 2 kHz gives 40 samples per nominal cycle. The one-cycle RMS used for event
// detection is refreshed every half-cycle (20 samples), following the
// Urms(1/2) concept of IEC 61000-4-30. Windows are *not* synchronised to
// zero crossings; see firmware/README.md for the resulting error budget.
constexpr uint32_t kSampleRateHz = 2000;
constexpr uint32_t kSamplePeriodUs = 1000000UL / kSampleRateHz;              // 500 us
constexpr uint32_t kSamplesPerCycle = kSampleRateHz / kNominalFrequencyHz;   // 40
constexpr uint32_t kSamplesPerHalfCycle = kSamplesPerCycle / 2;              // 20
constexpr uint32_t kHalfCyclesPerAggregate = 20;   // 10 cycles = 200 ms
constexpr uint32_t kAggregatesPerSummary = 300;    // 300 x 200 ms = 60 s
constexpr uint32_t kFrameRingCapacity = 32;        // 320 ms of buffering; power of two
constexpr uint32_t kSampleTimingToleranceUs = 150; // per-interval jitter tolerance

static_assert(kSampleRateHz % (2 * kNominalFrequencyHz) == 0,
              "sample rate must give an integer number of samples per half-cycle");
static_assert(kSamplesPerHalfCycle >= 8, "too few samples per half-cycle");
static_assert((kFrameRingCapacity & (kFrameRingCapacity - 1)) == 0,
              "frame ring capacity must be a power of two");

// --------------------------------------------------------------- analog front end
// Samples are converted to millivolts at the ADC pin (ESP32 eFuse
// characterisation) before any processing. The front end biases the ADC
// input at 1.65 V (half the 3.3 V rail) and scales 230 V RMS to about 0.56 V
// peak, keeping the waveform inside the ESP32 ADC's approximately linear range
// (~150-2450 mV at 11 dB attenuation, per Espressif documentation).
constexpr uint16_t kAdcBiasNominalMv = 1650;
constexpr uint16_t kAdcBiasMinMv = 1400;   // window mean outside [min,max] => front-end fault
constexpr uint16_t kAdcBiasMaxMv = 1900;
constexpr uint16_t kAdcClipLowMv = 150;    // samples at/below this are flagged as clipped
constexpr uint16_t kAdcClipHighMv = 2450;  // samples at/above this are flagged as clipped
constexpr uint16_t kAdcMaxPlausibleMv = 3300;
constexpr uint16_t kZeroCrossHysteresisMv = 40;

// Nominal design gain: 230 V RMS <-> 396.7 mV RMS at the ADC pin.
// This is a placeholder until a logger is calibrated against a reference meter.
constexpr float kDefaultGainVPerMv = 0.5798f;
constexpr float kDefaultQuadraticVPerMv2 = 0.0f;
constexpr float kDefaultNoiseFloorMv = 3.0f;

// --------------------------------------------------------------- event thresholds
// Expressed in per-unit of kNominalVoltageV. Defaults follow common practice
// in IEC 61000-4-30 / IEEE 1159: dip (sag) threshold 90 %, interruption
// threshold 10 %, hysteresis 2 %.
constexpr float kSagStartPu = 0.90f;
constexpr float kInterruptionStartPu = 0.10f;
constexpr float kHysteresisPu = 0.02f;
constexpr uint32_t kMinSagDurationMs = 20;           // shorter detections are suppressed
constexpr uint32_t kMinInterruptionDurationMs = 20;  // shorter ones are reported as sags
constexpr uint32_t kRestoreHoldMs = 1000;            // stable supply needed to return to NORMAL
constexpr uint32_t kRecoveryTimeoutMs = 60000;       // incomplete recovery becomes a sag event

// --------------------------------------------------------------- power
constexpr float kBatteryDividerRatio = 2.0f;  // 100 k / 100 k reference divider
constexpr float kBatteryLowV = 3.50f;
constexpr float kBatteryLowClearV = 3.60f;
constexpr float kBatteryCriticalV = 3.30f;
constexpr uint32_t kBatteryCriticalHoldMs = 5000;
constexpr uint32_t kExternalDebounceMs = 200;
constexpr uint32_t kPowerUpdateIntervalMs = 100;
constexpr uint32_t kSupplyMismatchMs = 1000;  // interruption with external supply still present

// --------------------------------------------------------------- logging
constexpr uint32_t kHeartbeatIntervalMs = 60000;
constexpr uint32_t kFlushIntervalMs = 10000;
constexpr uint32_t kMaxFileBytes = 4UL * 1024UL * 1024UL;
constexpr uint32_t kRemountBackoffMs = 30000;
constexpr size_t kStreamBufferBytes = 2048;
constexpr size_t kMaxLineBytes = 256;

// --------------------------------------------------------------- clock
constexpr int64_t kMinValidEpochS = 1704067200;  // 2024-01-01T00:00:00Z
constexpr int64_t kMaxValidEpochS = 2082758400;  // 2036-01-01T00:00:00Z
constexpr uint32_t kClockCheckIntervalMs = 3600000;  // hourly comparison against the RTC
constexpr uint32_t kClockPollIntervalMs = 5;         // second-edge polling period
constexpr uint32_t kClockEdgeTimeoutMs = 1500;
constexpr int32_t kClockStepThresholdMs = 50;

// --------------------------------------------------------------- reference board pins
// ADC1 is used exclusively: ADC2 is unavailable while the radio is active.
constexpr int kAdcChannelVoltage = 6;   // GPIO34 (ADC1_CH6), input only
constexpr int kAdcChannelBattery = 7;   // GPIO35 (ADC1_CH7), input only
constexpr int kAuxSampleDivider = 200;  // battery channel read every 200 ticks (10 Hz)
constexpr int kPinExternalSense = 39;   // GPIO39, RTC GPIO (deep-sleep ext0 wake source)
constexpr int kPinSdCs = 5;             // VSPI: SCK 18, MISO 19, MOSI 23
constexpr int kPinI2cSda = 21;
constexpr int kPinI2cScl = 22;
constexpr int kPinStatusLed = 2;
constexpr uint32_t kSdSpiHz = 4000000;

}  // namespace cfg
}  // namespace shedwatch
