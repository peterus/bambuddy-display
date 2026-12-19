#include "core/json_parse.h"

#include <ArduinoJson.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "core/time_util.h"

namespace pocket {

// --- MemorySource ------------------------------------------------------------

int MemorySource::read() {
  if (pos_ >= len_) return -1;
  return static_cast<unsigned char>(data_[pos_++]);
}

size_t MemorySource::readBytes(char* buffer, size_t length) {
  size_t n = len_ - pos_;
  if (n > length) n = length;
  if (n > 0) memcpy(buffer, data_ + pos_, n);
  pos_ += n;
  return n;
}

const char* parseResultName(ParseResult r) {
  switch (r) {
    case ParseResult::Ok:
      return "Ok";
    case ParseResult::InvalidJson:
      return "InvalidJson";
    case ParseResult::NoMemory:
      return "NoMemory";
    case ParseResult::WrongShape:
      return "WrongShape";
    case ParseResult::TooLarge:
      return "TooLarge";
  }
  return "?";
}

namespace {

size_t g_lastPeakBytes = 0;

// --- Memory budget -------------------------------------------------------------

/// ArduinoJson allocator that refuses to hold more than `budget` bytes at once
/// (so a hostile or unexpected response yields NoMemory instead of exhausting
/// the heap) and records the peak for lastParsePeakBytes().
class BudgetAllocator : public ArduinoJson::Allocator {
 public:
  explicit BudgetAllocator(size_t budget) : budget_(budget) {}
  BudgetAllocator(const BudgetAllocator&) = delete;
  BudgetAllocator& operator=(const BudgetAllocator&) = delete;
  ~BudgetAllocator() { g_lastPeakBytes = peak_; }

  void* allocate(size_t size) override {
    if (size > budget_ - used_) return nullptr;
    Header* h = static_cast<Header*>(malloc(sizeof(Header) + size));
    if (h == nullptr) return nullptr;
    h->size = size;
    grow(size);
    return h + 1;
  }

  void deallocate(void* ptr) override {
    if (ptr == nullptr) return;
    Header* h = static_cast<Header*>(ptr) - 1;
    used_ -= h->size;
    free(h);
  }

  void* reallocate(void* ptr, size_t newSize) override {
    if (ptr == nullptr) return allocate(newSize);
    Header* h = static_cast<Header*>(ptr) - 1;
    size_t oldSize = h->size;
    if (newSize > oldSize && newSize - oldSize > budget_ - used_) return nullptr;
    Header* nh = static_cast<Header*>(realloc(h, sizeof(Header) + newSize));
    if (nh == nullptr) return nullptr;
    nh->size = newSize;
    used_ -= oldSize;
    grow(newSize);
    return nh + 1;
  }

 private:
  struct alignas(alignof(max_align_t)) Header {
    size_t size;
  };

  void grow(size_t n) {
    used_ += n;
    if (used_ > peak_) peak_ = used_;
  }

