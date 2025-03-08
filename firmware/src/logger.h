// Structured CSV logging to microSD.
//
// Three streams are written, each to its own daily file (UTC date):
//   E<YYMMDD><part>.CSV  voltage events (one row per completed event)
//   S<YYMMDD><part>.CSV  system status (boot, heartbeat, supply, clock, storage)
//   M<YYMMDD><part>.CSV  one-minute RMS summaries
// Names are 8.3 so they work with or without FAT long-file-name support. When
// the clock is invalid the date field is replaced by the boot counter
// (e.g. EB000420.CSV) so that untrusted timestamps are never filed under a
// plausible-looking date.
//
// Records are buffered per stream and appended in batches. Event and status
// records request an immediate flush; summaries are flushed periodically. On
// a storage error the card is treated as unmounted, buffered data is kept,
// and remounting is retried with a back-off. If a previous session ended
// mid-write, a missing trailing newline is repaired before appending.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "config.h"

namespace shedwatch {

class FileSystem {
 public:
  virtual ~FileSystem() {}
  virtual bool mount() = 0;
  virtual void unmount() = 0;
  virtual bool ensureDir(const char* path) = 0;
  virtual int64_t size(const char* path) = 0;  // -1 if absent
  virtual bool append(const char* path, const char* data, size_t len) = 0;
  virtual int lastByte(const char* path) = 0;  // -1 if absent, empty or unreadable
  virtual bool readText(const char* path, char* out, size_t cap, size_t& len) = 0;
  virtual bool writeText(const char* path, const char* data, size_t len) = 0;  // truncate + write
  virtual bool remove(const char* path) = 0;
  virtual bool rename(const char* from, const char* to) = 0;
};

enum class LogStream : uint8_t { Events = 0, Status = 1, Summary = 2 };
constexpr size_t kLogStreamCount = 3;

const char* logStreamHeader(LogStream s);

struct LoggerStats {
  uint32_t records_written = 0;   // accepted into a buffer
  uint32_t records_dropped = 0;   // rejected: buffer full while storage unavailable
  uint32_t write_errors = 0;
  uint32_t remounts = 0;
  uint32_t rotations = 0;
  uint32_t lines_repaired = 0;
  bool mounted = false;
};

// ---- record formatting (pure functions) ----------------------------------

struct EventRow {
  uint32_t boot = 0;
  uint32_t sequence = 0;
  const char* event_type = "";
  bool utc_valid = false;
  int64_t start_utc_ms = 0;
  int64_t end_utc_ms = 0;
  uint64_t start_mono_ms = 0;
  uint32_t duration_ms = 0;
  float min_rms_v = 0.0f;
  float residual_pct = 0.0f;
  uint32_t pre_event_sag_ms = 0;
  int32_t recovery_ms = -1;  // written as an empty field when negative
  const char* duration_class = "";
  const char* end_reason = "";
  uint16_t flags = 0;
};

struct StatusRow {
  uint32_t boot = 0;
  bool utc_valid = false;
  int64_t utc_ms = 0;
  uint64_t mono_ms = 0;
  const char* kind = "";
  const char* supply = "";
  float battery_v = 0.0f;  // written empty when not finite
  const char* clock = "";
  uint32_t frames_valid = 0;
  uint32_t frames_invalid = 0;
  uint32_t frames_dropped = 0;
  uint32_t storage_errors = 0;
  uint32_t records_dropped = 0;
  const char* detail = "";
};

struct SummaryRow {
  uint32_t boot = 0;
  bool utc_valid = false;
  int64_t start_utc_ms = 0;
  uint64_t start_mono_ms = 0;
  uint32_t windows_valid = 0;
  uint32_t windows_invalid = 0;
  float v_min = 0.0f;  // fields written empty when not finite
  float v_mean = 0.0f;
  float v_max = 0.0f;
  float freq_hz = 0.0f;
  uint16_t flags = 0;
};

// Each returns the line length (without newline), or 0 if it did not fit.
size_t formatEventRow(char* out, size_t cap, const char* logger_id, const EventRow& r);
size_t formatStatusRow(char* out, size_t cap, const char* logger_id, const StatusRow& r);
size_t formatSummaryRow(char* out, size_t cap, const char* logger_id, const SummaryRow& r);
// Copies `in` replacing CSV-hostile characters (comma, quote, CR, LF) with ';' or ' '.
void sanitiseField(const char* in, char* out, size_t cap);
// Builds the 8.3 file name, e.g. "/SWLOG/E2503140.CSV" or "/SWLOG/EB000420.CSV".
bool buildLogPath(LogStream s, uint32_t date_yyyymmdd, uint32_t boot, uint8_t part, char* out, size_t cap);

// ---- session state ---------------------------------------------------------

struct SessionState {
  uint32_t boot_count = 0;
  bool clean_shutdown = true;
  int64_t last_utc_s = 0;  // last heartbeat time, 0 if unknown
};

bool parseSessionState(const char* text, SessionState& out);
size_t formatSessionState(char* out, size_t cap, const SessionState& s);

// ---- logger ----------------------------------------------------------------

class Logger {
 public:
  static constexpr const char* kDirectory = "/SWLOG";
  static constexpr const char* kSessionPath = "/SWLOG/SESSION.TXT";
  static constexpr const char* kSessionTmpPath = "/SWLOG/SESSION.TMP";
  static constexpr uint8_t kMaxPart = 9;

