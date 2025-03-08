#include "logger.h"

#include <inttypes.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rtc.h"

namespace shedwatch {

namespace {

const char* const kHeaders[kLogStreamCount] = {
    "logger_id,boot,seq,event_type,start_utc,end_utc,start_mono_ms,duration_ms,min_rms_v,"
    "residual_pct,pre_event_sag_ms,recovery_ms,duration_class,end_reason,flags",
    "logger_id,boot,utc,mono_ms,kind,supply,vbat_v,clock,frames_valid,frames_invalid,"
    "frames_dropped,storage_errors,records_dropped,detail",
    "logger_id,boot,start_utc,start_mono_ms,windows_valid,windows_invalid,vrms_min,vrms_mean,"
    "vrms_max,freq_hz,flags",
};

const char kStreamPrefix[kLogStreamCount] = {'E', 'S', 'M'};

// Bounded line builder: once anything fails to fit, finish() returns 0.
class LineWriter {
 public:
  LineWriter(char* out, size_t cap) : out_(out), cap_(cap) {
    if (out_ != nullptr && cap_ > 0) out_[0] = '\0';
    ok_ = out_ != nullptr && cap_ > 0;
  }

  void appendf(const char* fmt, ...) {
    if (!ok_) return;
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(out_ + pos_, cap_ - pos_, fmt, ap);
    va_end(ap);
    if (n < 0 || static_cast<size_t>(n) >= cap_ - pos_) {
      ok_ = false;
      return;
    }
    pos_ += static_cast<size_t>(n);
  }
  void comma() { appendf(","); }
  void text(const char* s) {
    char clean[96];
    sanitiseField(s, clean, sizeof(clean));
    appendf("%s", clean);
  }
  void real(float v, int decimals) {
    if (isfinite(v)) appendf("%.*f", decimals, static_cast<double>(v));
  }
  void utc(bool valid, int64_t ms) {
    if (!valid) return;
    char iso[32];
    if (formatIso8601Utc(ms, iso, sizeof(iso)) > 0) appendf("%s", iso);
  }
  size_t finish() const { return ok_ ? pos_ : 0; }

