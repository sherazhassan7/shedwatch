// Voltage event classification.
//
// The detector consumes one RMS value per half-cycle (one-cycle window,
// Urms(1/2)-style) and runs a four-state machine:
//
//   NORMAL ──u < U_sag──────────────▶ SAG
//   NORMAL ──u < U_int──────────────▶ INTERRUPTION
//   SAG ─────u < U_int──────────────▶ INTERRUPTION   (sag phase kept as pre_event_sag_ms)
//   SAG ─────u ≥ U_sag + H──────────▶ RESTORED       (or NORMAL if shorter than min duration)
//   INTERRUPTION ──u ≥ U_int + H────▶ RESTORED       (recovery tracked until u ≥ U_sag + H)
//   RESTORED ──stable for hold time─▶ NORMAL         (completed event released)
//   RESTORED ──new disturbance──────▶ SAG / INTERRUPTION (completed event released first)
//
// Terminology follows IEEE Std 1159 ("sag") and IEC 61000-4-30 ("dip",
// "interruption", threshold + hysteresis). The implementation borrows those
// definitions; it has not been assessed for conformance with either standard.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "config.h"

namespace shedwatch {

enum class VoltageState : uint8_t { Normal, Sag, Interruption, Restored };
enum class EventType : uint8_t { Sag, Interruption };
enum class EndReason : uint8_t {
  Recovered,        // voltage returned above the end threshold
  RecoveryTimeout,  // interruption ended but voltage stayed below U_sag + H
  Superseded,       // a new interruption began before recovery completed
  Shutdown,         // closed by graceful shutdown; end time is a lower bound
};

enum EventFlag : uint16_t {
  kEventInvalidData = 1u << 0,         // invalid measurement windows while open
  kEventDataGap = 1u << 1,             // sample-stream discontinuity while open
  kEventClipping = 1u << 2,            // ADC clipping while open
  kEventClockInvalid = 1u << 3,        // set by application: RTC not trusted
  kEventTruncated = 1u << 4,           // closed by shutdown
  kEventRecoveryIncomplete = 1u << 5,  // interruption: voltage did not recover above U_sag + H
  kEventPostInterruption = 1u << 6,    // sag that continues an incomplete recovery
  kEventSupplyMismatch = 1u << 7,      // set by application: external supply present during interruption
  kEventReclassified = 1u << 8,        // below-threshold period shorter than minimum; reported as sag
};

struct EventThresholds {
  float nominal_v = cfg::kNominalVoltageV;
  float sag_start_pu = cfg::kSagStartPu;
  float interruption_start_pu = cfg::kInterruptionStartPu;
  float hysteresis_pu = cfg::kHysteresisPu;
  uint32_t min_sag_ms = cfg::kMinSagDurationMs;
  uint32_t min_interruption_ms = cfg::kMinInterruptionDurationMs;
  uint32_t restore_hold_ms = cfg::kRestoreHoldMs;
  uint32_t recovery_timeout_ms = cfg::kRecoveryTimeoutMs;

  bool isValid() const;
  float sagStartV() const { return nominal_v * sag_start_pu; }
  float sagEndV() const { return nominal_v * (sag_start_pu + hysteresis_pu); }
  float interruptionStartV() const { return nominal_v * interruption_start_pu; }
  float interruptionEndV() const { return nominal_v * (interruption_start_pu + hysteresis_pu); }
};

struct VoltageEvent {
  uint32_t sequence = 0;  // assigned when the event is released, 1-based per boot
  EventType type = EventType::Sag;
  uint64_t start_ms = 0;  // monotonic; for interruptions, first value below U_int
  uint64_t end_ms = 0;    // first value at or above the end threshold
  float min_rms_v = 0.0f;
  uint32_t pre_event_sag_ms = 0;  // interruptions: time spent in SAG before onset
  int32_t recovery_ms = -1;       // interruptions: end -> u >= U_sag + H; -1 if n/a or not reached
  uint32_t invalid_updates = 0;
  uint16_t flags = 0;
  EndReason end_reason = EndReason::Recovered;

  uint32_t durationMs() const;
};

float residualPercent(const VoltageEvent& e, float nominal_v);  // 100 * Umin / Udin
float depthPercent(const VoltageEvent& e, float nominal_v);     // 100 * (Udin - Umin) / Udin

const char* voltageStateName(VoltageState s);
const char* eventTypeName(EventType t);
const char* endReasonName(EndReason r);
// Duration category per IEEE Std 1159-2019 Table 2 (0.5 cycle = 10 ms and
// 30 cycles = 600 ms at 50 Hz). Lower bounds inclusive, upper bounds inclusive.
const char* durationCategory(EventType t, uint32_t duration_ms);

class EventDetector {
 public:
  static constexpr size_t kQueueCapacity = 8;

  explicit EventDetector(const EventThresholds& thresholds = EventThresholds()) : th_(thresholds) {}

  // One RMS update. `t_ms` must be non-decreasing.
  void update(uint64_t t_ms, float urms_v, bool valid);
  // Marks a sample-stream discontinuity on the open event, if any.
  void markDataGap();
  // Adds application-level flags to the open event, if any.
  void addOpenFlags(uint16_t flags);
  // Closes any open or pending event (graceful shutdown). Returns true if an
  // event was released.
  bool forceClose(uint64_t t_ms);

  bool popEvent(VoltageEvent& out);
  size_t pendingEvents() const { return queue_count_; }

  VoltageState state() const { return state_; }
  bool hasOpenEvent() const { return has_open_; }
  const VoltageEvent& openEvent() const { return open_; }
  uint64_t openSinceMs() const { return open_.start_ms; }
  uint32_t suppressedCount() const { return suppressed_; }
  uint32_t queueOverflows() const { return queue_overflows_; }
  const EventThresholds& thresholds() const { return th_; }

 private:
  void handleNormal(uint64_t t, float u);
  void handleSag(uint64_t t, float u);
  void handleInterruption(uint64_t t, float u);
  void handleRestored(uint64_t t, float u);
  void openNew(EventType type, uint64_t t, float u);
  void enterRestored(uint64_t t, float u, bool recovered);
  void suppressOpen();
  void releasePending();
  void release(VoltageEvent e);

  EventThresholds th_;
  VoltageState state_ = VoltageState::Normal;
  VoltageEvent open_;
  bool has_open_ = false;
  VoltageEvent pending_;
  bool has_pending_ = false;
  bool recovered_ = true;
  bool hold_active_ = false;
  uint64_t hold_start_ms_ = 0;
  float recovery_min_v_ = 0.0f;

  VoltageEvent queue_[kQueueCapacity];
  size_t queue_head_ = 0;
  size_t queue_count_ = 0;
  uint32_t next_sequence_ = 1;
  uint32_t suppressed_ = 0;
  uint32_t queue_overflows_ = 0;
};

}  // namespace shedwatch
