// Real-time clock and timestamp management.
//
// The logger keeps two time bases:
//   * monotonic milliseconds since boot (64-bit esp_timer; never wraps in practice,
//     unlike the 32-bit Arduino millis() which wraps after ~49.7 days), and
//   * UTC from a battery-backed DS3231 RTC (datasheet: +/-2 ppm, 0..+40 C).
// Clock anchors the monotonic base to UTC. At boot and then hourly it aligns
// to the RTC's one-second edge (non-blocking polling) and steps the anchor if
// the two time bases have diverged by more than a threshold. Every log record
// carries the monotonic time as well, so timestamps can be reconstructed if
// the RTC is found to be wrong and a later CLOCK_SET record provides a
// reference.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "config.h"

namespace shedwatch {

struct CivilTime {
  int32_t year = 1970;
  uint8_t month = 1;  // 1..12
  uint8_t day = 1;    // 1..31
  uint8_t hour = 0;
  uint8_t minute = 0;
  uint8_t second = 0;
};

// Proleptic Gregorian calendar conversions (H. Hinnant's days_from_civil).
int64_t daysFromCivil(int32_t y, uint32_t m, uint32_t d);
CivilTime civilFromEpoch(int64_t epoch_s);
int64_t epochFromCivil(const CivilTime& c);
bool isValidCivil(const CivilTime& c);

// "2025-02-01T00:00:00.000Z". Returns characters written (excluding NUL), or 0.
size_t formatIso8601Utc(int64_t epoch_ms, char* out, size_t len);
// YYYYMMDD of the UTC date.
uint32_t utcDateStamp(int64_t epoch_s);

// DS3231 register codec (registers 0x00..0x06), kept pure for host testing.
uint8_t bcdToBin(uint8_t bcd);
uint8_t binToBcd(uint8_t bin);
bool decodeDs3231Time(const uint8_t regs[7], CivilTime& out);
bool encodeDs3231Time(const CivilTime& c, uint8_t regs[7]);

class RtcDevice {
 public:
  virtual ~RtcDevice() {}
  virtual bool begin() = 0;
  // Reads UTC seconds; `oscillator_stopped` reports the DS3231 OSF flag (time
  // invalid since the oscillator stopped, e.g. after backup-cell failure).
  virtual bool read(int64_t& epoch_s, bool& oscillator_stopped) = 0;
  // Writes UTC seconds and clears the oscillator-stopped flag.
  virtual bool write(int64_t epoch_s) = 0;
  virtual bool readTemperature(float& celsius) = 0;
};

enum class ClockStatus : uint8_t { Unknown, Valid, NotSet, OutOfRange, DeviceError, NotTicking };
enum class TimeSource : uint8_t { Rtc, Serial, External };

const char* clockStatusName(ClockStatus s);
const char* timeSourceName(TimeSource s);

class Clock {
 public:
  explicit Clock(RtcDevice& device) : dev_(device) {}

  // Reads the RTC and anchors coarsely (+/-1 s); edge alignment then runs in service().
  ClockStatus begin(uint64_t mono_ms);
  // Call frequently. Returns true when an RTC edge alignment completed; then
  // `step_ms` holds the correction applied (0 if within threshold) and
  // `stepped` whether the anchor moved.
  bool service(uint64_t mono_ms, int32_t& step_ms, bool& stepped);
  void requestCheck(uint64_t mono_ms);
  // Optional synchronisation interface: `epoch_s` is exact at `mono_ms`.
  bool setTime(int64_t epoch_s, uint64_t mono_ms, TimeSource source);

  bool isValid() const { return status_ == ClockStatus::Valid; }
  bool isAligned() const { return aligned_; }
  ClockStatus status() const { return status_; }
  int64_t utcMs(uint64_t mono_ms) const;
  uint32_t utcDate(uint64_t mono_ms) const;  // YYYYMMDD, 0 if clock invalid

 private:
  static bool inRange(int64_t epoch_s);
  void anchor(int64_t utc_ms, uint64_t mono_ms);

  RtcDevice& dev_;
  ClockStatus status_ = ClockStatus::Unknown;
  int64_t anchor_utc_ms_ = 0;
  uint64_t anchor_mono_ms_ = 0;
  bool aligned_ = false;
  bool aligning_ = false;
  int64_t align_ref_s_ = 0;
  uint64_t align_started_ms_ = 0;
  uint64_t last_poll_ms_ = 0;
  uint64_t next_check_ms_ = 0;
};

}  // namespace shedwatch

#if defined(ARDUINO_ARCH_ESP32)
#include <Wire.h>

namespace shedwatch {

// Direct-register DS3231 driver (I2C address 0x68), 24-hour mode, UTC.
class Ds3231Device : public RtcDevice {
 public:
  explicit Ds3231Device(TwoWire& wire) : wire_(wire) {}
  bool begin() override;
  bool read(int64_t& epoch_s, bool& oscillator_stopped) override;
  bool write(int64_t epoch_s) override;
  bool readTemperature(float& celsius) override;

 private:
  bool readRegisters(uint8_t reg, uint8_t* out, size_t n);
  bool writeRegisters(uint8_t reg, const uint8_t* data, size_t n);
  TwoWire& wire_;
};

}  // namespace shedwatch
#endif
