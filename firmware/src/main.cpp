// Shedwatch logger application (ESP32, Arduino framework).
//
// Workflow per loop iteration:
//   1. drain half-cycle frames produced by the ADC timer task
//   2. validate frames (continuity, completeness, ADC errors)
//   3. compute Urms(1/2) and 10-cycle RMS (MeasurementPipeline)
//   4. classify voltage events (EventDetector state machine)
//   5. write event, summary and status records (Logger)
//   6. monitor supply, clock and storage health; handle serial commands
//   7. on critical battery: close open events, flush, deep-sleep until the
//      external supply returns (the next BOOT record then marks restoration)
//
// Everything except the hardware wiring in this file is host-testable; see
// firmware/test/.
#if defined(ARDUINO_ARCH_ESP32)

#include <Arduino.h>
#include <Preferences.h>
#include <SPI.h>
#include <Wire.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <esp_timer.h>
#include <math.h>
#include <stdio.h>

#include "config.h"
#include "events.h"
#include "logger.h"
#include "pipeline.h"
#include "power.h"
#include "rtc.h"
#include "sampler.h"
#include "settings.h"

using namespace shedwatch;

namespace {

constexpr uint32_t kWatchdogTimeoutS = 10;
constexpr const char* kConfigPath = "/CONFIG.TXT";

FrameRing g_ring;
FrameAssembler g_assembler(g_ring);
Sampler g_sampler(g_ring);
Esp32AdcSampler g_adc(g_assembler);
SdFileSystem g_fs(cfg::kPinSdCs, cfg::kSdSpiHz);
Logger g_logger(g_fs);
Ds3231Device g_rtc(Wire);
Clock g_clock(g_rtc);
Esp32PowerHardware g_power_hw(g_adc, cfg::kPinExternalSense, cfg::kBatteryDividerRatio);
PowerMonitor g_power;
RuntimeConfig g_config;
MeasurementPipeline g_pipeline{EventThresholds{}, RmsCalibration{}};
SessionState g_session;

uint64_t g_last_power_ms = 0;
uint64_t g_last_heartbeat_ms = 0;
uint64_t g_mismatch_since_ms = 0;
uint64_t g_storage_down_since_ms = 0;
bool g_storage_was_mounted = false;
uint32_t g_dropped_at_failure = 0;
bool g_sampling = false;
char g_serial_line[32];
size_t g_serial_len = 0;

uint64_t monoMs() { return static_cast<uint64_t>(esp_timer_get_time()) / 1000ULL; }

const char* resetReasonName(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON: return "POWERON";
    case ESP_RST_EXT: return "EXTERNAL";
    case ESP_RST_SW: return "SOFTWARE";
    case ESP_RST_PANIC: return "PANIC";
    case ESP_RST_INT_WDT: return "INT_WDT";
    case ESP_RST_TASK_WDT: return "TASK_WDT";
    case ESP_RST_WDT: return "WDT";
    case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
    case ESP_RST_BROWNOUT: return "BROWNOUT";
    default: return "OTHER";
  }
}

void logStatus(const char* kind, const char* detail) {
  const uint64_t now = monoMs();
  StatusRow row;
  row.boot = g_session.boot_count;
  row.utc_valid = g_clock.isValid();
  row.utc_ms = g_clock.utcMs(now);
  row.mono_ms = now;
  row.kind = kind;
  row.supply = supplyStateName(g_power.state());
  row.battery_v = g_power.batteryFault() ? NAN : g_power.batteryV();
  row.clock = clockStatusName(g_clock.status());
  row.frames_valid = g_sampler.stats().frames_valid;
  row.frames_invalid = g_sampler.stats().frames_invalid;
  row.frames_dropped = g_assembler.droppedFrames();  // aligned 32-bit read; diagnostic only
  row.storage_errors = g_logger.stats().write_errors;
  row.records_dropped = g_logger.stats().records_dropped;
  row.detail = detail;
  char line[cfg::kMaxLineBytes];
  if (formatStatusRow(line, sizeof(line), g_config.logger_id, row) > 0) {
    g_logger.write(LogStream::Status, line, true);
    Serial.println(line);
  }
}

