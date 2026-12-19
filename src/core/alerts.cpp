#include "core/alerts.h"

#include <stdint.h>

namespace pocket {

AlertTone alertTone(AlertKind kind) {
  switch (kind) {
    case AlertKind::PrintFinished:
      return AlertTone::Done;
    case AlertKind::PreFinish:
      return AlertTone::PreFinish;
    case AlertKind::PrintFailed:
    case AlertKind::PrintPaused:
    case AlertKind::HmsError:
    case AlertKind::PrinterOffline:
    case AlertKind::ServerUnreachable:
    case AlertKind::AuthRejected:
      break;
  }
  return AlertTone::Problem;
}

const char* alertKindName(AlertKind kind) {
  switch (kind) {
    case AlertKind::PrintFailed:
      return "print_failed";
    case AlertKind::PrintPaused:
      return "print_paused";
    case AlertKind::HmsError:
      return "hms_error";
    case AlertKind::PrinterOffline:
      return "printer_offline";
    case AlertKind::PrintFinished:
      return "print_finished";
    case AlertKind::PreFinish:
      return "pre_finish";
    case AlertKind::ServerUnreachable:
      return "server_unreachable";
    case AlertKind::AuthRejected:
      return "auth_rejected";
  }
  return "unknown";
}

const PrinterAlertState* AlertState::find(int32_t printerId) const {
  for (const auto& p : printers) {
    if (p.inUse && p.printerId == printerId) return &p;
  }
  return nullptr;
}

namespace {

PrinterAlertState* findMutable(AlertState& state, int32_t printerId) {
  return const_cast<PrinterAlertState*>(state.find(printerId));
}

PrinterAlertState* allocate(AlertState& state, int32_t printerId) {
  for (auto& p : state.printers) {
    if (!p.inUse) {
      p = PrinterAlertState{};
      p.inUse = true;
      p.printerId = printerId;
      return &p;
    }
  }
  return nullptr;
}

// Appends a new event and returns it, or nullptr (counting the drop) when
// the list is full.
AlertEvent* emit(AlertEventList& out, AlertKind kind, int64_t epoch,
                 const PrinterStatus* printer) {
  if (out.count >= kMaxEventsPerPoll) {
    if (out.dropped < UINT8_MAX) ++out.dropped;
    return nullptr;
  }
  AlertEvent& e = out.items[out.count++];
  e = AlertEvent{};
  e.kind = kind;
  e.epoch = epoch;
  if (printer != nullptr) {
    e.printerId = printer->id;
    copyString(e.printerName, printer->name);
  }
  return &e;
}

void emitWithDetail(AlertEventList& out, AlertKind kind, int64_t epoch,
                    const PrinterStatus& printer, const char* detail) {
  AlertEvent* e = emit(out, kind, epoch, &printer);
  if (e != nullptr) copyString(e->detail, detail);
}

bool presentInPoll(const PollSnapshot& poll, int32_t printerId) {
  for (uint8_t i = 0; i < poll.printerCount && i < kMaxPrinters; ++i) {
    if (poll.printers[i].id == printerId) return true;
  }
  return false;
}

bool containsKey(const uint64_t* keys, uint8_t count, uint64_t key) {
  for (uint8_t i = 0; i < count; ++i) {
    if (keys[i] == key) return true;
  }
  return false;
}

void evaluateHms(const PrinterStatus& p, int64_t epoch, PrinterAlertState& slot,
                 AlertEventList& out) {
  // Clamp a count restored from garbage bytes.
  const uint8_t prevCount =
      slot.activeHmsCount < kMaxTrackedHms ? slot.activeHmsCount : kMaxTrackedHms;
  uint64_t current[kMaxTrackedHms] = {};
  uint8_t currentCount = 0;
  const uint8_t n = p.hmsCount < kMaxHmsErrors ? p.hmsCount : kMaxHmsErrors;
  for (uint8_t i = 0; i < n; ++i) {
    const HmsError& h = p.hms[i];
    const uint64_t key = hmsKey(h);
    if (key == 0 || containsKey(current, currentCount, key)) continue;
    current[currentCount++] = key;
    if (containsKey(slot.activeHms, prevCount, key)) continue;
    AlertEvent* e = emit(out, AlertKind::HmsError, epoch, &p);
    if (e == nullptr) continue;
    e->hmsCode = key;
    // Prefer the catalogue text, then the most specific code available.
    const char* detail = h.description[0] != '\0' ? h.description
                         : h.fullCode[0] != '\0'  ? h.fullCode
                                                  : h.code;
    copyString(e->detail, detail);
  }
  // A truncated list may just have rotated a still-active code out: keep
  // previously active codes while there is room. A complete list is
  // authoritative: codes that vanished are dropped here, which re-arms them.
  if (p.hmsDropped > 0) {
    for (uint8_t i = 0; i < prevCount && currentCount < kMaxTrackedHms; ++i) {
      const uint64_t key = slot.activeHms[i];
      if (key != 0 && !containsKey(current, currentCount, key)) current[currentCount++] = key;
    }
  }
  for (size_t i = 0; i < kMaxTrackedHms; ++i) slot.activeHms[i] = current[i];
  slot.activeHmsCount = currentCount;
}

// FNV-1a over the job name; 0 is reserved for "no name".
uint32_t jobNameHash(const char* name) {
  if (name == nullptr || name[0] == '\0') return 0;
  uint32_t h = 2166136261u;
  for (const char* c = name; *c != '\0'; ++c) {
    h ^= static_cast<unsigned char>(*c);
    h *= 16777619u;
  }
  return h != 0 ? h : 1;
}

void evaluatePrinter(const PrinterStatus& p, int64_t epoch, const AlertConfig& cfg,
                     AlertState& state, AlertEventList& out) {
  // No status this poll: keep the slot and everything in it untouched.
  if (!p.available) return;

  PrinterAlertState* slot = findMutable(state, p.id);
  const bool seenBefore = slot != nullptr;
  if (!seenBefore) {
    slot = allocate(state, p.id);
    if (slot == nullptr) return;  // more printers than slots; cannot track
  }

  if (!p.connected) {
    // Bambuddy only has stale values for a disconnected printer: keep the
    // last state and fired flags, evaluate nothing but the transition.
    if (seenBefore && slot->lastConnected) {
      emit(out, AlertKind::PrinterOffline, epoch, &p);
    }
    slot->lastConnected = false;
    return;
  }

  const PrintState st = p.state;

  // No state information: HMS only, keep state, fired flags and job tracking.
  if (st == PrintState::Unknown) {
    evaluateHms(p, epoch, *slot, out);
    slot->lastConnected = true;
    return;
  }

  // Job change between two active polls (back-to-back prints, FINISH never
  // observed): the new job gets fresh rules. The previous one counts as
  // finished only if it was nearly done; otherwise it was most likely
  // cancelled and is dropped silently.
  const uint32_t hash = jobNameHash(p.jobName);
  // Printing -> PREPARE/SLICING always starts a new job (same file reprinted).
  const bool backToPrepare =
      (slot->lastState == PrintState::Running || slot->lastState == PrintState::Pause) &&
      (st == PrintState::Prepare || st == PrintState::Slicing);
  if (seenBefore && isPrintActive(slot->lastState) && isPrintActive(st) &&
      (backToPrepare || (hash != 0 && slot->jobHash != 0 && hash != slot->jobHash) ||
       (p.progress >= 0 && slot->lastProgress >= 0 &&
        p.progress <= slot->lastProgress - kJobRestartProgressDrop))) {
    const bool wasPrinting =
        slot->lastState == PrintState::Running || slot->lastState == PrintState::Pause;
    const bool nearlyDone =
        slot->preFinishFired || slot->lastProgress >= kJobFinishedMinProgress;
    if (wasPrinting && nearlyDone) {
      emitWithDetail(out, AlertKind::PrintFinished, epoch, p, slot->lastJobName);
    }
    slot->preFinishFired = false;
    slot->finishEta = 0;
    slot->lastProgress = -1;  // the old job's progress must not leak into the new one
    slot->failedFired = false;
    slot->pausedFired = false;
  }
  // A whole job ran between two polls and ended in a terminal state again
  // (FAILED(A) -> FAILED(B), FINISH(A) -> FINISH(B), ...): new job, new alerts.
  const bool terminal = st == PrintState::Failed || st == PrintState::Finish;
  const bool lastTerminal =
      slot->lastState == PrintState::Failed || slot->lastState == PrintState::Finish;
  if (seenBefore && terminal && lastTerminal && hash != 0 && slot->jobHash != 0 &&
      hash != slot->jobHash) {
    slot->failedFired = false;
    if (st == PrintState::Finish) {
      emitWithDetail(out, AlertKind::PrintFinished, epoch, p, p.jobName);
    }
  }
  // An empty job name (transient in some printer states) keeps the identity.
  if (hash != 0) {
    slot->jobHash = hash;
    copyString(slot->lastJobName, p.jobName);
  }
  // Keep the last known value within a job; forget it once no print is active.
  if (!isPrintActive(st)) {
    slot->lastProgress = -1;
  } else if (p.progress >= 0) {
    slot->lastProgress = p.progress;
  }

  // FAILED (level-triggered).
  if (st == PrintState::Failed) {
    if (!slot->failedFired) {
      emitWithDetail(out, AlertKind::PrintFailed, epoch, p, p.stageName);
      slot->failedFired = true;
    }
  } else {
    slot->failedFired = false;
  }

  // PAUSE (level-triggered).
  if (st == PrintState::Pause) {
    if (!slot->pausedFired) {
      emitWithDetail(out, AlertKind::PrintPaused, epoch, p, p.stageName);
      slot->pausedFired = true;
    }
  } else {
    slot->pausedFired = false;
  }

  evaluateHms(p, epoch, *slot, out);

  // Finished: transition from an active print (needs a previous observation;
  // the last state survives offline periods).
  if (st == PrintState::Finish && seenBefore && isPrintActive(slot->lastState)) {
    emitWithDetail(out, AlertKind::PrintFinished, epoch, p, p.jobName);
  }

  // Pre-finish: once per print.
  if (!isPrintActive(st)) {
    slot->preFinishFired = false;
    slot->finishEta = 0;
  } else if (st == PrintState::Running && !slot->preFinishFired && p.remainingMin >= 0 &&
             p.remainingMin <= static_cast<int32_t>(cfg.preFinishLeadMin) +
                                   static_cast<int32_t>(cfg.preFinishToleranceMin)) {
    AlertEvent* e = emit(out, AlertKind::PreFinish, epoch, &p);
    if (e != nullptr) {
      e->remainingMin = p.remainingMin;
      copyString(e->detail, p.jobName);
    }
    slot->preFinishFired = true;
    slot->finishEta = epoch + static_cast<int64_t>(p.remainingMin) * 60;
  } else if (st == PrintState::Running && slot->preFinishFired &&
             slot->lastState == PrintState::Pause && p.remainingMin >= 0) {
    // Resumed after a pause: the old ETA is stale. Re-base it once per
    // resume so the single finish wake still lands at the real end.
    slot->finishEta = epoch + static_cast<int64_t>(p.remainingMin) * 60;
  }

  slot->lastState = st;
  slot->lastConnected = true;
}

}  // namespace

void evaluateAlerts(const PollSnapshot& poll, const AlertConfig& cfg, AlertState& state,
                    AlertEventList& out) {
  out = AlertEventList{};

  const uint8_t n = poll.printerCount < kMaxPrinters ? poll.printerCount : kMaxPrinters;
  bool anyAvailable = false;
  for (uint8_t i = 0; i < n; ++i) anyAvailable = anyAvailable || poll.printers[i].available;

  if (poll.outcome != PollOutcome::Ok || (n > 0 && !anyAvailable)) {
    // Unreachable, Unauthorized and Error (bad HTTP status / unparsable
    // response) all count as a failed poll, and so does an Ok printer list
    // where no single /status could be fetched. Printer data is not trusted.
    const AlertKind kind = poll.outcome == PollOutcome::Unauthorized
                               ? AlertKind::AuthRejected
                               : AlertKind::ServerUnreachable;
    if (state.consecutiveFailures < UINT8_MAX) ++state.consecutiveFailures;
    if (state.consecutiveFailures >= cfg.serverFailureThreshold &&
        (!state.serverAlertFired || state.firedServerKind != static_cast<uint8_t>(kind))) {
      emit(out, kind, poll.epoch, nullptr);
      state.firedServerKind = static_cast<uint8_t>(kind);
      state.serverAlertFired = true;
    }
    return;
  }

  state.consecutiveFailures = 0;
  state.serverAlertFired = false;
  state.firedServerKind = 0;

  // Forget printers that are no longer reported, freeing their slots first so
  // new printers can take them.
  for (auto& slot : state.printers) {
    if (slot.inUse && !presentInPoll(poll, slot.printerId)) slot = PrinterAlertState{};
  }

  for (uint8_t i = 0; i < n; ++i) {
    evaluatePrinter(poll.printers[i], poll.epoch, cfg, state, out);
  }
}

// --- AlertLog ----------------------------------------------------------------

// head and count may hold garbage after a byte-copy restore: every use
// clamps them into range.

size_t AlertLog::size() const { return count < kAlertLogCapacity ? count : kAlertLogCapacity; }

void AlertLog::push(const AlertEvent& e) {
  const size_t h = head % kAlertLogCapacity;
  AlertLogEntry& slot = entries[h];
  slot.event = e;
  slot.acknowledged = false;
  head = static_cast<uint8_t>((h + 1) % kAlertLogCapacity);
  count = static_cast<uint8_t>(size() < kAlertLogCapacity ? size() + 1 : kAlertLogCapacity);
}

void AlertLog::pushAll(const AlertEventList& list) {
  const uint8_t n = list.count < kMaxEventsPerPoll ? list.count : kMaxEventsPerPoll;
  for (uint8_t i = 0; i < n; ++i) push(list.items[i]);
}

const AlertLogEntry& AlertLog::newest(size_t i) const {
  const size_t idx = (head % kAlertLogCapacity + kAlertLogCapacity - 1 - (i % kAlertLogCapacity)) %
                    kAlertLogCapacity;
  return entries[idx];
}

size_t AlertLog::unacknowledgedCount() const {
  size_t n = 0;
  const size_t total = size();
  for (size_t i = 0; i < total; ++i) {
    if (!newest(i).acknowledged) ++n;
  }
  return n;
}

void AlertLog::acknowledgeAll() {
  for (auto& e : entries) e.acknowledged = true;
}

void AlertLog::clear() { *this = AlertLog{}; }

}  // namespace pocket