 private:
  char* out_;
  size_t cap_;
  size_t pos_ = 0;
  bool ok_ = false;
};

}  // namespace

const char* logStreamHeader(LogStream s) { return kHeaders[static_cast<size_t>(s)]; }

void sanitiseField(const char* in, char* out, size_t cap) {
  if (out == nullptr || cap == 0) return;
  size_t i = 0;
  if (in != nullptr) {
    for (; in[i] != '\0' && i + 1 < cap; ++i) {
      const char c = in[i];
      if (c == ',' || c == '"') {
        out[i] = ';';
      } else if (c == '\r' || c == '\n') {
        out[i] = ' ';
      } else {
        out[i] = c;
      }
    }
  }
  out[i] = '\0';
}

size_t formatEventRow(char* out, size_t cap, const char* logger_id, const EventRow& r) {
  LineWriter w(out, cap);
  w.text(logger_id);
  w.appendf(",%" PRIu32 ",%" PRIu32 ",", r.boot, r.sequence);
  w.text(r.event_type);
  w.comma();
  w.utc(r.utc_valid, r.start_utc_ms);
  w.comma();
  w.utc(r.utc_valid, r.end_utc_ms);
  w.appendf(",%" PRIu64 ",%" PRIu32 ",", r.start_mono_ms, r.duration_ms);
  w.real(r.min_rms_v, 1);
  w.comma();
  w.real(r.residual_pct, 2);
  w.appendf(",%" PRIu32 ",", r.pre_event_sag_ms);
  if (r.recovery_ms >= 0) w.appendf("%" PRId32, r.recovery_ms);
  w.comma();
  w.text(r.duration_class);
  w.comma();
  w.text(r.end_reason);
  w.appendf(",%u", static_cast<unsigned>(r.flags));
  return w.finish();
}

size_t formatStatusRow(char* out, size_t cap, const char* logger_id, const StatusRow& r) {
  LineWriter w(out, cap);
  w.text(logger_id);
  w.appendf(",%" PRIu32 ",", r.boot);
  w.utc(r.utc_valid, r.utc_ms);
  w.appendf(",%" PRIu64 ",", r.mono_ms);
  w.text(r.kind);
  w.comma();
  w.text(r.supply);
  w.comma();
  w.real(r.battery_v, 3);
  w.comma();
  w.text(r.clock);
  w.appendf(",%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",", r.frames_valid,
           r.frames_invalid, r.frames_dropped, r.storage_errors, r.records_dropped);
  w.text(r.detail);
  return w.finish();
}

size_t formatSummaryRow(char* out, size_t cap, const char* logger_id, const SummaryRow& r) {
  LineWriter w(out, cap);
  w.text(logger_id);
  w.appendf(",%" PRIu32 ",", r.boot);
  w.utc(r.utc_valid, r.start_utc_ms);
  w.appendf(",%" PRIu64 ",%" PRIu32 ",%" PRIu32 ",", r.start_mono_ms, r.windows_valid, r.windows_invalid);
  w.real(r.v_min, 1);
  w.comma();
  w.real(r.v_mean, 1);
  w.comma();
  w.real(r.v_max, 1);
  w.comma();
  w.real(r.freq_hz, 3);
  w.appendf(",%u", static_cast<unsigned>(r.flags));
  return w.finish();
}

bool buildLogPath(LogStream s, uint32_t date, uint32_t boot, uint8_t part, char* out, size_t cap) {
  const char prefix = kStreamPrefix[static_cast<size_t>(s)];
  int n;
  if (date >= 20000101U && date <= 20991231U) {
    const unsigned yy = (date / 10000U) % 100U;
    const unsigned mm = (date / 100U) % 100U;
    const unsigned dd = date % 100U;
    n = snprintf(out, cap, "%s/%c%02u%02u%02u%u.CSV", Logger::kDirectory, prefix, yy, mm, dd,
                 static_cast<unsigned>(part % 10U));
  } else {
    n = snprintf(out, cap, "%s/%cB%05u%u.CSV", Logger::kDirectory, prefix,
                 static_cast<unsigned>(boot % 100000U), static_cast<unsigned>(part % 10U));
  }
  return n > 0 && static_cast<size_t>(n) < cap;
}

// ------------------------------------------------------------- session state

bool parseSessionState(const char* text, SessionState& out) {
  if (text == nullptr) return false;
  SessionState s;
  bool have_boot = false;
  const char* p = text;
  while (*p != '\0') {
    const char* eol = strchr(p, '\n');
    const size_t len = eol != nullptr ? static_cast<size_t>(eol - p) : strlen(p);
    char line[64];
    const size_t n = len < sizeof(line) - 1 ? len : sizeof(line) - 1;
    memcpy(line, p, n);
    line[n] = '\0';
    char* eq = strchr(line, '=');
    if (eq != nullptr) {
      *eq = '\0';
      const char* key = line;
      const char* value = eq + 1;
      char* end = nullptr;
      if (strcmp(key, "boot_count") == 0) {
        const unsigned long v = strtoul(value, &end, 10);
        if (end == value) return false;
        s.boot_count = static_cast<uint32_t>(v);
        have_boot = true;
      } else if (strcmp(key, "clean_shutdown") == 0) {
        s.clean_shutdown = value[0] == '1';
      } else if (strcmp(key, "last_utc_s") == 0) {
        s.last_utc_s = static_cast<int64_t>(strtoll(value, &end, 10));
      }
    }
    if (eol == nullptr) break;
    p = eol + 1;
  }
  if (!have_boot) return false;
  out = s;
  return true;
}

size_t formatSessionState(char* out, size_t cap, const SessionState& s) {
  const int n = snprintf(out, cap, "boot_count=%" PRIu32 "\nclean_shutdown=%d\nlast_utc_s=%" PRId64 "\n",
                         s.boot_count, s.clean_shutdown ? 1 : 0, s.last_utc_s);
  return n > 0 && static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : 0;
}

// -------------------------------------------------------------------- Logger

Logger::Logger(FileSystem& fs, uint32_t flush_interval_ms, uint32_t remount_backoff_ms, uint32_t max_file_bytes)
    : fs_(fs),
      flush_interval_ms_(flush_interval_ms),
      remount_backoff_ms_(remount_backoff_ms),
      max_file_bytes_(max_file_bytes) {
  for (size_t i = 0; i < kLogStreamCount; ++i) {
    streams_[i].used = 0;
    streams_[i].part = 0;
    streams_[i].prepared = false;
  }
}

bool Logger::mountStorage(uint64_t now_ms) {
  now_ms_ = now_ms;
  last_flush_ms_ = now_ms;
  if (fs_.mount() && fs_.ensureDir(kDirectory)) {
    mounted_ = true;
  } else {
    mounted_ = false;
    next_remount_ms_ = now_ms + remount_backoff_ms_;
  }
  stats_.mounted = mounted_;
  return mounted_;
}

void Logger::configure(const char* logger_id, uint32_t boot, uint32_t date) {
  sanitiseField(logger_id, logger_id_, sizeof(logger_id_));
  boot_ = boot;
  date_ = date;
  for (size_t i = 0; i < kLogStreamCount; ++i) {
    streams_[i].part = 0;
    streams_[i].prepared = false;
  }
}

void Logger::setDate(uint32_t date) {
  if (date == date_) return;
  flushAll();
  date_ = date;
  for (size_t i = 0; i < kLogStreamCount; ++i) {
    streams_[i].part = 0;
    streams_[i].prepared = false;
  }
  ++stats_.rotations;
}

bool Logger::currentPath(LogStream s, char* out, size_t cap) const {
  return buildLogPath(s, date_, boot_, streams_[static_cast<size_t>(s)].part, out, cap);
}

bool Logger::prepare(size_t i) {
  StreamState& st = streams_[i];
  const LogStream s = static_cast<LogStream>(i);
  char path[40];
  for (;;) {
    if (!buildLogPath(s, date_, boot_, st.part, path, sizeof(path))) return false;
    const int64_t size = fs_.size(path);
    if (size >= 0 && static_cast<uint64_t>(size) >= max_file_bytes_ && st.part < kMaxPart) {
      ++st.part;
      continue;
    }
    if (size <= 0) {
      char header[256];
      const int n = snprintf(header, sizeof(header), "%s\n", kHeaders[i]);
      if (n <= 0 || !fs_.append(path, header, static_cast<size_t>(n))) return false;
    } else if (fs_.lastByte(path) != '\n') {
      // Previous session ended mid-record: terminate the partial line so the
      // next record starts cleanly. The partial line is left for ingest to reject.
      if (!fs_.append(path, "\n", 1)) return false;
      ++stats_.lines_repaired;
    }
    break;
  }
  st.prepared = true;
  return true;
}

void Logger::onStorageError() {
  ++stats_.write_errors;
  mounted_ = false;
  stats_.mounted = false;
  fs_.unmount();
  for (size_t i = 0; i < kLogStreamCount; ++i) streams_[i].prepared = false;
  next_remount_ms_ = now_ms_ + remount_backoff_ms_;
}

bool Logger::flushStream(size_t i) {
  StreamState& st = streams_[i];
  if (st.used == 0) return true;
  if (!mounted_) return false;
  if (!st.prepared && !prepare(i)) {
    onStorageError();
    return false;
  }
  char path[40];
  currentPath(static_cast<LogStream>(i), path, sizeof(path));
  const int64_t size = fs_.size(path);
  const bool rotate = size >= 0 && static_cast<uint64_t>(size) + st.used > max_file_bytes_ && st.part < kMaxPart;
  if (size < 0 || rotate) {
    // File vanished (card swapped) or would exceed the size limit.
    if (rotate) {
      ++st.part;
      ++stats_.rotations;
    }
    st.prepared = false;
    if (!prepare(i)) {
      onStorageError();
      return false;
    }
    currentPath(static_cast<LogStream>(i), path, sizeof(path));
  }
  if (!fs_.append(path, st.buf, st.used)) {
    onStorageError();
    return false;
  }
  st.used = 0;
  return true;
}

bool Logger::write(LogStream s, const char* line, bool flush_now) {
  const size_t i = static_cast<size_t>(s);
  StreamState& st = streams_[i];
  const size_t len = line != nullptr ? strlen(line) : 0;
  if (len == 0 || len + 1 > sizeof(st.buf)) {
    ++stats_.records_dropped;
    return false;
  }
  if (st.used + len + 1 > sizeof(st.buf)) {
    flushStream(i);
  }
  if (st.used + len + 1 > sizeof(st.buf)) {
    ++stats_.records_dropped;
    if (!has_drop_[i]) {
      has_drop_[i] = true;
      first_drop_ms_[i] = now_ms_;
    }
    return false;
  }
  memcpy(st.buf + st.used, line, len);
  st.buf[st.used + len] = '\n';
  st.used += len + 1;
  ++stats_.records_written;
  if (flush_now) {
    flushStream(i);
  }
  return true;
}

bool Logger::firstDropMs(LogStream s, uint64_t& out) const {
  const size_t i = static_cast<size_t>(s);
  if (!has_drop_[i]) return false;
  out = first_drop_ms_[i];
  return true;
}

void Logger::clearDropMarkers() {
  for (size_t i = 0; i < kLogStreamCount; ++i) {
    has_drop_[i] = false;
    first_drop_ms_[i] = 0;
  }
}

bool Logger::flushAll() {
  bool ok = true;
  for (size_t i = 0; i < kLogStreamCount; ++i) {
    if (!flushStream(i)) ok = false;
  }
  return ok;
}

void Logger::service(uint64_t now_ms) {
  now_ms_ = now_ms;
  if (!mounted_) {
    if (now_ms >= next_remount_ms_) {
      if (fs_.mount() && fs_.ensureDir(kDirectory)) {
        mounted_ = true;
        stats_.mounted = true;
        ++stats_.remounts;
        flushAll();
        last_flush_ms_ = now_ms;
      } else {
        fs_.unmount();
        next_remount_ms_ = now_ms + remount_backoff_ms_;
      }
    }
    return;
  }
  if (now_ms - last_flush_ms_ >= flush_interval_ms_) {
    flushAll();
    last_flush_ms_ = now_ms;
  }
}

bool Logger::loadSession(SessionState& out) {
  if (!mounted_) return false;
  char buf[160];
  size_t len = 0;
  if (!fs_.readText(kSessionPath, buf, sizeof(buf) - 1, len)) return false;
  buf[len] = '\0';
  return parseSessionState(buf, out);
}

bool Logger::saveSession(const SessionState& s) {
  if (!mounted_) return false;
  char buf[160];
  const size_t n = formatSessionState(buf, sizeof(buf), s);
  if (n == 0) return false;
  // Write-then-rename keeps the previous state intact if power fails mid-write.
  if (!fs_.writeText(kSessionTmpPath, buf, n)) return false;
  fs_.remove(kSessionPath);
  return fs_.rename(kSessionTmpPath, kSessionPath);
}

}  // namespace shedwatch

