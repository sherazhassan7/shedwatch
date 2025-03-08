#include "settings.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace shedwatch {

namespace {

void setError(char* error, size_t cap, const char* msg, int line) {
  if (error != nullptr && cap > 0) snprintf(error, cap, "line %d: %s", line, msg);
}

// Trims leading/trailing whitespace in place and returns the start.
char* trim(char* s) {
  while (*s != '\0' && isspace(static_cast<unsigned char>(*s))) ++s;
  char* end = s + strlen(s);
  while (end > s && isspace(static_cast<unsigned char>(end[-1]))) --end;
  *end = '\0';
  return s;
}

bool parseFloat(const char* s, float& out) {
  if (*s == '\0') return false;
  char* end = nullptr;
  const float v = strtof(s, &end);
  if (end == s || *end != '\0') return false;
  out = v;
  return true;
}

}  // namespace

bool isValidLoggerId(const char* id) {
  if (id == nullptr) return false;
  const size_t n = strlen(id);
  if (n == 0 || n >= kLoggerIdCapacity) return false;
  for (size_t i = 0; i < n; ++i) {
    const char c = id[i];
    if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-')) return false;
  }
  return true;
}

bool parseRuntimeConfig(const char* text, RuntimeConfig& out, char* error, size_t error_cap) {
  if (text == nullptr) {
    setError(error, error_cap, "no text", 0);
    return false;
  }
  RuntimeConfig cfg = out;
  bool cal_touched = false;
  int line_no = 0;
  const char* p = text;
  while (*p != '\0') {
    ++line_no;
    const char* eol = strchr(p, '\n');
    const size_t len = eol != nullptr ? static_cast<size_t>(eol - p) : strlen(p);
    char buf[96];
    if (len >= sizeof(buf)) {
      setError(error, error_cap, "line too long", line_no);
      return false;
    }
    memcpy(buf, p, len);
    buf[len] = '\0';
    char* line = trim(buf);
    if (*line != '\0' && *line != '#') {
      char* eq = strchr(line, '=');
      if (eq == nullptr) {
        setError(error, error_cap, "expected key=value", line_no);
        return false;
      }
      *eq = '\0';
      const char* key = trim(line);
      char* value = trim(eq + 1);
      if (strcmp(key, "logger_id") == 0) {
        if (!isValidLoggerId(value)) {
          setError(error, error_cap, "invalid logger_id", line_no);
          return false;
        }
        strncpy(cfg.logger_id, value, sizeof(cfg.logger_id) - 1);
        cfg.logger_id[sizeof(cfg.logger_id) - 1] = '\0';
        cfg.logger_id_set = true;
      } else if (strcmp(key, "gain_v_per_mv") == 0) {
        if (!parseFloat(value, cfg.calibration.gain_v_per_mv)) {
          setError(error, error_cap, "invalid gain_v_per_mv", line_no);
          return false;
        }
        cal_touched = true;
      } else if (strcmp(key, "quadratic_v_per_mv2") == 0) {
        if (!parseFloat(value, cfg.calibration.quadratic_v_per_mv2)) {
          setError(error, error_cap, "invalid quadratic_v_per_mv2", line_no);
          return false;
        }
        cal_touched = true;
      } else if (strcmp(key, "noise_floor_mv") == 0) {
        if (!parseFloat(value, cfg.calibration.noise_floor_mv)) {
          setError(error, error_cap, "invalid noise_floor_mv", line_no);
          return false;
        }
        cal_touched = true;
      } else {
        setError(error, error_cap, "unknown key", line_no);
        return false;
      }
    }
    if (eol == nullptr) break;
    p = eol + 1;
  }
  if (cal_touched) {
    if (!cfg.calibration.isValid()) {
      setError(error, error_cap, "calibration outside plausible range", line_no);
      return false;
    }
    cfg.calibration_set = true;
  }
  out = cfg;
  return true;
}

Command parseCommand(const char* line) {
  Command c;
  if (line == nullptr || line[0] == '\0') return c;
  switch (line[0]) {
    case 'T': {
      char* end = nullptr;
      const long long v = strtoll(line + 1, &end, 10);
      if (end == line + 1 || *end != '\0' || v <= 0) {
        c.type = CommandType::Invalid;
      } else {
        c.type = CommandType::SetTime;
        c.epoch_s = static_cast<int64_t>(v);
      }
      return c;
    }
    case 'S':
      c.type = line[1] == '\0' ? CommandType::Status : CommandType::Invalid;
      return c;
    case 'F':
      c.type = line[1] == '\0' ? CommandType::Flush : CommandType::Invalid;
      return c;
    default:
      c.type = CommandType::Invalid;
      return c;
  }
}

}  // namespace shedwatch
