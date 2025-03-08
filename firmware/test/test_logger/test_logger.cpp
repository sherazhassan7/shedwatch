// Unit tests for record formatting, buffering, rotation and storage recovery.
#include <math.h>
#include <string.h>
#include <unity.h>

#include <string>

#include "../support/memory_fs.h"
#include "logger.h"

using namespace shedwatch;
using testsupport::MemoryFs;

namespace {

constexpr uint32_t kDate = 20250314;

std::string header(LogStream s) { return std::string(logStreamHeader(s)) + "\n"; }

EventRow sampleEvent() {
  EventRow r;
  r.boot = 42;
  r.sequence = 7;
  r.event_type = "INTERRUPTION";
  r.utc_valid = true;
  r.start_utc_ms = 1741944413589LL;  // 2025-03-14T09:26:53.589Z
  r.end_utc_ms = 1741951613589LL;    // +2 h
  r.start_mono_ms = 123456789;
  r.duration_ms = 7200000;
  r.min_rms_v = 1.24f;
  r.residual_pct = 0.54f;
  r.pre_event_sag_ms = 10;
  r.recovery_ms = 20;
  r.duration_class = "sustained";
  r.end_reason = "RECOVERED";
  r.flags = 0;
  return r;
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_event_row_format_exact() {
  char line[256];
  const size_t n = formatEventRow(line, sizeof(line), "SW-L03", sampleEvent());
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_EQUAL_STRING(
      "SW-L03,42,7,INTERRUPTION,2025-03-14T09:26:53.589Z,2025-03-14T11:26:53.589Z,123456789,7200000,1.2,"
      "0.54,10,20,sustained,RECOVERED,0",
      line);
}

void test_event_row_invalid_clock_and_unknown_recovery_are_empty_fields() {
  EventRow r = sampleEvent();
  r.utc_valid = false;
  r.recovery_ms = -1;
  r.flags = 8;  // kEventClockInvalid
  char line[256];
  formatEventRow(line, sizeof(line), "SW-L03", r);
  TEST_ASSERT_EQUAL_STRING(
      "SW-L03,42,7,INTERRUPTION,,,123456789,7200000,1.2,0.54,10,,sustained,RECOVERED,8", line);
}

void test_status_row_sanitises_detail_and_blanks_nan() {
  StatusRow r;
  r.boot = 1;
  r.utc_valid = true;
  r.utc_ms = 1740787200000LL;  // 2025-03-01T00:00:00.000Z
  r.mono_ms = 5000;
  r.kind = "BOOT";
  r.supply = "EXTERNAL";
  r.battery_v = NAN;
  r.clock = "VALID";
  r.detail = "a,b\"c\nd";
  char line[256];
  TEST_ASSERT_TRUE(formatStatusRow(line, sizeof(line), "SW-L01", r) > 0);
  TEST_ASSERT_EQUAL_STRING("SW-L01,1,2025-03-01T00:00:00.000Z,5000,BOOT,EXTERNAL,,VALID,0,0,0,0,0,a;b;c d", line);
}

void test_row_too_long_for_buffer_returns_zero() {
  char line[40];
  TEST_ASSERT_EQUAL_UINT32(0, formatEventRow(line, sizeof(line), "SW-L03", sampleEvent()));
}

void test_log_paths_dated_and_undated() {
  char p[40];
  TEST_ASSERT_TRUE(buildLogPath(LogStream::Events, kDate, 3, 0, p, sizeof(p)));
  TEST_ASSERT_EQUAL_STRING("/SWLOG/E2503140.CSV", p);
  TEST_ASSERT_TRUE(buildLogPath(LogStream::Summary, kDate, 3, 2, p, sizeof(p)));
  TEST_ASSERT_EQUAL_STRING("/SWLOG/M2503142.CSV", p);
  TEST_ASSERT_TRUE(buildLogPath(LogStream::Status, 0, 42, 0, p, sizeof(p)));
  TEST_ASSERT_EQUAL_STRING("/SWLOG/SB000420.CSV", p);
}

void test_header_written_once_and_event_flushed_immediately() {
  MemoryFs fs;
  Logger log(fs);
  TEST_ASSERT_TRUE(log.mountStorage(0));
  log.configure("SW-L03", 1, kDate);
  TEST_ASSERT_TRUE(log.write(LogStream::Events, "row1", true));
  TEST_ASSERT_TRUE(log.write(LogStream::Events, "row2", true));
  TEST_ASSERT_EQUAL_STRING((header(LogStream::Events) + "row1\nrow2\n").c_str(),
                           fs.files["/SWLOG/E2503140.CSV"].c_str());
}

void test_summary_buffered_until_flush_interval() {
  MemoryFs fs;
  Logger log(fs, /*flush_interval_ms=*/10000);
  log.mountStorage(0);
  log.configure("SW-L03", 1, kDate);
  log.write(LogStream::Summary, "m1", false);
  log.service(5000);
  TEST_ASSERT_EQUAL_UINT32(0, fs.files.count("/SWLOG/M2503140.CSV"));
  log.service(10000);
  TEST_ASSERT_EQUAL_STRING((header(LogStream::Summary) + "m1\n").c_str(), fs.files["/SWLOG/M2503140.CSV"].c_str());
}

void test_date_change_rotates_files() {
  MemoryFs fs;
  Logger log(fs);
  log.mountStorage(0);
  log.configure("SW-L03", 1, kDate);
  log.write(LogStream::Events, "a", true);
  log.setDate(20250315);
  log.write(LogStream::Events, "b", true);
  TEST_ASSERT_EQUAL_INT(2, fs.lineCount("/SWLOG/E2503140.CSV"));
  TEST_ASSERT_EQUAL_INT(2, fs.lineCount("/SWLOG/E2503150.CSV"));
  TEST_ASSERT_EQUAL_UINT32(1, log.stats().rotations);
}

void test_size_limit_rotates_to_next_part() {
  MemoryFs fs;
  Logger log(fs, 10000, 30000, /*max_file_bytes=*/400);
  log.mountStorage(0);
  log.configure("SW-L03", 1, kDate);
  const std::string row(100, 'x');
  for (int k = 0; k < 6; ++k) log.write(LogStream::Events, row.c_str(), true);
  TEST_ASSERT_EQUAL_UINT32(1, fs.files.count("/SWLOG/E2503141.CSV"));
  TEST_ASSERT_TRUE(fs.files["/SWLOG/E2503140.CSV"].size() <= 400);
  // Every part starts with a header.
  TEST_ASSERT_EQUAL_INT(0, fs.files["/SWLOG/E2503141.CSV"].find(logStreamHeader(LogStream::Events)));
}

void test_existing_full_part_is_skipped_on_restart() {
  MemoryFs fs;
  fs.card_present = true;
  fs.mount();
  fs.files["/SWLOG/E2503140.CSV"] = std::string(500, 'y') + "\n";
  Logger log(fs, 10000, 30000, 400);
  log.mountStorage(0);
  log.configure("SW-L03", 2, kDate);
  log.write(LogStream::Events, "new", true);
  TEST_ASSERT_EQUAL_STRING((header(LogStream::Events) + "new\n").c_str(), fs.files["/SWLOG/E2503141.CSV"].c_str());
}

void test_partial_last_line_is_terminated_before_append() {
  MemoryFs fs;
  fs.mount();
  fs.files["/SWLOG/E2503140.CSV"] = header(LogStream::Events) + "SW-L03,1,1,SAG,2025-03-14T";  // power lost mid-write
  Logger log(fs);
  log.mountStorage(0);
  log.configure("SW-L03", 2, kDate);
  log.write(LogStream::Events, "complete", true);
  TEST_ASSERT_EQUAL_STRING((header(LogStream::Events) + "SW-L03,1,1,SAG,2025-03-14T\ncomplete\n").c_str(),
                           fs.files["/SWLOG/E2503140.CSV"].c_str());
  TEST_ASSERT_EQUAL_UINT32(1, log.stats().lines_repaired);
}

void test_storage_failure_keeps_buffer_and_recovers_after_backoff() {
  MemoryFs fs;
  Logger log(fs, 10000, /*remount_backoff_ms=*/30000);
  log.mountStorage(0);
  log.configure("SW-L03", 1, kDate);
  fs.fail_writes = true;
  TEST_ASSERT_TRUE(log.write(LogStream::Events, "kept", true));  // accepted into the buffer
  TEST_ASSERT_FALSE(log.mounted());
  TEST_ASSERT_EQUAL_UINT32(1, log.stats().write_errors);
  fs.fail_writes = false;
  log.service(10000);  // before back-off expires: no retry
  TEST_ASSERT_FALSE(log.mounted());
  log.service(30000);
  TEST_ASSERT_TRUE(log.mounted());
  TEST_ASSERT_EQUAL_UINT32(1, log.stats().remounts);
  TEST_ASSERT_EQUAL_STRING((header(LogStream::Events) + "kept\n").c_str(), fs.files["/SWLOG/E2503140.CSV"].c_str());
}

void test_card_absent_at_boot_then_inserted() {
  MemoryFs fs;
  fs.card_present = false;
  Logger log(fs, 10000, 1000);
  TEST_ASSERT_FALSE(log.mountStorage(0));
  log.configure("SW-L03", 1, kDate);
  log.write(LogStream::Status, "boot", true);
  fs.card_present = true;
  log.service(1000);
  TEST_ASSERT_TRUE(log.mounted());
  TEST_ASSERT_EQUAL_INT(2, fs.lineCount("/SWLOG/S2503140.CSV"));
}

void test_buffer_full_while_unmounted_drops_and_counts() {
  MemoryFs fs;
  fs.card_present = false;
  Logger log(fs);
  log.mountStorage(0);
  log.configure("SW-L03", 1, kDate);
  const std::string row(200, 'z');
  uint32_t accepted = 0;
  for (int k = 0; k < 20; ++k) accepted += log.write(LogStream::Summary, row.c_str(), false) ? 1 : 0;
  TEST_ASSERT_EQUAL_UINT32(cfg::kStreamBufferBytes / 201, accepted);
  TEST_ASSERT_EQUAL_UINT32(20 - accepted, log.stats().records_dropped);
}

void test_session_state_round_trip_via_rename() {
  MemoryFs fs;
  Logger log(fs);
  log.mountStorage(0);
  SessionState s;
  s.boot_count = 17;
  s.clean_shutdown = false;
  s.last_utc_s = 1760000000;
  TEST_ASSERT_TRUE(log.saveSession(s));
  TEST_ASSERT_EQUAL_UINT32(0, fs.files.count(Logger::kSessionTmpPath));
  s.boot_count = 18;
  TEST_ASSERT_TRUE(log.saveSession(s));  // overwrite existing
  SessionState back;
  TEST_ASSERT_TRUE(log.loadSession(back));
  TEST_ASSERT_EQUAL_UINT32(18, back.boot_count);
  TEST_ASSERT_FALSE(back.clean_shutdown);
  TEST_ASSERT_EQUAL_INT64(1760000000, back.last_utc_s);
}

void test_session_parse_rejects_missing_boot_count() {
  SessionState s;
  TEST_ASSERT_FALSE(parseSessionState("clean_shutdown=1\n", s));
  TEST_ASSERT_TRUE(parseSessionState("boot_count=3\nclean_shutdown=1\nextra=ignored", s));
  TEST_ASSERT_EQUAL_UINT32(3, s.boot_count);
  TEST_ASSERT_TRUE(s.clean_shutdown);
}

void test_first_drop_time_is_recorded_per_stream() {
  MemoryFs fs;
  fs.card_present = false;
  Logger log(fs, 10000, 600000);
  log.mountStorage(0);
  log.configure("SW-L03", 1, kDate);
  uint64_t t = 0;
  TEST_ASSERT_FALSE(log.firstDropMs(LogStream::Events, t));
  const std::string row(200, 'e');
  for (int k = 0; k < 30; ++k) {
    log.service(1000 + k * 1000);  // advances the logger's notion of time
    log.write(LogStream::Events, row.c_str(), true);
  }
  TEST_ASSERT_TRUE(log.firstDropMs(LogStream::Events, t));
  const uint32_t fits = cfg::kStreamBufferBytes / 201;
  TEST_ASSERT_EQUAL_UINT64(1000 + fits * 1000, t);  // first record that did not fit
  TEST_ASSERT_FALSE(log.firstDropMs(LogStream::Summary, t));
  log.clearDropMarkers();
  TEST_ASSERT_FALSE(log.firstDropMs(LogStream::Events, t));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_event_row_format_exact);
  RUN_TEST(test_event_row_invalid_clock_and_unknown_recovery_are_empty_fields);
  RUN_TEST(test_status_row_sanitises_detail_and_blanks_nan);
  RUN_TEST(test_row_too_long_for_buffer_returns_zero);
  RUN_TEST(test_log_paths_dated_and_undated);
  RUN_TEST(test_header_written_once_and_event_flushed_immediately);
  RUN_TEST(test_summary_buffered_until_flush_interval);
  RUN_TEST(test_date_change_rotates_files);
  RUN_TEST(test_size_limit_rotates_to_next_part);
  RUN_TEST(test_existing_full_part_is_skipped_on_restart);
  RUN_TEST(test_partial_last_line_is_terminated_before_append);
  RUN_TEST(test_storage_failure_keeps_buffer_and_recovers_after_backoff);
  RUN_TEST(test_card_absent_at_boot_then_inserted);
  RUN_TEST(test_buffer_full_while_unmounted_drops_and_counts);
  RUN_TEST(test_session_state_round_trip_via_rename);
  RUN_TEST(test_session_parse_rejects_missing_boot_count);
  RUN_TEST(test_first_drop_time_is_recorded_per_stream);
  return UNITY_END();
}