void logEvent(VoltageEvent e) {
  if (!g_clock.isValid()) e.flags |= kEventClockInvalid;
  EventRow row;
  row.boot = g_session.boot_count;
  row.sequence = e.sequence;
  row.event_type = eventTypeName(e.type);
  row.utc_valid = g_clock.isValid();
  row.start_utc_ms = g_clock.utcMs(e.start_ms);
  row.end_utc_ms = g_clock.utcMs(e.end_ms);
  row.start_mono_ms = e.start_ms;
  row.duration_ms = e.durationMs();
  row.min_rms_v = e.min_rms_v;
  row.residual_pct = residualPercent(e, cfg::kNominalVoltageV);
  row.pre_event_sag_ms = e.pre_event_sag_ms;
  row.recovery_ms = e.recovery_ms;
  row.duration_class = durationCategory(e.type, row.duration_ms);
  row.end_reason = endReasonName(e.end_reason);
  row.flags = e.flags;
  char line[cfg::kMaxLineBytes];
  if (formatEventRow(line, sizeof(line), g_config.logger_id, row) > 0) {
    g_logger.write(LogStream::Events, line, true);
    Serial.println(line);
  }
}

void logSummary(const MinuteSummary& s) {
  SummaryRow row;
  row.boot = g_session.boot_count;
  row.utc_valid = g_clock.isValid();
  row.start_utc_ms = g_clock.utcMs(s.start_mono_ms);
  row.start_mono_ms = s.start_mono_ms;
  row.windows_valid = s.windows_valid;
  row.windows_invalid = s.windows_invalid;
  row.v_min = s.v_min;
  row.v_mean = s.v_mean;
  row.v_max = s.v_max;
  row.freq_hz = s.freq_hz;
  row.flags = s.flags;
  char line[cfg::kMaxLineBytes];
  if (formatSummaryRow(line, sizeof(line), g_config.logger_id, row) > 0) {
    g_logger.write(LogStream::Summary, line, false);
  }
}

void drainPipeline() {
  VoltageEvent e;
  while (g_pipeline.popEvent(e)) logEvent(e);
  MinuteSummary s;
  while (g_pipeline.popSummary(s)) logSummary(s);
}

[[noreturn]] void gracefulShutdown(const char* reason) {
  g_adc.stop();
  SampleFrame frame;
  bool valid = false;
  while (g_sampler.next(frame, valid)) g_pipeline.processFrame(frame, valid);
  g_pipeline.forceClose(monoMs());
  g_pipeline.flushSummary();
  drainPipeline();
  logStatus("SHUTDOWN", reason);
  g_session.clean_shutdown = true;
  g_session.last_utc_s = g_clock.isValid() ? g_clock.utcMs(monoMs()) / 1000 : 0;
  g_logger.flushAll();
  g_logger.saveSession(g_session);
  g_fs.unmount();
  Serial.flush();
  esp_task_wdt_delete(nullptr);
  g_power_hw.deepSleepUntilExternalPower();
}

void servicePower(uint64_t now) {
  if (now - g_last_power_ms < cfg::kPowerUpdateIntervalMs) return;
  g_last_power_ms = now;
  g_power.update(now, g_power_hw.read());

  SupplyState previous;
  if (g_power.consumeStateChange(previous)) {
    char detail[48];
    snprintf(detail, sizeof(detail), "from %s", supplyStateName(previous));
    logStatus("SUPPLY", detail);
  }
  // Cross-check: an interruption while the premises adapter still powers the
  // logger points to a sensing fault or a sensor on a different circuit.
  if (g_pipeline.state() == VoltageState::Interruption && g_power.externalPresent()) {
    if (g_mismatch_since_ms == 0) {
      g_mismatch_since_ms = now;
    } else if (now - g_mismatch_since_ms >= cfg::kSupplyMismatchMs) {
      g_pipeline.detector().addOpenFlags(kEventSupplyMismatch);
    }
  } else {
    g_mismatch_since_ms = 0;
  }
  if (g_power.shutdownRequested()) {
    gracefulShutdown("battery critical");
  }
}

void serviceClock(uint64_t now) {
  const ClockStatus before = g_clock.status();
  int32_t step_ms = 0;
  bool stepped = false;
  if (g_clock.service(now, step_ms, stepped) && stepped) {
    char detail[48];
    snprintf(detail, sizeof(detail), "rtc edge alignment step_ms=%ld", static_cast<long>(step_ms));
    logStatus("CLOCK_ALIGN", detail);
  }
  if (g_clock.status() != before) {
    logStatus("CLOCK_STATUS", clockStatusName(g_clock.status()));
  }
  g_logger.setDate(g_clock.utcDate(now));
}