  size_t budget_;
  size_t used_ = 0;
  size_t peak_ = 0;
};

ParseResult fromError(DeserializationError err) {
  if (err == DeserializationError::Ok) return ParseResult::Ok;
  if (err == DeserializationError::NoMemory) return ParseResult::NoMemory;
  return ParseResult::InvalidJson;  // EmptyInput, IncompleteInput, InvalidInput, TooDeep
}

// --- Value helpers (JSON null / missing / wrong type -> default) -------------

bool toDouble(JsonVariantConst v, double& out) {
  if (v.is<double>()) {
    out = v.as<double>();
    return true;
  }
  const char* s = v.as<const char*>();
  if (s == nullptr || *s == '\0') return false;
  char* end = nullptr;
  double d = strtod(s, &end);
  if (end == s || *end != '\0') return false;
  out = d;
  return true;
}

int32_t intOr(JsonVariantConst v, int32_t def, int32_t lo = INT32_MIN, int32_t hi = INT32_MAX) {
  if (v.is<int32_t>()) {
    int32_t i = v.as<int32_t>();
    return (i < lo || i > hi) ? def : i;
  }
  double d;
  if (!toDouble(v, d) || d != d || d < lo || d > hi) return def;
  return static_cast<int32_t>(d);
}

/// Finite values are clamped to +-kFloatLimit before the cast to float (an
/// out-of-range double -> float conversion is undefined); NaN/inf -> def.
constexpr double kFloatLimit = 1e6;

float floatOr(JsonVariantConst v, float def) {
  double d;
  if (!toDouble(v, d) || !isfinite(d)) return def;
  if (d > kFloatLimit) d = kFloatLimit;
  if (d < -kFloatLimit) d = -kFloatLimit;
  return static_cast<float>(d);
}

bool boolOr(JsonVariantConst v, bool def) {
  return v.is<bool>() ? v.as<bool>() : def;
}

/// String value or nullptr (null, missing, non-string).
const char* strOrNull(JsonVariantConst v) {
  return v.as<const char*>();
}

/// First non-empty string of a and b, or nullptr.
const char* firstNonEmpty(JsonVariantConst a, JsonVariantConst b) {
  const char* s = strOrNull(a);
  if (s != nullptr && *s != '\0') return s;
  return strOrNull(b);
}

template <typename T>
void saturatingIncrement(T& counter) {
  if (counter != static_cast<T>(~T(0))) ++counter;
}

// --- Streaming array walker ----------------------------------------------------

/// Custom ArduinoJson reader over a ByteSource with one byte of push-back, so
/// the walker can peek at the next token before handing the stream over.
/// Reads at most kMaxResponseBytes from the source; beyond that it reports
/// end of stream and tooLarge() becomes true.
class PeekReader {
 public:
  explicit PeekReader(ByteSource& src) : src_(src) {}

  int read() {
    if (pending_ >= 0) {
      int c = pending_;
      pending_ = -1;
      return c;
    }
    if (consumed_ >= kMaxResponseBytes) {
      // At the cap: a genuine end of stream is fine, more data is not.
      if (!tooLarge_ && src_.read() >= 0) tooLarge_ = true;
      return -1;
    }
    int c = src_.read();
    if (c >= 0) ++consumed_;
    return c;
  }

  size_t readBytes(char* buffer, size_t length) {
    size_t n = 0;
    if (length > 0 && pending_ >= 0) {
      buffer[0] = static_cast<char>(pending_);
      pending_ = -1;
      n = 1;
    }
    size_t want = length - n;
    const size_t room = kMaxResponseBytes - consumed_;
    if (want > 0 && room == 0) {
      read();  // at the cap: returns -1, flags tooLarge() if data follows
      return n;
    }
    if (want > room) want = room;
    const size_t got = src_.readBytes(buffer + n, want);
    consumed_ += got;
    return n + got;
  }

  bool tooLarge() const { return tooLarge_; }

  void unread(int c) { pending_ = c; }

  int readNonSpace() {
    int c;
    do {
      c = read();
    } while (c == ' ' || c == '\t' || c == '\n' || c == '\r');
    return c;
  }

