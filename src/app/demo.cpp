#include "app/demo.h"

namespace pocket {

namespace {

constexpr int32_t kP1S = 1, kA1 = 2, kX1C = 3;

PrinterStatus printer(int32_t id, const char* name, PrintState state, const char* job,
                      float progress, int32_t remainingMin) {
  PrinterStatus s;
  s.id = id;
  copyString(s.name, name);
  s.connected = true;
  s.state = state;
  copyString(s.stateRaw, printStateName(state));
  copyString(s.jobName, job);
  s.progress = progress;
  s.remainingMin = remainingMin;
  s.totalLayers = 120;
  s.layerNum = progress > 0 ? static_cast<int32_t>(progress * 1.2f) : 0;
  s.wifiSignal = -48;
  s.trayNow = 1;
  const bool heating = isPrintActive(state);
  s.temps.nozzle = heating ? 219.6f : 34.0f;
  s.temps.nozzleTarget = heating ? 220 : 0;
  s.temps.bed = heating ? 65.1f : 29.0f;
  s.temps.bedTarget = heating ? 65 : 0;
  return s;
}

PrinterStatus p1s(uint8_t step) {
  const char* job = "Benchy_x4";
  switch (step) {
    case 0: return printer(kP1S, "Demo P1S", PrintState::Running, job, 35, 52);
    case 1: return printer(kP1S, "Demo P1S", PrintState::Running, job, 70, 20);
    case 2: return printer(kP1S, "Demo P1S", PrintState::Running, job, 94, 4);
    case 3: return printer(kP1S, "Demo P1S", PrintState::Finish, job, 100, 0);
    case 4: return printer(kP1S, "Demo P1S", PrintState::Idle, job, -1, -1);
    default: break;
  }
  PrinterStatus s = printer(kP1S, "Demo P1S", PrintState::Prepare, job, 0, 75);
  copyString(s.stageName, "Auto bed leveling");
  return s;
}

PrinterStatus a1(uint8_t step) {
  const char* job = "Kabelclip_x20";
  PrinterStatus s;
  switch (step) {
    case 0: return printer(kA1, "Demo A1", PrintState::Running, job, 70, 60);
    case 1:
    case 2:
      s = printer(kA1, "Demo A1", PrintState::Pause, job, 71, 59);
      copyString(s.stageName, "Paused due to filament runout");
      if (step == 2) {
        HmsError& e = s.hms[0];
        copyString(e.code, "0x8004");
        copyString(e.fullCode, "07008004");
        e.severity = 2;
        e.module = 7;
        copyString(e.description, "Filament ran out. Please load new filament.");
        s.hmsCount = 1;
      }
      return s;
    case 3: return printer(kA1, "Demo A1", PrintState::Running, job, 72, 58);
    case 4: return printer(kA1, "Demo A1", PrintState::Running, job, 80, 45);
    default: break;
  }
  s = printer(kA1, "Demo A1", PrintState::Failed, job, 80, -1);
  copyString(s.stageName, "Nozzle clog detected");
  return s;
}

PrinterStatus x1c() {
  PrinterStatus s = printer(kX1C, "Demo X1C", PrintState::Idle, "", -1, -1);
  s.connected = false;
  return s;
}

QueueItem queueItem(int32_t id, int32_t printerId, const char* printerName, const char* name,
                    int32_t position, uint32_t printTimeSec) {
  QueueItem q;
  q.id = id;
  q.printerId = printerId;
  copyString(q.printerName, printerName);
  copyString(q.name, name);
  q.position = position;
  q.status = QueueStatus::Pending;
  q.printTimeSec = printTimeSec;
  return q;
}

AmsTray tray(int16_t id, const char* material, uint32_t rgb, int8_t remain) {
  AmsTray t;
  t.id = id;
  t.loaded = material[0] != '\0';
  copyString(t.material, material);
  t.colorRgb = rgb;
  t.hasColor = t.loaded;
  t.remainPct = remain;
  return t;
}

AmsInfo ams(int32_t printerId, int16_t trayNow) {
  AmsInfo a;
  a.trayNow = trayNow;
  a.externalCount = 1;
  a.external[0] = tray(254, "", 0, -1);
  if (printerId == kX1C) {
    a.external[0] = tray(254, "PETG", 0xFF6A13, -1);
    a.trayNow = 254;
    return a;
  }
  AmsUnit& u = a.units[0];
  a.unitCount = 1;
  u.trayCount = 4;
  if (printerId == kP1S) {
    u.humidityPct = 24;
    u.tempC = 27.5f;
    u.hasTemp = true;
    u.trays[0] = tray(0, "PLA", 0x53331E, 82);
    u.trays[1] = tray(1, "PLA", 0xCECDCD, 40);
    u.trays[2] = tray(2, "PETG", 0x0E0E10, -1);
    u.trays[3] = tray(3, "PETG", 0x7F7E83, 96);
  } else {
    // AMS lite: no humidity / temperature sensor.
    u.trays[0] = tray(0, "PLA", 0xE53935, 12);
    u.trays[1] = tray(1, "PLA", 0xFFFFFF, 64);
    u.trays[2] = tray(2, "", 0, -1);
    u.trays[3] = tray(3, "TPU", 0x1E88E5, -1);
  }
  return a;
}

HistoryItem historyItem(int32_t id, const char* printer, int32_t printerId, const char* name,
                        PrintResult result, int64_t end, uint32_t durationSec) {
  HistoryItem h;
  h.id = id;
  copyString(h.printerName, printer);
  h.printerId = printerId;
  copyString(h.name, name);
  h.result = result;
  h.endEpoch = end;
  h.startEpoch = end - durationSec;
  h.durationSec = durationSec;
  return h;
}

}  // namespace

FetchResult DemoClient::fetchPrinters(PrinterList& out) {
  out = PrinterList{};
  const char* names[] = {"Demo P1S", "Demo A1", "Demo X1C"};
  const char* models[] = {"P1S", "A1", "X1C"};
  for (int32_t i = 0; i < 3; ++i) {
    Printer& p = out.items[out.count++];
    p.id = i + 1;
    copyString(p.name, names[i]);
    copyString(p.model, models[i]);
  }
  shown_ = step();
  step_ = static_cast<uint8_t>((step_ + 1) % kDemoSteps);
  return FetchResult{};
}

FetchResult DemoClient::fetchStatus(int32_t printerId, PrinterStatus& out, AmsInfo* amsOut) {
  switch (printerId) {
    case kP1S: out = p1s(shown_); break;
    case kA1: out = a1(shown_); break;
    case kX1C: out = x1c(); break;
    default: return FetchResult{FetchError::HttpStatus, 404, ParseResult::Ok};
  }
  if (amsOut != nullptr) *amsOut = ams(printerId, out.trayNow);
  return FetchResult{};
}

FetchResult DemoClient::fetchHistory(const char* /*day*/, int64_t dayStartEpoch,
                                     int64_t dayEndEpoch, HistorySnapshot& out) {
  out = HistorySnapshot{};
  // Anchored on local noon, so the list is the same whenever it is fetched
  // (in the morning these end times lie in the future; demo data only).
  const int64_t t = dayStartEpoch + (dayEndEpoch - dayStartEpoch) / 2;
  out.items[0] = historyItem(3, "Demo A1", kA1, "Kabelclip_x20", PrintResult::Failed, t - 1800,
                             2 * 3600 + 5 * 60);
  out.items[1] = historyItem(2, "Demo P1S", kP1S, "Halterung_v2", PrintResult::Completed,
                             t - 3 * 3600, 3 * 3600 + 40 * 60);
  out.items[2] = historyItem(1, "Demo P1S", kP1S, "Testwürfel", PrintResult::Cancelled,
                             t - 7 * 3600, 25 * 60);
  out.count = 3;
  out.total = 3;
  out.completed = out.failed = out.cancelled = 1;
  return FetchResult{};
}

FetchResult DemoClient::fetchCameraToken(char* token, size_t size) {
  copyString(token, size, "demo");
  return FetchResult{};
}

FetchResult DemoClient::fetchCameraSnapshot(int32_t /*printerId*/, const char* /*token*/,
                                            ISnapshotSink& /*sink*/) {
  return FetchResult{FetchError::HttpStatus, 404, ParseResult::Ok};
}

FetchResult DemoClient::fetchPendingQueue(int32_t /*printerId*/, QueueSnapshot& out) {
  out = QueueSnapshot{};
  out.items[0] = queueItem(11, kP1S, "Demo P1S", "Halterung_v3", 1, 2 * 3600 + 15 * 60);
  out.items[1] = queueItem(12, -1, "", "Schraubendreher-Ablage", 2, 5 * 3600);
  copyString(out.items[1].waitingReason, "Waiting for a free printer");
  out.items[2] = queueItem(13, kA1, "Demo A1", "Ersatzteil_Klammer", 3, 40 * 60);
  out.items[2].manualStart = true;
  out.count = 3;
  out.pendingTotal = 3;
  out.printingTotal = 2;
  return FetchResult{};
}

}  // namespace pocket