void heartbeat(uint64_t now) {
  char detail[96];
  const RmsResult& r = g_pipeline.lastCycleRms();
  snprintf(detail, sizeof(detail), "state=%s urms=%.1f valid=%d suppressed=%lu missed_ticks=%lu",
           voltageStateName(g_pipeline.state()), static_cast<double>(r.rms_v), r.valid ? 1 : 0,
           static_cast<unsigned long>(g_pipeline.detector().suppressedCount()),
           static_cast<unsigned long>(g_assembler.missedTicks()));
  logStatus("HEARTBEAT", detail);
  if (g_clock.isValid()) g_session.last_utc_s = g_clock.utcMs(now) / 1000;
  g_logger.saveSession(g_session);
}

void handleCommand(const char* line) {
  const Command cmd = parseCommand(line);
  char detail[96];
  switch (cmd.type) {
    case CommandType::SetTime: {
      const uint64_t now = monoMs();
      const bool was_valid = g_clock.isValid();
      const int64_t previous_ms = g_clock.utcMs(now);
      if (g_clock.setTime(cmd.epoch_s, now, TimeSource::Serial)) {
        snprintf(detail, sizeof(detail), "source=SERIAL previous_valid=%d offset_ms=%lld", was_valid ? 1 : 0,
                 static_cast<long long>(cmd.epoch_s * 1000 - previous_ms));
        logStatus("CLOCK_SET", detail);
        g_logger.setDate(g_clock.utcDate(now));
      } else {
        logStatus("CLOCK_SET_REJECTED", "epoch outside valid range or RTC write failed");
      }
      break;
    }
    case CommandType::Status:
      snprintf(detail, sizeof(detail), "id=%s boot=%lu state=%s urms=%.1f clock=%s sd=%d supply=%s",
               g_config.logger_id, static_cast<unsigned long>(g_session.boot_count),
               voltageStateName(g_pipeline.state()), static_cast<double>(g_pipeline.lastCycleRms().rms_v),
               clockStatusName(g_clock.status()), g_logger.mounted() ? 1 : 0, supplyStateName(g_power.state()));
      Serial.println(detail);
      break;
    case CommandType::Flush:
      Serial.println(g_logger.flushAll() ? "OK flushed" : "ERR flush failed");
      break;
    case CommandType::Invalid:
      Serial.println("ERR unknown command");
      break;
    case CommandType::None:
      break;
  }
}

void serviceSerial() {
  while (Serial.available() > 0) {
    const int c = Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      g_serial_line[g_serial_len] = '\0';
      handleCommand(g_serial_line);
      g_serial_len = 0;
    } else if (g_serial_len + 1 < sizeof(g_serial_line)) {
      g_serial_line[g_serial_len++] = static_cast<char>(c);
    } else {
      g_serial_len = 0;  // overlong line: discard
    }
  }
}

void serviceLed(uint64_t now) {
  const bool healthy = g_sampling && g_logger.mounted() && g_clock.isValid();
  // Healthy: 20 ms flash every 5 s (low drain on battery). Fault: 2 Hz blink.
  const bool on = healthy ? (now % 5000) < 20 : (now % 500) < 250;
  digitalWrite(cfg::kPinStatusLed, on ? HIGH : LOW);
}

// Boot counter in NVS (ESP32 flash) so that event identifiers stay unique
// when the microSD card is replaced. One flash write per boot.
uint32_t nextBootCount() {
  Preferences prefs;
  if (!prefs.begin("shedwatch", false)) return 0;
  const uint32_t boot = prefs.getUInt("boot", 0) + 1;
  prefs.putUInt("boot", boot);
  prefs.end();
  return boot;
}

// Records when storage became unavailable so that, once it is back, the
// interval during which records may have been dropped is logged explicitly
// (ingest treats it as logger downtime).
void serviceStorage(uint64_t now) {
  const bool mounted = g_logger.mounted();
  if (g_storage_was_mounted && !mounted) {
    g_storage_down_since_ms = now;
    g_dropped_at_failure = g_logger.stats().records_dropped;
  } else if (!g_storage_was_mounted && mounted && g_storage_down_since_ms != 0) {
    char since[32] = "";
    char first_drop[32] = "";
    uint64_t drop_ms = 0;
    if (g_clock.isValid()) {
      formatIso8601Utc(g_clock.utcMs(g_storage_down_since_ms), since, sizeof(since));
      if (g_logger.firstDropMs(LogStream::Events, drop_ms)) {
        formatIso8601Utc(g_clock.utcMs(drop_ms), first_drop, sizeof(first_drop));
      }
    }
    char detail[160];
    snprintf(detail, sizeof(detail), "unavailable_since_utc=%s first_event_drop_utc=%s records_dropped=%lu", since,
             first_drop, static_cast<unsigned long>(g_logger.stats().records_dropped - g_dropped_at_failure));
    logStatus("STORAGE_RECOVERED", detail);
    g_logger.clearDropMarkers();
    g_storage_down_since_ms = 0;
  }
  g_storage_was_mounted = mounted;
}

}  // namespace