 private:
  ByteSource& src_;
  int pending_ = -1;
  size_t consumed_ = 0;
  bool tooLarge_ = false;
};

/// True if `c` can start a JSON value.
bool startsJsonValue(int c) {
  return c == '{' || c == '[' || c == '"' || c == '-' || (c >= '0' && c <= '9') || c == 't' ||
         c == 'f' || c == 'n';
}

/// Result for a value that does not start with the expected bracket: valid
/// JSON of another type is WrongShape, anything else (including end of
/// input and a stray closing bracket) is InvalidJson.
ParseResult classifyNonMatching(int c) {
  return startsJsonValue(c) ? ParseResult::WrongShape : ParseResult::InvalidJson;
}

/// A parse that hit the byte cap is TooLarge, whatever error the truncated
/// input produced.
ParseResult capped(const PeekReader& reader, ParseResult r) {
  return reader.tooLarge() ? ParseResult::TooLarge : r;
}

template <typename OnElement>
ParseResult walkArrayElements(PeekReader& reader, JsonDocument& doc, const JsonDocument& filter,
                              OnElement&& onElement) {
  int c = reader.readNonSpace();
  if (c != '[') return classifyNonMatching(c);
  c = reader.readNonSpace();
  if (c == ']') return ParseResult::Ok;

  for (size_t count = 0;; ++count) {
    if (count >= kMaxArrayElements) return ParseResult::TooLarge;
    // ArduinoJson's filter silently skips some invalid tokens, so check the
    // element's first byte ourselves.
    if (c != '{') return classifyNonMatching(c);
    reader.unread(c);
    DeserializationError err =
        deserializeJson(doc, reader, DeserializationOption::Filter(filter));
    if (err) return fromError(err);
    if (!doc.is<JsonObjectConst>()) return ParseResult::WrongShape;
    onElement(doc.as<JsonObjectConst>());

    c = reader.readNonSpace();
    if (c == ']') return ParseResult::Ok;
    if (c != ',') return ParseResult::InvalidJson;
    c = reader.readNonSpace();
  }
}

/// Walks a top-level JSON array one element at a time: each element is
/// deserialized (through `filter`) into a document that is reused, so peak
/// RAM is one filtered element. Calls onElement(JsonObjectConst) per element;
/// a non-object element is WrongShape. More than kMaxArrayElements elements
/// or kMaxResponseBytes bytes is TooLarge.
template <typename OnElement>
ParseResult walkArray(ByteSource& in, const JsonDocument& filter, OnElement&& onElement) {
  BudgetAllocator alloc(kParseBudgetBytes);
  JsonDocument doc(&alloc);
  PeekReader reader(in);
  return capped(reader, walkArrayElements(reader, doc, filter, onElement));
}

// --- Element readers -------------------------------------------------------------

void readHms(JsonObjectConst o, HmsError& e) {
  e = HmsError{};
  copyString(e.code, strOrNull(o["code"]));
  copyString(e.fullCode, strOrNull(o["full_code"]));
  e.severity = static_cast<uint8_t>(intOr(o["severity"], 0, 0, UINT8_MAX));
  e.module = static_cast<int16_t>(intOr(o["module"], 0, INT16_MIN, INT16_MAX));
  copyString(e.description, strOrNull(o["description"]));
}

bool queueItemLess(const QueueItem& a, const QueueItem& b) {
  if (a.position != b.position) return a.position < b.position;
  return a.id < b.id;
}

/// Inserts `item` keeping out.items sorted and at most kMaxQueueItems long
/// (the largest entry falls off when full).
void insertSorted(QueueSnapshot& out, const QueueItem& item) {
  size_t i = 0;
  while (i < out.count && !queueItemLess(item, out.items[i])) ++i;
  if (i >= kMaxQueueItems) return;
  size_t last = out.count < kMaxQueueItems ? out.count : kMaxQueueItems - 1;
  for (size_t j = last; j > i; --j) out.items[j] = out.items[j - 1];
  out.items[i] = item;
  if (out.count < kMaxQueueItems) ++out.count;
}

void readQueueItem(JsonObjectConst o, QueueItem& q, QueueStatus status) {
  q = QueueItem{};
  q.id = intOr(o["id"], 0);
  q.printerId = intOr(o["printer_id"], -1);
  copyString(q.printerName, strOrNull(o["printer_name"]));
  copyString(q.name, firstNonEmpty(o["archive_name"], o["library_file_name"]));
  q.position = intOr(o["position"], 0);
  q.status = status;
  q.printTimeSec = static_cast<uint32_t>(intOr(o["print_time_seconds"], 0, 0, INT32_MAX));
  copyString(q.waitingReason, strOrNull(o["waiting_reason"]));
  q.manualStart = boolOr(o["manual_start"], false);
  const char* sched = strOrNull(o["scheduled_time"]);
  int64_t epoch = 0;
  if (sched != nullptr && parseIso8601(sched, epoch)) q.scheduledEpoch = epoch;
}

/// tray_color "RRGGBBAA" -> 0xRRGGBB. Fully transparent ("…00", Bambu's
/// "no colour") and malformed values yield false.
bool parseTrayColor(const char* s, uint32_t& rgb) {
  if (s == nullptr || strlen(s) != 8) return false;
  uint32_t v = 0;
  for (int i = 0; i < 8; ++i) {
    const char c = s[i];
    uint32_t d;
    if (c >= '0' && c <= '9') {
      d = static_cast<uint32_t>(c - '0');
    } else if (c >= 'a' && c <= 'f') {
      d = static_cast<uint32_t>(c - 'a' + 10);
    } else if (c >= 'A' && c <= 'F') {
      d = static_cast<uint32_t>(c - 'A' + 10);
    } else {
      return false;
    }
    v = (v << 4) | d;
  }
  if ((v & 0xFF) == 0) return false;
  rgb = v >> 8;
  return true;
}

void readTray(JsonObjectConst o, AmsTray& t) {
  t = AmsTray{};
  t.id = static_cast<int16_t>(intOr(o["id"], 0, INT16_MIN, INT16_MAX));
  const char* type = strOrNull(o["tray_type"]);
  t.loaded = type != nullptr && *type != '\0';
  copyString(t.material, type);
  t.hasColor = parseTrayColor(strOrNull(o["tray_color"]), t.colorRgb);
  t.remainPct = static_cast<int8_t>(intOr(o["remain"], -1, 0, 100));
}

void readAmsUnit(JsonObjectConst o, AmsUnit& u) {
  u = AmsUnit{};
  u.id = static_cast<int16_t>(intOr(o["id"], 0, INT16_MIN, INT16_MAX));
  u.humidityPct = static_cast<int8_t>(intOr(o["humidity"], -1, 0, 100));
  double temp;
  u.hasTemp = toDouble(o["temp"], temp) && isfinite(temp);
  u.tempC = floatOr(o["temp"], 0);
  for (JsonVariantConst v : o["tray"].as<JsonArrayConst>()) {
    if (!v.is<JsonObjectConst>()) continue;
    if (u.trayCount >= kAmsSlots) break;
    readTray(v.as<JsonObjectConst>(), u.trays[u.trayCount++]);
  }
}

void readAms(JsonObjectConst o, AmsInfo& a) {
  a.trayNow = static_cast<int16_t>(intOr(o["tray_now"], -1, INT16_MIN, INT16_MAX));
  for (JsonVariantConst v : o["ams"].as<JsonArrayConst>()) {
    if (!v.is<JsonObjectConst>()) continue;
    if (a.unitCount >= kMaxAmsUnits) {
      saturatingIncrement(a.unitsDropped);
      continue;
    }
    readAmsUnit(v.as<JsonObjectConst>(), a.units[a.unitCount++]);
  }
  for (JsonVariantConst v : o["vt_tray"].as<JsonArrayConst>()) {
    if (!v.is<JsonObjectConst>()) continue;
    if (a.externalCount >= kMaxExternalSpools) break;
    readTray(v.as<JsonObjectConst>(), a.external[a.externalCount++]);
  }
}

void readHistoryItem(JsonObjectConst o, HistoryItem& h) {
  h = HistoryItem{};
  h.id = intOr(o["id"], 0);
  h.printerId = intOr(o["printer_id"], -1);
  copyString(h.printerName, strOrNull(o["printer_name"]));
  copyString(h.name, strOrNull(o["print_name"]));
  h.result = parsePrintResult(strOrNull(o["status"]));
  int64_t epoch = 0;
  const char* s = strOrNull(o["started_at"]);
  if (s != nullptr && parseIso8601(s, epoch)) h.startEpoch = epoch;
  s = strOrNull(o["completed_at"]);
  if (s != nullptr && parseIso8601(s, epoch)) h.endEpoch = epoch;
  h.durationSec = static_cast<uint32_t>(intOr(o["duration_seconds"], 0, 0, INT32_MAX));
  if (h.durationSec == 0 && h.startEpoch > 0 && h.endEpoch > h.startEpoch &&
      h.endEpoch - h.startEpoch <= INT32_MAX) {
    h.durationSec = static_cast<uint32_t>(h.endEpoch - h.startEpoch);
  }
}

/// Newest end first; ties by id, higher first.
bool historyNewer(const HistoryItem& a, const HistoryItem& b) {
  if (a.endEpoch != b.endEpoch) return a.endEpoch > b.endEpoch;
  return a.id > b.id;
}

/// Inserts `item` keeping out.items sorted newest first and at most
/// kMaxHistoryItems long (the oldest falls off when full).
void insertNewest(HistorySnapshot& out, const HistoryItem& item) {
  size_t i = 0;
  while (i < out.count && !historyNewer(item, out.items[i])) ++i;
  if (i >= kMaxHistoryItems) return;
  size_t last = out.count < kMaxHistoryItems ? out.count : kMaxHistoryItems - 1;
  for (size_t j = last; j > i; --j) out.items[j] = out.items[j - 1];
  out.items[i] = item;
  if (out.count < kMaxHistoryItems) ++out.count;
}

// --- Streaming object walker -------------------------------------------------------

/// Reads the rest of a JSON string (the opening quote is consumed) and keeps
/// its first `size - 1` raw bytes in `buf`. False at end of input or on a
/// control character.
bool readJsonString(PeekReader& r, char* buf, size_t size) {
  size_t n = 0;
  for (;;) {
    int c = r.read();
    if (c < 0 || c < 0x20) return false;
    if (c == '"') break;
    if (c == '\\') {
      c = r.read();
      if (c < 0) return false;
    }
    if (buf != nullptr && n + 1 < size) buf[n++] = static_cast<char>(c);
  }
  if (buf != nullptr && size > 0) buf[n] = '\0';
  return true;
}

/// Skips one JSON value (string, number, literal, object or array) without
/// storing it. Only checks what it needs to find the value's end: brackets
/// must balance and strings must be terminated; the byte cap of the reader
/// bounds the work.
ParseResult skipJsonValue(PeekReader& r) {
  int c = r.readNonSpace();
  if (c == '"') return readJsonString(r, nullptr, 0) ? ParseResult::Ok : ParseResult::InvalidJson;
  if (c == '{' || c == '[') {
    int depth = 1;
    while (depth > 0) {
      c = r.read();
      if (c < 0) return ParseResult::InvalidJson;
      if (c == '"') {
        if (!readJsonString(r, nullptr, 0)) return ParseResult::InvalidJson;
      } else if (c == '{' || c == '[') {
        if (++depth > 32) return ParseResult::InvalidJson;  // as ArduinoJson's nesting limit
      } else if (c == '}' || c == ']') {
        --depth;
      }
    }
    return ParseResult::Ok;
  }
  if (!startsJsonValue(c)) return ParseResult::InvalidJson;
  // Number or literal: up to the next structural character.
  do {
    c = r.read();
  } while ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '-' || c == '+' ||
           c == '.' || c == 'E');
  r.unread(c);
  return ParseResult::Ok;
}

/// Walks a top-level JSON object, handing the array member `arrayKey` to
/// walkArrayElements() (one element in memory at a time) and skipping every
/// other member. A missing member is fine (nothing is reported).
template <typename OnElement>
ParseResult walkObjectArray(ByteSource& in, const char* arrayKey, const JsonDocument& filter,
                            OnElement&& onElement) {
  BudgetAllocator alloc(kParseBudgetBytes);
  JsonDocument doc(&alloc);
  PeekReader reader(in);
  int c = reader.readNonSpace();
  if (c != '{') return capped(reader, classifyNonMatching(c));
  c = reader.readNonSpace();
  if (c == '}') return ParseResult::Ok;
  for (;;) {
    char key[24];
    if (c != '"' || !readJsonString(reader, key, sizeof key) || reader.readNonSpace() != ':') {
      return capped(reader, ParseResult::InvalidJson);
    }
    ParseResult r = strcmp(key, arrayKey) == 0 ? walkArrayElements(reader, doc, filter, onElement)
                                               : skipJsonValue(reader);
    if (r != ParseResult::Ok) return capped(reader, r);
    c = reader.readNonSpace();
    if (c == '}') return ParseResult::Ok;
    if (c != ',') return capped(reader, ParseResult::InvalidJson);
    c = reader.readNonSpace();
  }
}

}  // namespace

