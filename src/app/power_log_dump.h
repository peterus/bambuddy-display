#pragma once
// Serial commands for the power log (platform/power_log.h), read from the
// USB serial port while a terminal is attached:
//
//   powerlog        dumps all records as CSV, oldest first
//   powerlog clear  erases the log
//
// The dump is printed a few records per loop pass (poll()), so the app
// keeps handling keys and timeouts while it runs. Output lines:
//   # powerlog: <n> records
//   <CSV header>            (powerLogCsvHeader())
//   <one CSV row per record>
//   # powerlog end: <n> rows
// tools/powerlog_analyze.py reads such a capture.

#include <stddef.h>
#include <stdint.h>

#include "platform/power_log.h"

namespace pocket {

class PowerLogDump {
 public:
  using LineSink = void (*)(const char* line);

  PowerLogDump(PowerLog& log, LineSink sink) : log_(log), sink_(sink) {}

  /// One received character; a line end runs the command.
  void feed(char c);
  /// Continues a running dump: visits at most `maxSlots` flash slots.
  void poll(uint32_t maxSlots = 32);
  bool busy() const { return busy_; }

 private:
  void run(const char* line);

  PowerLog& log_;
  LineSink sink_;
  char line_[24] = {};
  size_t len_ = 0;
  bool overflow_ = false;
  bool busy_ = false;
  uint32_t rows_ = 0;
  PowerLog::Cursor cursor_;
};

}  // namespace pocket