// ------------------------------------------------------------ SD backend
#if defined(ARDUINO_ARCH_ESP32)
#include <SD.h>
#include <SPI.h>

namespace shedwatch {

bool SdFileSystem::mount() { return SD.begin(static_cast<uint8_t>(cs_pin_), SPI, spi_hz_); }

void SdFileSystem::unmount() { SD.end(); }

bool SdFileSystem::ensureDir(const char* path) { return SD.exists(path) || SD.mkdir(path); }

int64_t SdFileSystem::size(const char* path) {
  if (!SD.exists(path)) return -1;
  File f = SD.open(path, FILE_READ);
  if (!f) return -1;
  const int64_t s = static_cast<int64_t>(f.size());
  f.close();
  return s;
}

bool SdFileSystem::append(const char* path, const char* data, size_t len) {
  File f = SD.open(path, FILE_APPEND);
  if (!f) return false;
  const size_t written = f.write(reinterpret_cast<const uint8_t*>(data), len);
  f.close();  // close updates the FAT directory entry
  return written == len;
}

int SdFileSystem::lastByte(const char* path) {
  File f = SD.open(path, FILE_READ);
  if (!f) return -1;
  const size_t s = f.size();
  int c = -1;
  if (s > 0 && f.seek(s - 1)) c = f.read();
  f.close();
  return c;
}

bool SdFileSystem::readText(const char* path, char* out, size_t cap, size_t& len) {
  File f = SD.open(path, FILE_READ);
  if (!f) return false;
  len = f.read(reinterpret_cast<uint8_t*>(out), cap);
  f.close();
  return true;
}

bool SdFileSystem::writeText(const char* path, const char* data, size_t len) {
  File f = SD.open(path, FILE_WRITE);
  if (!f) return false;
  const size_t written = f.write(reinterpret_cast<const uint8_t*>(data), len);
  f.close();
  return written == len;
}

bool SdFileSystem::remove(const char* path) { return SD.remove(path); }

bool SdFileSystem::rename(const char* from, const char* to) { return SD.rename(from, to); }

}  // namespace shedwatch
#endif