// --- Public parsers --------------------------------------------------------------

ParseResult parsePrinters(ByteSource& in, PrinterList& out) {
  out = PrinterList{};
  JsonDocument filter;
  filter["id"] = true;
  filter["name"] = true;
  filter["model"] = true;
  filter["is_active"] = true;

  return walkArray(in, filter, [&out](JsonObjectConst o) {
    if (out.count >= kMaxPrinters) {
      saturatingIncrement(out.dropped);
      return;
    }
    Printer& p = out.items[out.count++];
    p = Printer{};
    p.id = intOr(o["id"], 0);
    copyString(p.name, strOrNull(o["name"]));
    copyString(p.model, strOrNull(o["model"]));
    p.isActive = boolOr(o["is_active"], true);
  });
}

ParseResult parsePrinters(const char* json, size_t length, PrinterList& out) {
  MemorySource src(json, length);
  return parsePrinters(src, out);
}

ParseResult parsePrinterStatus(ByteSource& in, PrinterStatus& out, AmsInfo* ams) {
  out = PrinterStatus{};
  if (ams != nullptr) *ams = AmsInfo{};
  JsonDocument filter;
  for (const char* key : {"id", "name", "connected", "state", "current_print", "subtask_name",
                          "stg_cur_name", "progress", "remaining_time", "layer_num",
                          "total_layers", "door_open", "wifi_signal", "tray_now"}) {
    filter[key] = true;
  }
  for (const char* key :
       {"nozzle", "nozzle_target", "bed", "bed_target", "chamber", "chamber_target"}) {
    filter["temperatures"][key] = true;
  }
  for (const char* key : {"code", "full_code", "severity", "module", "description"}) {
    filter["hms_errors"][0][key] = true;
  }
  if (ams != nullptr) {
    for (const char* key : {"id", "humidity", "temp"}) filter["ams"][0][key] = true;
    for (const char* key : {"id", "tray_type", "tray_color", "remain"}) {
      filter["ams"][0]["tray"][0][key] = true;
      filter["vt_tray"][0][key] = true;
    }
  }

  BudgetAllocator alloc(kParseBudgetBytes);
  JsonDocument doc(&alloc);
  PeekReader reader(in);
  int c = reader.readNonSpace();
  if (c != '{') return capped(reader, classifyNonMatching(c));
  reader.unread(c);
  DeserializationError err =
      deserializeJson(doc, reader, DeserializationOption::Filter(filter));
  if (err) return capped(reader, fromError(err));
  if (!doc.is<JsonObjectConst>()) return ParseResult::WrongShape;
  JsonObjectConst o = doc.as<JsonObjectConst>();

  out.id = intOr(o["id"], 0);
  copyString(out.name, strOrNull(o["name"]));
  out.connected = boolOr(o["connected"], false);
  const char* state = strOrNull(o["state"]);
  out.state = parsePrintState(state);
  copyString(out.stateRaw, state);
  copyString(out.jobName, firstNonEmpty(o["subtask_name"], o["current_print"]));
  copyString(out.stageName, strOrNull(o["stg_cur_name"]));
  out.progress = floatOr(o["progress"], -1);  // missing/null = unknown
  out.remainingMin = intOr(o["remaining_time"], -1);
  out.layerNum = intOr(o["layer_num"], 0);
  out.totalLayers = intOr(o["total_layers"], 0);

  JsonObjectConst t = o["temperatures"];
  out.temps.nozzle = floatOr(t["nozzle"], 0);
  out.temps.nozzleTarget = floatOr(t["nozzle_target"], 0);
  out.temps.bed = floatOr(t["bed"], 0);
  out.temps.bedTarget = floatOr(t["bed_target"], 0);
  out.temps.hasChamber = !t["chamber"].isNull();
  out.temps.chamber = floatOr(t["chamber"], 0);
  out.temps.chamberTarget = floatOr(t["chamber_target"], 0);

  out.doorOpen = boolOr(o["door_open"], false);
  out.wifiSignal = static_cast<int16_t>(intOr(o["wifi_signal"], 0, INT16_MIN, INT16_MAX));
  out.trayNow = static_cast<int16_t>(intOr(o["tray_now"], -1, INT16_MIN, INT16_MAX));

  for (JsonVariantConst v : o["hms_errors"].as<JsonArrayConst>()) {
    if (!v.is<JsonObjectConst>()) continue;
    if (out.hmsCount >= kMaxHmsErrors) {
      saturatingIncrement(out.hmsDropped);
      continue;
    }
    readHms(v.as<JsonObjectConst>(), out.hms[out.hmsCount++]);
  }
  if (ams != nullptr) readAms(o, *ams);
  return ParseResult::Ok;
}

