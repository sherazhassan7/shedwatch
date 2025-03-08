#include "rtc.h"

#include <stdio.h>

namespace shedwatch {

// ------------------------------------------------------------ calendar maths

int64_t daysFromCivil(int32_t y, uint32_t m, uint32_t d) {
  y -= m <= 2 ? 1 : 0;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const uint32_t yoe = static_cast<uint32_t>(y - era * 400);                   // [0, 399]
  const uint32_t doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;          // [0, 365]
  const uint32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;                    // [0, 146096]
  return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

CivilTime civilFromEpoch(int64_t epoch_s) {
  int64_t days = epoch_s / 86400;
  int64_t secs = epoch_s % 86400;
  if (secs < 0) {
    secs += 86400;
    --days;
  }
  const int64_t z = days + 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const uint32_t doe = static_cast<uint32_t>(z - era * 146097);
  const uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t y = static_cast<int64_t>(yoe) + era * 400;
  const uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const uint32_t mp = (5 * doy + 2) / 153;
  const uint32_t d = doy - (153 * mp + 2) / 5 + 1;
  const uint32_t m = mp < 10 ? mp + 3 : mp - 9;

  CivilTime c;
  c.year = static_cast<int32_t>(y + (m <= 2 ? 1 : 0));
  c.month = static_cast<uint8_t>(m);
  c.day = static_cast<uint8_t>(d);
  c.hour = static_cast<uint8_t>(secs / 3600);
  c.minute = static_cast<uint8_t>((secs % 3600) / 60);
  c.second = static_cast<uint8_t>(secs % 60);
  return c;
}

bool isValidCivil(const CivilTime& c) {
  static const uint8_t kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (c.month < 1 || c.month > 12 || c.day < 1) return false;
  const bool leap = (c.year % 4 == 0 && c.year % 100 != 0) || (c.year % 400 == 0);
  const uint8_t dim = static_cast<uint8_t>(kDays[c.month - 1] + ((c.month == 2 && leap) ? 1 : 0));
  return c.day <= dim && c.hour < 24 && c.minute < 60 && c.second < 60;
}

int64_t epochFromCivil(const CivilTime& c) {
  return daysFromCivil(c.year, c.month, c.day) * 86400 + c.hour * 3600 + c.minute * 60 + c.second;
}

size_t formatIso8601Utc(int64_t epoch_ms, char* out, size_t len) {
  if (out == nullptr || len < 25) return 0;
  int64_t secs = epoch_ms / 1000;
  int64_t ms = epoch_ms % 1000;
  if (ms < 0) {
    ms += 1000;
    --secs;
  }
  const CivilTime c = civilFromEpoch(secs);
  const int n = snprintf(out, len, "%04ld-%02u-%02uT%02u:%02u:%02u.%03uZ", static_cast<long>(c.year),
                         c.month, c.day, c.hour, c.minute, c.second, static_cast<unsigned>(ms));
  return n > 0 && static_cast<size_t>(n) < len ? static_cast<size_t>(n) : 0;
}

uint32_t utcDateStamp(int64_t epoch_s) {
  const CivilTime c = civilFromEpoch(epoch_s);
  return static_cast<uint32_t>(c.year) * 10000U + c.month * 100U + c.day;
}

// ------------------------------------------------------------ DS3231 codec

uint8_t bcdToBin(uint8_t bcd) { return static_cast<uint8_t>((bcd >> 4) * 10 + (bcd & 0x0F)); }
uint8_t binToBcd(uint8_t bin) { return static_cast<uint8_t>(((bin / 10) << 4) | (bin % 10)); }

bool decodeDs3231Time(const uint8_t regs[7], CivilTime& out) {
  CivilTime c;
  c.second = bcdToBin(regs[0] & 0x7F);
  c.minute = bcdToBin(regs[1] & 0x7F);
  const uint8_t h = regs[2];
  if (h & 0x40) {  // 12-hour mode: bit 5 = PM
    uint8_t hour12 = bcdToBin(h & 0x1F);
    if (hour12 < 1 || hour12 > 12) return false;
    const bool pm = (h & 0x20) != 0;
    c.hour = static_cast<uint8_t>((hour12 % 12) + (pm ? 12 : 0));
  } else {
    c.hour = bcdToBin(h & 0x3F);
  }
  c.day = bcdToBin(regs[4] & 0x3F);
  c.month = bcdToBin(regs[5] & 0x1F);
  const bool century = (regs[5] & 0x80) != 0;
  c.year = 2000 + bcdToBin(regs[6]) + (century ? 100 : 0);
  if (!isValidCivil(c)) return false;
  out = c;
  return true;
}

bool encodeDs3231Time(const CivilTime& c, uint8_t regs[7]) {
  if (!isValidCivil(c) || c.year < 2000 || c.year > 2199) return false;
  const int32_t yy = c.year - 2000;
  regs[0] = binToBcd(c.second);
  regs[1] = binToBcd(c.minute);
  regs[2] = binToBcd(c.hour);  // bit 6 clear: 24-hour mode
  // Day of week 1..7 (1 = Monday); informational only.
  const int64_t days = daysFromCivil(c.year, c.month, c.day);
  const int64_t wd = ((days % 7) + 7 + 3) % 7;  // 1970-01-01 was a Thursday (index 3, Monday = 0)
  regs[3] = static_cast<uint8_t>(wd + 1);
  regs[4] = binToBcd(c.day);
  regs[5] = static_cast<uint8_t>(binToBcd(c.month) | (yy >= 100 ? 0x80 : 0x00));
  regs[6] = binToBcd(static_cast<uint8_t>(yy % 100));
  return true;
}

// ------------------------------------------------------------------- Clock

const char* clockStatusName(ClockStatus s) {
  switch (s) {
    case ClockStatus::Unknown: return "UNKNOWN";
    case ClockStatus::Valid: return "VALID";
    case ClockStatus::NotSet: return "NOT_SET";
    case ClockStatus::OutOfRange: return "OUT_OF_RANGE";
    case ClockStatus::DeviceError: return "DEVICE_ERROR";
    case ClockStatus::NotTicking: return "NOT_TICKING";
  }
  return "UNKNOWN";
}

const char* timeSourceName(TimeSource s) {
  switch (s) {
    case TimeSource::Rtc: return "RTC";
    case TimeSource::Serial: return "SERIAL";
    case TimeSource::External: return "EXTERNAL";
  }
  return "UNKNOWN";
}

bool Clock::inRange(int64_t epoch_s) {
  return epoch_s >= cfg::kMinValidEpochS && epoch_s < cfg::kMaxValidEpochS;
}

void Clock::anchor(int64_t utc_ms, uint64_t mono_ms) {
  anchor_utc_ms_ = utc_ms;
  anchor_mono_ms_ = mono_ms;
}

ClockStatus Clock::begin(uint64_t mono_ms) {
  aligned_ = false;
  aligning_ = false;
  if (!dev_.begin()) {
    status_ = ClockStatus::DeviceError;
    return status_;
  }
  int64_t epoch_s = 0;
  bool osc_stopped = false;
  if (!dev_.read(epoch_s, osc_stopped)) {
    status_ = ClockStatus::DeviceError;
    return status_;
  }
  anchor(epoch_s * 1000, mono_ms);
  if (osc_stopped) {
    status_ = ClockStatus::NotSet;
  } else if (!inRange(epoch_s)) {
    status_ = ClockStatus::OutOfRange;
  } else {
    status_ = ClockStatus::Valid;
  }
  // Align to the next RTC second edge even if invalid: a later setTime()
  // needs a ticking RTC, and a stopped one should be reported.
  requestCheck(mono_ms);
  return status_;
}

void Clock::requestCheck(uint64_t mono_ms) {
  int64_t epoch_s = 0;
  bool osc_stopped = false;
  if (!dev_.read(epoch_s, osc_stopped)) {
    status_ = ClockStatus::DeviceError;
    aligning_ = false;
    return;
  }
  aligning_ = true;
  align_ref_s_ = epoch_s;
  align_started_ms_ = mono_ms;
  last_poll_ms_ = mono_ms;
}

bool Clock::service(uint64_t mono_ms, int32_t& step_ms, bool& stepped) {
  step_ms = 0;
  stepped = false;
  if (!aligning_) {
    if (next_check_ms_ != 0 && mono_ms >= next_check_ms_ && status_ != ClockStatus::DeviceError) {
      requestCheck(mono_ms);
    }
    return false;
  }
  if (mono_ms - last_poll_ms_ < cfg::kClockPollIntervalMs) {
    return false;
  }
  last_poll_ms_ = mono_ms;

  int64_t epoch_s = 0;
  bool osc_stopped = false;
  if (!dev_.read(epoch_s, osc_stopped)) {
    status_ = ClockStatus::DeviceError;
    aligning_ = false;
    return false;
  }
  if (epoch_s == align_ref_s_) {
    if (mono_ms - align_started_ms_ > cfg::kClockEdgeTimeoutMs) {
      status_ = ClockStatus::NotTicking;
      aligning_ = false;
      next_check_ms_ = mono_ms + cfg::kClockCheckIntervalMs;
    }
    return false;
  }

  // Second edge observed within the last poll interval.
  aligning_ = false;
  next_check_ms_ = mono_ms + cfg::kClockCheckIntervalMs;
  const int64_t rtc_ms = epoch_s * 1000;
  const int64_t predicted = utcMs(mono_ms);
  const int64_t diff = rtc_ms - predicted;
  step_ms = static_cast<int32_t>(diff);
  if (!aligned_) {
    anchor(rtc_ms, mono_ms);
    aligned_ = true;
    stepped = true;
  } else if (diff > cfg::kClockStepThresholdMs || diff < -cfg::kClockStepThresholdMs) {
    anchor(rtc_ms, mono_ms);
    stepped = true;
  }
  if (status_ == ClockStatus::NotTicking) {
    status_ = osc_stopped ? ClockStatus::NotSet : (inRange(epoch_s) ? ClockStatus::Valid : ClockStatus::OutOfRange);
  }
  return true;
}

bool Clock::setTime(int64_t epoch_s, uint64_t mono_ms, TimeSource source) {
  (void)source;  // recorded by the caller in the status log
  if (!inRange(epoch_s)) {
    return false;
  }
  if (!dev_.write(epoch_s)) {
    status_ = ClockStatus::DeviceError;
    return false;
  }
  anchor(epoch_s * 1000, mono_ms);
  aligned_ = true;
  status_ = ClockStatus::Valid;
  next_check_ms_ = mono_ms + cfg::kClockCheckIntervalMs;
  return true;
}

int64_t Clock::utcMs(uint64_t mono_ms) const {
  return anchor_utc_ms_ + (static_cast<int64_t>(mono_ms) - static_cast<int64_t>(anchor_mono_ms_));
}

uint32_t Clock::utcDate(uint64_t mono_ms) const {
  if (!isValid()) return 0;
  int64_t ms = utcMs(mono_ms);
  return utcDateStamp(ms >= 0 ? ms / 1000 : 0);
}

}  // namespace shedwatch

// ------------------------------------------------------------- DS3231 driver
#if defined(ARDUINO_ARCH_ESP32)
namespace shedwatch {

namespace {
constexpr uint8_t kDs3231Address = 0x68;
constexpr uint8_t kRegTime = 0x00;
constexpr uint8_t kRegControl = 0x0E;
constexpr uint8_t kRegStatus = 0x0F;
constexpr uint8_t kRegTempMsb = 0x11;
constexpr uint8_t kStatusOsf = 0x80;
}  // namespace

bool Ds3231Device::readRegisters(uint8_t reg, uint8_t* out, size_t n) {
  wire_.beginTransmission(kDs3231Address);
  wire_.write(reg);
  if (wire_.endTransmission(false) != 0) return false;
  if (wire_.requestFrom(static_cast<int>(kDs3231Address), static_cast<int>(n)) != static_cast<int>(n)) {
    return false;
  }
  for (size_t i = 0; i < n; ++i) out[i] = static_cast<uint8_t>(wire_.read());
  return true;
}

bool Ds3231Device::writeRegisters(uint8_t reg, const uint8_t* data, size_t n) {
  wire_.beginTransmission(kDs3231Address);
  wire_.write(reg);
  for (size_t i = 0; i < n; ++i) wire_.write(data[i]);
  return wire_.endTransmission() == 0;
}

bool Ds3231Device::begin() {
  uint8_t control = 0;
  if (!readRegisters(kRegControl, &control, 1)) return false;
  // Ensure the oscillator runs on battery (EOSC = 0) and the INT/SQW pin is
  // in interrupt mode (INTCN = 1) so no square wave drains the backup cell.
  const uint8_t wanted = static_cast<uint8_t>((control & ~0x80) | 0x04);
  if (wanted != control) {
    return writeRegisters(kRegControl, &wanted, 1);
  }
  return true;
}

bool Ds3231Device::read(int64_t& epoch_s, bool& oscillator_stopped) {
  uint8_t regs[7];
  uint8_t status = 0;
  if (!readRegisters(kRegTime, regs, 7)) return false;
  if (!readRegisters(kRegStatus, &status, 1)) return false;
  CivilTime c;
  if (!decodeDs3231Time(regs, c)) return false;
  epoch_s = epochFromCivil(c);
  oscillator_stopped = (status & kStatusOsf) != 0;
  return true;
}

bool Ds3231Device::write(int64_t epoch_s) {
  uint8_t regs[7];
  if (!encodeDs3231Time(civilFromEpoch(epoch_s), regs)) return false;
  if (!writeRegisters(kRegTime, regs, 7)) return false;
  uint8_t status = 0;
  if (!readRegisters(kRegStatus, &status, 1)) return false;
  status = static_cast<uint8_t>(status & ~kStatusOsf);
  return writeRegisters(kRegStatus, &status, 1);
}

bool Ds3231Device::readTemperature(float& celsius) {
  uint8_t t[2];
  if (!readRegisters(kRegTempMsb, t, 2)) return false;
  celsius = static_cast<float>(static_cast<int8_t>(t[0])) + static_cast<float>(t[1] >> 6) * 0.25f;
  return true;
}

}  // namespace shedwatch
#endif
