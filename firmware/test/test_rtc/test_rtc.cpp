// Unit tests for calendar conversion, the DS3231 register codec and the
// Clock anchoring / second-edge alignment logic.
#include <unity.h>

#include "rtc.h"

using namespace shedwatch;

namespace {

// Simulated RTC whose seconds counter advances with the test's monotonic time.
class FakeRtc : public RtcDevice {
 public:
  int64_t epoch_at_zero_ms = 1740787200;  // 2025-03-01T00:00:00Z at mono 0
  int64_t offset_ms = 0;                  // RTC phase relative to mono
  uint64_t mono_ms = 0;
  bool osc_stopped = false;
  bool fail = false;
  bool frozen = false;
  int64_t written = 0;

  bool begin() override { return !fail; }
  bool read(int64_t& epoch_s, bool& stopped) override {
    if (fail) return false;
    const int64_t ms = frozen ? 0 : static_cast<int64_t>(mono_ms) + offset_ms;
    epoch_s = epoch_at_zero_ms + ms / 1000;
    stopped = osc_stopped;
    return true;
  }
  bool write(int64_t epoch_s) override {
    if (fail) return false;
    written = epoch_s;
    epoch_at_zero_ms = epoch_s - static_cast<int64_t>(mono_ms) / 1000;
    osc_stopped = false;
    return true;
  }
  bool readTemperature(float& c) override {
    c = 25.0f;
    return true;
  }
};

// Runs Clock::service in 1 ms steps until an alignment completes.
bool runUntilAligned(Clock& clock, FakeRtc& rtc, int32_t& step, bool& stepped, uint64_t limit_ms = 3000) {
  for (uint64_t k = 0; k < limit_ms; ++k) {
    ++rtc.mono_ms;
    if (clock.service(rtc.mono_ms, step, stepped)) return true;
  }
  return false;
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_civil_epoch_known_values() {
  TEST_ASSERT_EQUAL_INT64(0, daysFromCivil(1970, 1, 1));
  CivilTime c;
  c.year = 2025;
  c.month = 2;
  c.day = 1;
  TEST_ASSERT_EQUAL_INT64(1738368000LL, epochFromCivil(c));
  c.year = 2024;
  c.month = 2;
  c.day = 29;
  c.hour = 12;
  TEST_ASSERT_EQUAL_INT64(1709208000LL, epochFromCivil(c));
  const CivilTime back = civilFromEpoch(1709208000LL);
  TEST_ASSERT_EQUAL_INT32(2024, back.year);
  TEST_ASSERT_EQUAL_UINT8(2, back.month);
  TEST_ASSERT_EQUAL_UINT8(29, back.day);
  TEST_ASSERT_EQUAL_UINT8(12, back.hour);
}

void test_civil_round_trip_over_project_period() {
  // Every hour from 2025-02-01 to 2026-09-01.
  for (int64_t t = 1738368000LL; t < 1793491200LL; t += 3600) {
    TEST_ASSERT_EQUAL_INT64(t, epochFromCivil(civilFromEpoch(t)));
  }
}

void test_iso8601_formatting() {
  char buf[32];
  TEST_ASSERT_EQUAL_UINT32(24, formatIso8601Utc(1738368000123LL, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("2025-02-01T00:00:00.123Z", buf);
  formatIso8601Utc(1793491199999LL, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("2026-10-31T23:59:59.999Z", buf);
  TEST_ASSERT_EQUAL_UINT32(0, formatIso8601Utc(0, buf, 10));
  TEST_ASSERT_EQUAL_UINT32(20250201U, utcDateStamp(1738368000LL));
}

void test_invalid_civil_dates_rejected() {
  CivilTime c;
  c.year = 2025;
  c.month = 2;
  c.day = 29;  // 2025 is not a leap year
  TEST_ASSERT_FALSE(isValidCivil(c));
  c.year = 2024;
  TEST_ASSERT_TRUE(isValidCivil(c));
  c.month = 13;
  TEST_ASSERT_FALSE(isValidCivil(c));
}

void test_ds3231_codec_round_trip_and_12h_mode() {
  CivilTime c;
  c.year = 2026;
  c.month = 10;
  c.day = 31;
  c.hour = 23;
  c.minute = 59;
  c.second = 58;
  uint8_t regs[7];
  TEST_ASSERT_TRUE(encodeDs3231Time(c, regs));
  TEST_ASSERT_EQUAL_HEX8(0x58, regs[0]);
  TEST_ASSERT_EQUAL_HEX8(0x23, regs[2]);
  TEST_ASSERT_EQUAL_HEX8(0x26, regs[6]);
  TEST_ASSERT_EQUAL_UINT8(6, regs[3]);  // Saturday (Monday = 1)
  CivilTime back;
  TEST_ASSERT_TRUE(decodeDs3231Time(regs, back));
  TEST_ASSERT_EQUAL_INT64(epochFromCivil(c), epochFromCivil(back));

  regs[2] = 0x40 | 0x20 | 0x11;  // 12-hour mode, PM, 11 -> 23:00
  TEST_ASSERT_TRUE(decodeDs3231Time(regs, back));
  TEST_ASSERT_EQUAL_UINT8(23, back.hour);
  regs[2] = 0x40 | 0x12;  // 12 AM -> 00
  TEST_ASSERT_TRUE(decodeDs3231Time(regs, back));
  TEST_ASSERT_EQUAL_UINT8(0, back.hour);
  regs[4] = 0x32;  // day 32: corrupt register
  TEST_ASSERT_FALSE(decodeDs3231Time(regs, back));
}

void test_clock_valid_and_aligns_to_second_edge() {
  FakeRtc rtc;
  rtc.offset_ms = 400;  // RTC second boundary 600 ms after mono 0
  Clock clock(rtc);
  TEST_ASSERT_EQUAL(ClockStatus::Valid, clock.begin(0));
  int32_t step = 0;
  bool stepped = false;
  TEST_ASSERT_TRUE(runUntilAligned(clock, rtc, step, stepped));
  TEST_ASSERT_TRUE(stepped);
  TEST_ASSERT_TRUE(clock.isAligned());
  // After alignment, UTC at any mono time is within the 5 ms polling resolution.
  const int64_t truth = (rtc.epoch_at_zero_ms * 1000) + 5000 + rtc.offset_ms;
  const int64_t est = clock.utcMs(5000);
  TEST_ASSERT_INT64_WITHIN(cfg::kClockPollIntervalMs, truth, est);
  TEST_ASSERT_EQUAL_UINT32(20250301U, clock.utcDate(5000));
}

void test_clock_detects_drift_and_steps() {
  FakeRtc rtc;
  Clock clock(rtc);
  clock.begin(0);
  int32_t step = 0;
  bool stepped = false;
  TEST_ASSERT_TRUE(runUntilAligned(clock, rtc, step, stepped));
  // Mono base drifts: RTC now runs 300 ms ahead.
  rtc.offset_ms += 300;
  clock.requestCheck(rtc.mono_ms);
  TEST_ASSERT_TRUE(runUntilAligned(clock, rtc, step, stepped));
  TEST_ASSERT_TRUE(stepped);
  TEST_ASSERT_INT32_WITHIN(10, 300, step);
}

void test_clock_small_difference_not_stepped() {
  FakeRtc rtc;
  Clock clock(rtc);
  clock.begin(0);
  int32_t step = 0;
  bool stepped = false;
  TEST_ASSERT_TRUE(runUntilAligned(clock, rtc, step, stepped));
  rtc.offset_ms += 20;  // below the 50 ms threshold
  clock.requestCheck(rtc.mono_ms);
  TEST_ASSERT_TRUE(runUntilAligned(clock, rtc, step, stepped));
  TEST_ASSERT_FALSE(stepped);
}

void test_clock_oscillator_stopped_is_not_set() {
  FakeRtc rtc;
  rtc.osc_stopped = true;
  Clock clock(rtc);
  TEST_ASSERT_EQUAL(ClockStatus::NotSet, clock.begin(0));
  TEST_ASSERT_FALSE(clock.isValid());
  TEST_ASSERT_EQUAL_UINT32(0, clock.utcDate(0));
}

void test_clock_out_of_range_and_device_error() {
  FakeRtc rtc;
  rtc.epoch_at_zero_ms = 946684800;  // 2000-01-01: RTC reset to default
  Clock clock(rtc);
  TEST_ASSERT_EQUAL(ClockStatus::OutOfRange, clock.begin(0));
  FakeRtc broken;
  broken.fail = true;
  Clock clock2(broken);
  TEST_ASSERT_EQUAL(ClockStatus::DeviceError, clock2.begin(0));
}

void test_clock_not_ticking_detected() {
  FakeRtc rtc;
  rtc.frozen = true;
  Clock clock(rtc);
  clock.begin(0);
  int32_t step = 0;
  bool stepped = false;
  runUntilAligned(clock, rtc, step, stepped, 2000);
  TEST_ASSERT_EQUAL(ClockStatus::NotTicking, clock.status());
}

void test_set_time_synchronisation_interface() {
  FakeRtc rtc;
  rtc.osc_stopped = true;
  Clock clock(rtc);
  clock.begin(0);
  rtc.mono_ms = 10000;
  TEST_ASSERT_FALSE(clock.setTime(946684800, rtc.mono_ms, TimeSource::Serial));  // out of range
  TEST_ASSERT_TRUE(clock.setTime(1760000000, rtc.mono_ms, TimeSource::Serial));
  TEST_ASSERT_TRUE(clock.isValid());
  TEST_ASSERT_EQUAL_INT64(1760000000, rtc.written);
  TEST_ASSERT_EQUAL_INT64(1760000000LL * 1000 + 2500, clock.utcMs(12500));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_civil_epoch_known_values);
  RUN_TEST(test_civil_round_trip_over_project_period);
  RUN_TEST(test_iso8601_formatting);
  RUN_TEST(test_invalid_civil_dates_rejected);
  RUN_TEST(test_ds3231_codec_round_trip_and_12h_mode);
  RUN_TEST(test_clock_valid_and_aligns_to_second_edge);
  RUN_TEST(test_clock_detects_drift_and_steps);
  RUN_TEST(test_clock_small_difference_not_stepped);
  RUN_TEST(test_clock_oscillator_stopped_is_not_set);
  RUN_TEST(test_clock_out_of_range_and_device_error);
  RUN_TEST(test_clock_not_ticking_detected);
  RUN_TEST(test_set_time_synchronisation_interface);
  return UNITY_END();
}