void setup() {
  Serial.begin(115200);
  pinMode(cfg::kPinStatusLed, OUTPUT);
  Wire.begin(cfg::kPinI2cSda, cfg::kPinI2cScl);
  const uint64_t now = monoMs();

  // Storage and per-logger configuration.
  const bool mounted = g_logger.mountStorage(now);
  g_storage_was_mounted = mounted;
  if (!mounted) g_storage_down_since_ms = now > 0 ? now : 1;
  char config_error[64] = "";
  bool config_ok = false;
  if (mounted) {
    char text[512];
    size_t len = 0;
    if (g_fs.readText(kConfigPath, text, sizeof(text) - 1, len)) {
      text[len] = '\0';
      config_ok = parseRuntimeConfig(text, g_config, config_error, sizeof(config_error));
    } else {
      snprintf(config_error, sizeof(config_error), "CONFIG.TXT missing");
    }
  } else {
    snprintf(config_error, sizeof(config_error), "storage unavailable at boot");
  }
  g_pipeline.setCalibration(g_config.calibration);

  // Session continuity: boot counter (NVS, authoritative) and unclean-shutdown
  // detection (session file on the card).
  SessionState previous;
  const bool had_session = g_logger.loadSession(previous);
  const uint32_t nvs_boot = nextBootCount();
  g_session.boot_count = nvs_boot != 0 ? nvs_boot : (had_session ? previous.boot_count + 1 : 1);
  g_session.clean_shutdown = false;

  const ClockStatus clock_status = g_clock.begin(now);
  g_logger.configure(g_config.logger_id, g_session.boot_count, g_clock.utcDate(now));
  g_logger.saveSession(g_session);
  g_power_hw.begin();

  char detail[128];
  snprintf(detail, sizeof(detail), "fw=%s schema=%d reset=%s clock=%s gain=%.5f",
           SHEDWATCH_FIRMWARE_VERSION, SHEDWATCH_LOG_SCHEMA_VERSION, resetReasonName(esp_reset_reason()),
           clockStatusName(clock_status), static_cast<double>(g_config.calibration.gain_v_per_mv));
  logStatus("BOOT", detail);
  if (had_session && !previous.clean_shutdown) {
    snprintf(detail, sizeof(detail), "boot %lu ended without clean shutdown; last_utc_s=%lld",
             static_cast<unsigned long>(previous.boot_count), static_cast<long long>(previous.last_utc_s));
    logStatus("UNCLEAN_PREVIOUS", detail);
  }
  if (mounted && !had_session) logStatus("SESSION_NEW", "no session file on this card (new or replaced card)");
  if (had_session && previous.boot_count + 1 != g_session.boot_count) {
    snprintf(detail, sizeof(detail), "card session boot %lu, NVS boot %lu: card from another logger or reflashed",
             static_cast<unsigned long>(previous.boot_count), static_cast<unsigned long>(g_session.boot_count));
    logStatus("SESSION_MISMATCH", detail);
  }
  if (nvs_boot == 0) logStatus("FAULT", "NVS unavailable; boot counter taken from card");
  if (!config_ok) logStatus("CONFIG_WARNING", config_error);
  if (!g_config.calibration_set) logStatus("CALIBRATION_DEFAULT", "nominal design gain; readings uncalibrated");

  if (g_adc.begin(cfg::kAdcChannelVoltage, cfg::kAdcChannelBattery) && g_adc.start()) {
    g_sampling = true;
  } else {
    logStatus("FAULT", "ADC sampler failed to start");
  }

  esp_task_wdt_init(kWatchdogTimeoutS, true);  // may already be initialised by the core
  esp_task_wdt_add(nullptr);
  g_last_heartbeat_ms = now;
  g_last_power_ms = now;
}

void loop() {
  esp_task_wdt_reset();
  const uint64_t now = monoMs();

  SampleFrame frame;
  bool valid = false;
  while (g_sampler.next(frame, valid)) {
    g_pipeline.processFrame(frame, valid);
  }
  drainPipeline();

  servicePower(now);
  serviceClock(now);
  if (now - g_last_heartbeat_ms >= cfg::kHeartbeatIntervalMs) {
    g_last_heartbeat_ms = now;
    heartbeat(now);
  }
  serviceSerial();
  g_logger.service(now);
  serviceStorage(now);
  serviceLed(now);
  delay(1);  // yield; the frame ring buffers 320 ms of samples
}

#endif  // ARDUINO_ARCH_ESP32
