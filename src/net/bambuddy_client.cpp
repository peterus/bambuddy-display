#include "net/bambuddy_client.h"

#include <stdio.h>

namespace pocket {

const char* fetchErrorName(FetchError e) {
  switch (e) {
    case FetchError::None:
      return "None";
    case FetchError::WifiDown:
      return "WifiDown";
    case FetchError::Unreachable:
      return "Unreachable";
    case FetchError::Unauthorized:
      return "Unauthorized";
    case FetchError::HttpStatus:
      return "HttpStatus";
    case FetchError::Parse:
      return "Parse";
  }
  return "?";
}

PollOutcome toPollOutcome(FetchError e) {
  switch (e) {
    case FetchError::None:
      return PollOutcome::Ok;
    case FetchError::WifiDown:
    case FetchError::Unreachable:
      return PollOutcome::Unreachable;
    case FetchError::Unauthorized:
      return PollOutcome::Unauthorized;
    case FetchError::HttpStatus:
    case FetchError::Parse:
      break;
  }
  return PollOutcome::Error;
}

namespace {

// snprintf wrapper: false on encoding error or truncation.
template <typename... Args>
bool formatInto(char* buf, size_t size, const char* fmt, Args... args) {
  if (buf == nullptr || size == 0) return false;
  int n = snprintf(buf, size, fmt, args...);
  return n >= 0 && static_cast<size_t>(n) < size;
}

}  // namespace

bool buildStatusPath(int32_t printerId, char* buf, size_t size) {
  return formatInto(buf, size, "/api/v1/printers/%ld/status", static_cast<long>(printerId));
}

bool buildPendingQueuePath(int32_t printerId, char* buf, size_t size) {
  if (printerId < 0) return formatInto(buf, size, "%s", "/api/v1/queue/?status=pending");
  return formatInto(buf, size, "/api/v1/queue/?printer_id=%ld&status=pending",
                    static_cast<long>(printerId));
}

namespace {

/// Unreserved URL characters plus '/' (for IANA zone names).
bool urlSafe(const char* s) {
  if (s == nullptr || *s == '\0') return false;
  for (; *s != '\0'; ++s) {
    const char c = *s;
    const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                    c == '-' || c == '_' || c == '.' || c == '~' || c == '/';
    if (!ok) return false;
  }
  return true;
}

}  // namespace

bool buildHistoryPath(const char* day, const char* tz, int limit, char* buf, size_t size) {
  if (!urlSafe(day) || tz == nullptr || *tz == '\0' || limit < 1) return false;
  // '/' in the zone name is encoded: Bambuddy decodes the query either way,
  // but a literal '/' in a query is easy for proxies to mangle. '+'
  // ("Etc/GMT+5") must be: a query decodes it as a space.
  char zone[3 * 48];
  size_t n = 0;
  for (const char* p = tz; *p != '\0'; ++p) {
    const char one[2] = {*p, '\0'};
    const char* hex = *p == '/' ? "2F" : *p == '+' ? "2B" : nullptr;
    if (hex == nullptr && !urlSafe(one)) return false;
    if (n + (hex != nullptr ? 3 : 1) >= sizeof zone) return false;
    if (hex != nullptr) {
      zone[n++] = '%';
      zone[n++] = hex[0];
      zone[n++] = hex[1];
    } else {
      zone[n++] = *p;
    }
  }
  zone[n] = '\0';
  return formatInto(buf, size, "/api/v1/archives/prints?date_from=%s&date_to=%s&tz=%s&limit=%d",
                    day, day, zone, limit);
}

PollSnapshot& pollAll(IBambuddyClient& client, int64_t nowEpoch, PollSnapshot& snap,
                      AmsSnapshot* ams) {
  snap = PollSnapshot{};
  if (ams != nullptr) *ams = AmsSnapshot{};
  snap.epoch = nowEpoch;

  PrinterList printers;
  FetchResult r = client.fetchPrinters(printers);
  if (!r.ok()) {
    snap.outcome = toPollOutcome(r.error);
    return snap;
  }

  for (uint8_t i = 0; i < printers.count && snap.printerCount < kMaxPrinters; ++i) {
    const Printer& p = printers.items[i];
    if (!p.isActive) continue;
    PrinterStatus& st = snap.printers[snap.printerCount];
    AmsInfo* a = ams != nullptr ? &ams->printers[snap.printerCount] : nullptr;
    r = client.fetchStatus(p.id, st, a);
    if (!r.ok()) {
      st = PrinterStatus{};
      if (a != nullptr) *a = AmsInfo{};
      if (r.error != FetchError::HttpStatus && r.error != FetchError::Parse) {
        // Transport or auth failure: the whole poll is unusable.
        snap.outcome = toPollOutcome(r.error);
        return snap;
      }
      // Only this printer's status is broken: keep it, marked unavailable.
      st.id = p.id;
      copyString(st.name, p.name);
      st.available = false;
    } else {
      // The printer list is authoritative for identity; a status body with a
      // missing or different id must not merge printers' alert state.
      st.id = p.id;
      if (st.name[0] == '\0') copyString(st.name, p.name);
    }
    ++snap.printerCount;
  }
  snap.outcome = PollOutcome::Ok;
  return snap;
}

}  // namespace pocket