ParseResult parsePrinterStatus(const char* json, size_t length, PrinterStatus& out,
                               AmsInfo* ams) {
  MemorySource src(json, length);
  return parsePrinterStatus(src, out, ams);
}

ParseResult parseQueue(ByteSource& in, QueueSnapshot& out) {
  out = QueueSnapshot{};
  JsonDocument filter;
  for (const char* key : {"id", "printer_id", "printer_name", "archive_name", "library_file_name",
                          "position", "status", "print_time_seconds", "waiting_reason",
                          "manual_start", "scheduled_time"}) {
    filter[key] = true;
  }

  return walkArray(in, filter, [&out](JsonObjectConst o) {
    QueueStatus status = parseQueueStatus(strOrNull(o["status"]));
    if (status == QueueStatus::Printing) saturatingIncrement(out.printingTotal);
    if (status != QueueStatus::Pending) return;
    saturatingIncrement(out.pendingTotal);
    QueueItem item;
    readQueueItem(o, item, status);
    insertSorted(out, item);
  });
}

ParseResult parseQueue(const char* json, size_t length, QueueSnapshot& out) {
  MemorySource src(json, length);
  return parseQueue(src, out);
}

ParseResult parseHistory(ByteSource& in, int64_t fromEpoch, int64_t toEpoch,
                         HistorySnapshot& out) {
  out = HistorySnapshot{};
  JsonDocument filter;
  for (const char* key : {"id", "printer_id", "printer_name", "print_name", "status", "started_at",
                          "completed_at", "duration_seconds"}) {
    filter[key] = true;
  }
  return walkObjectArray(in, "items", filter, [&](JsonObjectConst o) {
    saturatingIncrement(out.received);
    HistoryItem item;
    readHistoryItem(o, item);
    if (item.endEpoch == 0 || item.endEpoch < fromEpoch || item.endEpoch >= toEpoch) return;
    saturatingIncrement(out.total);
    switch (item.result) {
      case PrintResult::Completed:
        saturatingIncrement(out.completed);
        break;
      case PrintResult::Failed:
        saturatingIncrement(out.failed);
        break;
      case PrintResult::Cancelled:
        saturatingIncrement(out.cancelled);
        break;
      case PrintResult::Unknown:
        break;
    }
    insertNewest(out, item);
  });
}

ParseResult parseHistory(const char* json, size_t length, int64_t fromEpoch, int64_t toEpoch,
                         HistorySnapshot& out) {
  MemorySource src(json, length);
  return parseHistory(src, fromEpoch, toEpoch, out);
}

size_t lastParsePeakBytes() {
  return g_lastPeakBytes;
}

}  // namespace pocket