  explicit Logger(FileSystem& fs, uint32_t flush_interval_ms = cfg::kFlushIntervalMs,
                  uint32_t remount_backoff_ms = cfg::kRemountBackoffMs,
                  uint32_t max_file_bytes = cfg::kMaxFileBytes);

  // Mounts storage. Returns false if the card is unavailable; the logger then
  // buffers and retries in service().
  bool mountStorage(uint64_t now_ms);
  void configure(const char* logger_id, uint32_t boot, uint32_t date_yyyymmdd);
  // Rotates to new files when the UTC date changes.
  void setDate(uint32_t date_yyyymmdd);

  bool write(LogStream s, const char* line, bool flush_now);
  bool flushAll();
  void service(uint64_t now_ms);

  bool loadSession(SessionState& out);
  bool saveSession(const SessionState& s);

  const LoggerStats& stats() const { return stats_; }
  bool mounted() const { return mounted_; }
  // Monotonic time of the first record of stream `s` dropped since the
  // markers were last cleared (records are dropped only when the stream's
  // buffer is full while storage is unavailable).
  bool firstDropMs(LogStream s, uint64_t& out) const;
  void clearDropMarkers();
  bool currentPath(LogStream s, char* out, size_t cap) const;
  FileSystem& fileSystem() { return fs_; }

 private:
  struct StreamState {
    char buf[cfg::kStreamBufferBytes];
    size_t used;
    uint8_t part;
    bool prepared;
  };

  bool prepare(size_t i);
  bool flushStream(size_t i);
  void onStorageError();

  FileSystem& fs_;
  uint32_t flush_interval_ms_;
  uint32_t remount_backoff_ms_;
  uint32_t max_file_bytes_;
  char logger_id_[16] = "SW-L00";
  uint32_t boot_ = 0;
  uint32_t date_ = 0;
  StreamState streams_[kLogStreamCount];
  LoggerStats stats_;
  bool mounted_ = false;
  uint64_t now_ms_ = 0;
  uint64_t first_drop_ms_[kLogStreamCount] = {0, 0, 0};
  bool has_drop_[kLogStreamCount] = {false, false, false};
  uint64_t last_flush_ms_ = 0;
  uint64_t next_remount_ms_ = 0;
};

}  // namespace shedwatch

#if defined(ARDUINO_ARCH_ESP32)
namespace shedwatch {

// FileSystem implementation over the Arduino SD library (SPI mode).
class SdFileSystem : public FileSystem {
 public:
  SdFileSystem(int cs_pin, uint32_t spi_hz) : cs_pin_(cs_pin), spi_hz_(spi_hz) {}
  bool mount() override;
  void unmount() override;
  bool ensureDir(const char* path) override;
  int64_t size(const char* path) override;
  bool append(const char* path, const char* data, size_t len) override;
  int lastByte(const char* path) override;
  bool readText(const char* path, char* out, size_t cap, size_t& len) override;
  bool writeText(const char* path, const char* data, size_t len) override;
  bool remove(const char* path) override;
  bool rename(const char* from, const char* to) override;

 private:
  int cs_pin_;
  uint32_t spi_hz_;
};

}  // namespace shedwatch
#endif
