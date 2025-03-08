#include "events.h"

namespace shedwatch {

namespace {
inline float minf(float a, float b) { return a < b ? a : b; }
}  // namespace

bool EventThresholds::isValid() const {
  if (!(nominal_v > 0.0f)) return false;
  if (!(interruption_start_pu > 0.0f)) return false;
  if (!(hysteresis_pu >= 0.0f)) return false;
  if (!(interruption_start_pu + hysteresis_pu < sag_start_pu)) return false;
  if (!(sag_start_pu + hysteresis_pu <= 1.0f)) return false;
  if (recovery_timeout_ms == 0) return false;
  return true;
}

uint32_t VoltageEvent::durationMs() const {
  if (end_ms <= start_ms) return 0;
  const uint64_t d = end_ms - start_ms;
  return d > 0xFFFFFFFFULL ? 0xFFFFFFFFUL : static_cast<uint32_t>(d);
}

float residualPercent(const VoltageEvent& e, float nominal_v) {
  return nominal_v > 0.0f ? 100.0f * e.min_rms_v / nominal_v : 0.0f;
}

float depthPercent(const VoltageEvent& e, float nominal_v) {
  return nominal_v > 0.0f ? 100.0f * (nominal_v - e.min_rms_v) / nominal_v : 0.0f;
}

const char* voltageStateName(VoltageState s) {
  switch (s) {
    case VoltageState::Normal: return "NORMAL";
    case VoltageState::Sag: return "SAG";
    case VoltageState::Interruption: return "INTERRUPTION";
    case VoltageState::Restored: return "RESTORED";
  }
  return "UNKNOWN";
}

const char* eventTypeName(EventType t) {
  return t == EventType::Sag ? "SAG" : "INTERRUPTION";
}

const char* endReasonName(EndReason r) {
  switch (r) {
    case EndReason::Recovered: return "RECOVERED";
    case EndReason::RecoveryTimeout: return "RECOVERY_TIMEOUT";
    case EndReason::Superseded: return "SUPERSEDED";
    case EndReason::Shutdown: return "SHUTDOWN";
  }
  return "UNKNOWN";
}

const char* durationCategory(EventType t, uint32_t ms) {
  if (ms < 10) return "below_half_cycle";
  if (t == EventType::Sag) {
    if (ms <= 600) return "instantaneous";
    if (ms <= 3000) return "momentary";
    if (ms <= 60000) return "temporary";
    return "long_duration";
  }
  if (ms <= 3000) return "momentary";
  if (ms <= 60000) return "temporary";
  return "sustained";
}

// ---------------------------------------------------------------------------

void EventDetector::update(uint64_t t, float u, bool valid) {
  if (!valid) {
    if (has_open_) {
      ++open_.invalid_updates;
      open_.flags |= kEventInvalidData;
    }
    // Stability cannot be confirmed across an invalid window.
    hold_active_ = false;
    return;
  }
  switch (state_) {
    case VoltageState::Normal: handleNormal(t, u); break;
    case VoltageState::Sag: handleSag(t, u); break;
    case VoltageState::Interruption: handleInterruption(t, u); break;
    case VoltageState::Restored: handleRestored(t, u); break;
  }
}

void EventDetector::markDataGap() {
  if (has_open_) open_.flags |= kEventDataGap;
  hold_active_ = false;
}

void EventDetector::addOpenFlags(uint16_t flags) {
  if (has_open_) open_.flags |= flags;
}

void EventDetector::openNew(EventType type, uint64_t t, float u) {
  open_ = VoltageEvent();
  open_.type = type;
  open_.start_ms = t;
  open_.end_ms = t;
  open_.min_rms_v = u;
  has_open_ = true;
  state_ = type == EventType::Sag ? VoltageState::Sag : VoltageState::Interruption;
}

void EventDetector::handleNormal(uint64_t t, float u) {
  if (u < th_.interruptionStartV()) {
    openNew(EventType::Interruption, t, u);
  } else if (u < th_.sagStartV()) {
    openNew(EventType::Sag, t, u);
  }
}

void EventDetector::suppressOpen() {
  ++suppressed_;
  has_open_ = false;
  state_ = VoltageState::Normal;
}

void EventDetector::handleSag(uint64_t t, float u) {
  open_.min_rms_v = minf(open_.min_rms_v, u);
  if (u < th_.interruptionStartV()) {
    // Escalation: the event becomes an interruption. The sag phase is kept as
    // metadata rather than reported as a separate sag, to avoid counting the
    // same disturbance twice.
    const uint64_t sag_ms = t - open_.start_ms;
    open_.pre_event_sag_ms += static_cast<uint32_t>(sag_ms);
    open_.start_ms = t;
    open_.type = EventType::Interruption;
    state_ = VoltageState::Interruption;
    return;
  }
  if (u >= th_.sagEndV()) {
    open_.end_ms = t;
    if (open_.durationMs() < th_.min_sag_ms && !(open_.flags & kEventPostInterruption)) {
      suppressOpen();
      return;
    }
    open_.end_reason = EndReason::Recovered;
    enterRestored(t, u, true);
  }
}

void EventDetector::handleInterruption(uint64_t t, float u) {
  open_.min_rms_v = minf(open_.min_rms_v, u);
  if (u < th_.interruptionEndV()) {
    return;
  }
  open_.end_ms = t;
  if (open_.durationMs() < th_.min_interruption_ms) {
    // Too brief below U_int to be reported as an interruption: report the
    // whole disturbance as a (deep) sag starting at the original onset.
    open_.type = EventType::Sag;
    open_.start_ms -= open_.pre_event_sag_ms;
    open_.pre_event_sag_ms = 0;
    open_.flags |= kEventReclassified;
    if (u >= th_.sagEndV()) {
      if (open_.durationMs() < th_.min_sag_ms) {
        suppressOpen();
      } else {
        open_.end_reason = EndReason::Recovered;
        enterRestored(t, u, true);
      }
    } else {
      state_ = VoltageState::Sag;  // continues as a sag; end time updated later
    }
    return;
  }
  const bool recovered = u >= th_.sagEndV();
  open_.recovery_ms = recovered ? 0 : -1;
  open_.end_reason = EndReason::Recovered;
  enterRestored(t, u, recovered);
}

void EventDetector::enterRestored(uint64_t t, float u, bool recovered) {
  pending_ = open_;
  has_pending_ = true;
  has_open_ = false;
  recovered_ = recovered;
  hold_active_ = recovered;
  hold_start_ms_ = t;
  recovery_min_v_ = u;
  state_ = VoltageState::Restored;
}

void EventDetector::handleRestored(uint64_t t, float u) {
  if (!recovered_) {
    // Interruption has ended; waiting for voltage to clear U_sag + H.
    if (u < th_.interruptionStartV()) {
      pending_.flags |= kEventRecoveryIncomplete;
      pending_.end_reason = EndReason::Superseded;
      releasePending();
      openNew(EventType::Interruption, t, u);
      return;
    }
    if (u >= th_.sagEndV()) {
      recovered_ = true;
      pending_.recovery_ms = static_cast<int32_t>(t - pending_.end_ms);
      hold_active_ = true;
      hold_start_ms_ = t;
      return;
    }
    recovery_min_v_ = minf(recovery_min_v_, u);
    if (t - pending_.end_ms >= th_.recovery_timeout_ms) {
      // Supply returned but remained depressed: close the interruption and
      // report the depressed period as a sag that began at restoration.
      const uint64_t restored_at = pending_.end_ms;
      const float depressed_min = recovery_min_v_;
      pending_.flags |= kEventRecoveryIncomplete;
      pending_.end_reason = EndReason::RecoveryTimeout;
      releasePending();
      openNew(EventType::Sag, restored_at, depressed_min);
      open_.flags |= kEventPostInterruption;
    }
    return;
  }

  if (u < th_.interruptionStartV()) {
    releasePending();
    openNew(EventType::Interruption, t, u);
  } else if (u < th_.sagStartV()) {
    releasePending();
    openNew(EventType::Sag, t, u);
  } else {
    if (!hold_active_) {
      hold_active_ = true;
      hold_start_ms_ = t;
    }
    if (t - hold_start_ms_ >= th_.restore_hold_ms) {
      releasePending();
      state_ = VoltageState::Normal;
    }
  }
}

bool EventDetector::forceClose(uint64_t t) {
  bool released = false;
  if (has_open_) {
    open_.end_ms = t > open_.start_ms ? t : open_.start_ms;
    open_.flags |= kEventTruncated;
    open_.end_reason = EndReason::Shutdown;
    if (open_.type == EventType::Interruption) open_.recovery_ms = -1;
    has_open_ = false;
    release(open_);
    released = true;
  } else if (has_pending_) {
    if (!recovered_) {
      pending_.flags |= kEventRecoveryIncomplete;
    }
    releasePending();
    released = true;
  }
  has_pending_ = false;
  state_ = VoltageState::Normal;
  return released;
}

void EventDetector::releasePending() {
  if (!has_pending_) return;
  has_pending_ = false;
  release(pending_);
}

void EventDetector::release(VoltageEvent e) {
  if (e.type == EventType::Sag) {
    e.recovery_ms = -1;
  }
  e.sequence = next_sequence_++;
  if (queue_count_ == kQueueCapacity) {
    ++queue_overflows_;
    return;
  }
  queue_[(queue_head_ + queue_count_) % kQueueCapacity] = e;
  ++queue_count_;
}

bool EventDetector::popEvent(VoltageEvent& out) {
  if (queue_count_ == 0) return false;
  out = queue_[queue_head_];
  queue_head_ = (queue_head_ + 1) % kQueueCapacity;
  --queue_count_;
  return true;
}

}  // namespace shedwatch
