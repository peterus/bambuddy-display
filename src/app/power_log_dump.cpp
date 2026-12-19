#include "app/power_log_dump.h"

#include <stdio.h>
#include <string.h>

namespace pocket {

void PowerLogDump::feed(char c) {
  if (c != '\n' && c != '\r') {
    if (len_ + 1 < sizeof line_) {
      line_[len_++] = c;
    } else {
      overflow_ = true;  // dropped as a whole at the line end
    }
    return;
  }
  line_[len_] = '\0';
  const bool drop = overflow_;
  len_ = 0;
  overflow_ = false;
  // Trim spaces; empty lines (also the \n of \r\n) do nothing.
  char* start = line_;
  while (*start == ' ' || *start == '\t') ++start;
  char* end = start + strlen(start);
  while (end > start && (end[-1] == ' ' || end[-1] == '\t')) *--end = '\0';
  if (*start == '\0' && !drop) return;
  run(drop ? "" : start);
}

void PowerLogDump::run(const char* line) {
  char out[48];
  if (strcmp(line, "powerlog") == 0) {
    snprintf(out, sizeof out, "# powerlog: %lu records",
             static_cast<unsigned long>(log_.summary().count));
    sink_(out);
    sink_(powerLogCsvHeader());
    cursor_ = log_.begin();
    rows_ = 0;
    busy_ = true;
    poll(0);  // an empty log ends at once
  } else if (strcmp(line, "powerlog clear") == 0) {
    busy_ = false;
    sink_(log_.clear() ? "# powerlog cleared" : "# powerlog clear FAILED");
  } else {
    sink_("# commands: powerlog, powerlog clear");
  }
}

void PowerLogDump::poll(uint32_t maxSlots) {
  if (!busy_) return;
  uint32_t seq = 0;
  PowerEvent e;
  char row[192];
  uint32_t budget = maxSlots;
  while (budget > 0 && !cursor_.done()) {
    const uint32_t before = cursor_.index;
    const bool found = log_.next(cursor_, budget, seq, e);
    const uint32_t used = cursor_.index - before;
    budget = used >= budget ? 0 : budget - used;
    if (found) {
      formatPowerLogCsv(seq, e, row, sizeof row);
      sink_(row);
      ++rows_;
    }
  }
  if (!cursor_.done()) return;
  busy_ = false;
  snprintf(row, sizeof row, "# powerlog end: %lu rows", static_cast<unsigned long>(rows_));
  sink_(row);
}

}  // namespace pocket
