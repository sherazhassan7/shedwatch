// Runtime configuration and service commands.
//
// /CONFIG.TXT on the microSD card carries per-logger values so that one
// firmware image serves every logger:
//
//     # Shedwatch logger configuration
//     logger_id=SW-L03
//     gain_v_per_mv=0.4071
//     quadratic_v_per_mv2=0
//     noise_floor_mv=2.6
//
// Over USB serial the logger accepts single-line commands:
//     T<unix seconds>   set the RTC (UTC), e.g. "T1740787200"
//     S                 print a status line
//     F                 flush all log buffers
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "rms.h"

namespace shedwatch {

constexpr size_t kLoggerIdCapacity = 16;

struct RuntimeConfig {
  char logger_id[kLoggerIdCapacity] = "SW-L00";
  RmsCalibration calibration;
  bool logger_id_set = false;
  bool calibration_set = false;
};

// Logger identifiers: 1-15 characters from [A-Z0-9-], e.g. "SW-L03".
bool isValidLoggerId(const char* id);

// Parses key=value text. Unknown keys, malformed numbers or an invalid
// identifier/calibration make the parse fail with a message in `error`; in
// that case `out` is left unchanged and the logger keeps its defaults.
bool parseRuntimeConfig(const char* text, RuntimeConfig& out, char* error, size_t error_cap);

enum class CommandType : uint8_t { None, SetTime, Status, Flush, Invalid };

struct Command {
  CommandType type = CommandType::None;
  int64_t epoch_s = 0;
};

Command parseCommand(const char* line);

}  // namespace shedwatch
