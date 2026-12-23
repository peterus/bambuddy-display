// Unit tests for the app state machine (src/app/app.*) with fake platform,
// fake Bambuddy client and a recording view.

#include <string.h>
#include <unity.h>

#include <functional>
#include <memory>

#include "app/app.h"
#include "app/log_view.h"
#include "app/ui_adapter.h"
#include "core/version.h"
#include "fake_phone.h"
#include "fake_platform.h"
#include "net/fake_bambuddy_client.h"

using namespace pocket;

void setUp() {}
void tearDown() {}

namespace {

constexpr int64_t kDay = 1797328800;    // 2026-12-15T10:00:00Z = 11:00 Vienna
constexpr int64_t kNight = 1797375600;  // 2026-12-15T23:00:00Z = 00:00 Vienna (quiet)

Printer makePrinter(int32_t id) {
  Printer p;
  p.id = id;
  copyString(p.name, "P1S");
  return p;
}

PrinterStatus makeStatus(int32_t id, PrintState state, int32_t remainingMin = -1,
                         float progress = 50) {
  PrinterStatus s;
  s.id = id;
  copyString(s.name, "P1S");
  s.connected = true;
  s.state = state;
  copyString(s.stateRaw, printStateName(state));
  copyString(s.jobName, "benchy");
  s.remainingMin = remainingMin;
  s.progress = progress;
  return s;
}

/// All fakes plus an App over them. `boot()` constructs a fresh App on the
/// same persistent store (= an MCU reset) and runs begin().
struct Rig {
  FakeClock clock;
  FakeWifi wifi;
  FakeTimeSync ntp;
  FakeBambuddyClient client;
  FakePower power;
  alignas(8) uint8_t block[16 * 1024] = {};
  MemoryStateStore store{block, sizeof block};
  FakeTouch touch;
  FakeBuzzer buzzer;
  FakeBattery battery;
  RecordingView view;
  AppConfig cfg;
  AppExtras extras;  ///< no flash / light sensor unless a test adds them
  std::unique_ptr<App> app;

  Rig() {
    ntp.epoch = kDay;
    power.clock = &clock;
    client.addPrinter(makePrinter(1));
    client.setStatus(makeStatus(1, PrintState::Idle));
  }

  App& boot(WakeCause cause) {
    power.cause = cause;
    view.calls.clear();
    AppDeps deps{clock, wifi, ntp, client, power, store, touch, buzzer, battery, view};
    app.reset(new App(deps, cfg, extras));
    app->begin();
    return *app;
  }

  /// Advances time in `stepMs` slices, calling loop() after each.
  void run(uint32_t totalMs, uint32_t stepMs = 500) {
    for (uint32_t t = 0; t < totalMs; t += stepMs) {
      clock.advanceMs(stepMs);
      app->loop();
    }
  }
};

}  // namespace

// --- Wake paths ------------------------------------------------------------------

void test_power_on_shows_connection_then_data() {
  Rig r;
  App& app = r.boot(WakeCause::PowerOn);
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_EQUAL_STRING("on", r.view.calls.front().c_str());
  TEST_ASSERT_TRUE(r.view.count("conn") >= 3);  // wifi running, server running, final
  TEST_ASSERT_EQUAL_STRING("data", r.view.calls.back().c_str());
  TEST_ASSERT_EQUAL(1u, r.wifi.connects);
  TEST_ASSERT_EQUAL_INT64(kDay, r.clock.epoch);
  const ViewModel& m = app.model();
  TEST_ASSERT_TRUE(m.hasData);
  TEST_ASSERT_FALSE(m.stale);
  TEST_ASSERT_EQUAL(StepState::Ok, m.connection.wifi);
  TEST_ASSERT_EQUAL(StepState::Ok, m.connection.data);
  TEST_ASSERT_TRUE(m.connection.timeSynced);
  TEST_ASSERT_EQUAL(1, m.poll->printerCount);
  TEST_ASSERT_TRUE(m.queueValid);
  TEST_ASSERT_EQUAL(1u, r.client.queueCalls);
  TEST_ASSERT_TRUE(r.power.sleeps.empty());
  TEST_ASSERT_TRUE(r.buzzer.played.empty());
}

void test_timer_wake_without_events_sleeps_silently() {
  Rig r;
  App& app = r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
  TEST_ASSERT_FALSE(r.view.saw("on"));
  TEST_ASSERT_FALSE(r.view.saw("conn"));
  TEST_ASSERT_EQUAL_STRING("off", r.view.calls.back().c_str());
  TEST_ASSERT_EQUAL(1u, r.power.sleeps.size());
  TEST_ASSERT_EQUAL_UINT32(config::kPollIntervalSec, r.power.sleeps[0]);
  TEST_ASSERT_EQUAL(1u, r.wifi.powerOffs);
  TEST_ASSERT_EQUAL(WakeReason::Poll, app.state().nextWake.reason);
  TEST_ASSERT_EQUAL_UINT32(1, app.state().counters.timerWakes);
}

void test_running_print_schedules_prefinish_wake() {
  Rig r;
  r.client.setStatus(makeStatus(1, PrintState::Running, 18));
  App& app = r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
  TEST_ASSERT_EQUAL(WakeReason::PreFinish, app.state().nextWake.reason);
  TEST_ASSERT_EQUAL_UINT32((18 - config::kPreFinishLeadMin) * 60, r.power.sleeps.back());
  // Further away than the poll interval: the regular poll comes first.
  r.client.setStatus(makeStatus(1, PrintState::Running, 60));
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(WakeReason::Poll, r.app->state().nextWake.reason);
  TEST_ASSERT_EQUAL_UINT32(config::kPollIntervalSec, r.power.sleeps.back());
}

void test_sleep_return_wakes_on_next_loop() {
  Rig r;
  r.power.nextCause = WakeCause::Button;  // reported once the first sleep returns
  App& app = r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
  TEST_ASSERT_EQUAL(WakeCause::Button, r.power.cause);
  app.loop();
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_EQUAL_UINT32(2, app.state().counters.wakes);
  TEST_ASSERT_EQUAL_UINT32(1, app.state().counters.buttonWakes);
}

// --- Alerts ----------------------------------------------------------------------

void test_failed_print_alerts_with_problem_beep() {
  Rig r;
  r.client.setStatus(makeStatus(1, PrintState::Failed));
  App& app = r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Alerting, app.mode());
  TEST_ASSERT_TRUE(r.view.displayOn);
  TEST_ASSERT_EQUAL_STRING("alerts", r.view.calls.back().c_str());
  TEST_ASSERT_EQUAL(1u, r.buzzer.played.size());
  TEST_ASSERT_EQUAL(BeepPattern::Problem, r.buzzer.played[0]);
  TEST_ASSERT_EQUAL(1u, app.state().log.unacknowledgedCount());
}

void test_alert_repeats_then_sleeps_unacknowledged() {
  Rig r;
  r.client.setStatus(makeStatus(1, PrintState::Failed));
  App& app = r.boot(WakeCause::Timer);
  r.run(config::kAlertBeepRepeatSec * 1000 + 500);
  TEST_ASSERT_EQUAL(2u, r.buzzer.played.size());
  r.run(config::kAlertBeepMaxSec * 1000);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
  const size_t beeps = r.buzzer.played.size();
  TEST_ASSERT_TRUE(beeps >= config::kAlertBeepMaxSec / config::kAlertBeepRepeatSec);
  TEST_ASSERT_TRUE(beeps <= config::kAlertBeepMaxSec / config::kAlertBeepRepeatSec + 1);
  TEST_ASSERT_FALSE(r.view.displayOn);
  TEST_ASSERT_EQUAL(1u, app.state().log.unacknowledgedCount());

  // Next wake by button (after a reset): unacknowledged alerts first, no
  // second alert for the same event.
  r.boot(WakeCause::Button);
  TEST_ASSERT_EQUAL(AppMode::Interactive, r.app->mode());
  TEST_ASSERT_EQUAL_STRING("alerts", r.view.calls.back().c_str());
  TEST_ASSERT_EQUAL(0, r.app->lastEvents().count);
}

void test_touch_silences_and_acknowledge_action_acknowledges() {
  Rig r;
  r.client.setStatus(makeStatus(1, PrintState::Failed));
  App& app = r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Alerting, app.mode());
  const unsigned stops = r.buzzer.stops;
  // Any touch stops the beeper but does not acknowledge: the alert modal's
  // button does.
  r.touch.tap();
  r.run(1000);
  TEST_ASSERT_TRUE(r.buzzer.stops > stops);
  TEST_ASSERT_EQUAL(1u, app.state().log.unacknowledgedCount());
  TEST_ASSERT_TRUE(r.view.saw("touch:down"));
  const size_t beeps = r.buzzer.played.size();
  r.run(config::kAlertBeepRepeatSec * 1000 + 1000);
  TEST_ASSERT_EQUAL(beeps, r.buzzer.played.size());  // stays silent
  r.view.nextAction = ViewAction::Acknowledge;
  r.run(500);
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_EQUAL(0u, app.state().log.unacknowledgedCount());
  TEST_ASSERT_EQUAL_STRING("data", r.view.calls.back().c_str());
  // Acknowledgement was persisted.
  r.boot(WakeCause::Button);
  TEST_ASSERT_EQUAL(0u, r.app->state().log.unacknowledgedCount());
}

void test_touch_reaches_view_press_and_release() {
  Rig r;
  r.boot(WakeCause::Button);
  r.view.calls.clear();
  TouchSample down;
  down.pressed = true;
  down.point = TouchPoint{10, 20};
  r.touch.samples.push_back(down);
  r.touch.samples.push_back(down);  // held: every sample goes on (finger moves)
  r.touch.samples.push_back(TouchSample{});
  r.run(2500);  // 5 loop passes: down, down, up, nothing, nothing
  TEST_ASSERT_EQUAL(2u, r.view.count("touch:down"));
  TEST_ASSERT_EQUAL(1u, r.view.count("touch:up"));  // released once, not every pass
  TEST_ASSERT_TRUE(r.view.ticks >= 5);
}

void test_quiet_hours_light_display_but_do_not_beep() {
  Rig r;
  r.ntp.epoch = kNight;
  r.client.setStatus(makeStatus(1, PrintState::Failed));
  App& app = r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Alerting, app.mode());
  TEST_ASSERT_TRUE(r.view.displayOn);
  r.run(30000);
  TEST_ASSERT_TRUE(r.buzzer.played.empty());
}

void test_unknown_clock_still_beeps() {
  Rig r;
  r.ntp.ok = false;
  r.client.setStatus(makeStatus(1, PrintState::Failed));
  App& app = r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Alerting, app.mode());
  TEST_ASSERT_EQUAL(1u, r.buzzer.played.size());
  TEST_ASSERT_EQUAL_UINT32(1, app.state().counters.ntpFailures);
}

void test_prefinish_short_beep_once() {
  Rig r;
  r.client.setStatus(makeStatus(1, PrintState::Running, 5, 97));
  App& app = r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Alerting, app.mode());
  TEST_ASSERT_EQUAL(1u, r.buzzer.played.size());
  TEST_ASSERT_EQUAL(BeepPattern::Short, r.buzzer.played[0]);
  r.run(25000);
  TEST_ASSERT_EQUAL(1u, r.buzzer.played.size());
}

void test_finish_alert_done_pattern() {
  Rig r;
  r.client.setStatus(makeStatus(1, PrintState::Running, 60, 50));
  r.boot(WakeCause::Timer);
  r.client.setStatus(makeStatus(1, PrintState::Finish, 0, 100));
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Alerting, r.app->mode());
  TEST_ASSERT_EQUAL(BeepPattern::Done, r.buzzer.played.back());
}

void test_new_alert_during_interactive_refresh() {
  Rig r;
  App& app = r.boot(WakeCause::Button);
  r.client.setStatus(makeStatus(1, PrintState::Pause));
  // Keep the user "active" so the idle timeout does not hit first.
  r.touch.tap();
  r.run(20000);
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  r.run(11000);  // the 30 s refresh sees the pause
  TEST_ASSERT_EQUAL(AppMode::Alerting, app.mode());
  TEST_ASSERT_EQUAL(AlertKind::PrintPaused, app.lastEvents().items[0].kind);
  TEST_ASSERT_EQUAL(BeepPattern::Problem, r.buzzer.played.back());
  TEST_ASSERT_EQUAL_STRING("alerts", r.view.calls.back().c_str());
}

// --- Interactive -------------------------------------------------------------------

void test_interactive_refresh_and_idle_timeout() {
  Rig r;
  App& app = r.boot(WakeCause::Button);
  r.view.pageValue = 3;  // the user navigated
  const unsigned polls = r.client.printersCalls;
  r.touch.tap();
  r.run(25000);
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  r.touch.tap();  // resets the idle timer
  r.run(25000);
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_TRUE(r.client.printersCalls > polls);  // refreshed every 30 s
  r.run(config::kIdleTimeoutSec * 1000);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
  TEST_ASSERT_EQUAL_UINT8(3, app.state().viewPage);
  TEST_ASSERT_FALSE(r.view.displayOn);
  // Page restored on the next boot.
  r.view.pageValue = 0;
  r.boot(WakeCause::Button);
  TEST_ASSERT_EQUAL_UINT8(3, r.view.pageValue);
}

void test_refresh_now_action_polls() {
  Rig r;
  r.boot(WakeCause::Button);
  const unsigned polls = r.client.printersCalls;
  r.view.nextAction = ViewAction::RefreshNow;
  r.touch.tap();
  r.run(500);
  TEST_ASSERT_EQUAL(polls + 1, r.client.printersCalls);
  TEST_ASSERT_EQUAL_STRING("data", r.view.calls.back().c_str());
}

// --- Failures ----------------------------------------------------------------------

void test_wifi_failure_steps_and_server_alert_after_three() {
  Rig r;
  r.wifi.result = WifiResult::AuthFailed;
  App& app = r.boot(WakeCause::Button);
  const ViewModel& m = app.model();
  TEST_ASSERT_EQUAL(StepState::Failed, m.connection.wifi);
  TEST_ASSERT_EQUAL(WifiResult::AuthFailed, m.connection.wifiResult);
  TEST_ASSERT_EQUAL(StepState::Skipped, m.connection.server);
  TEST_ASSERT_EQUAL(PollOutcome::Unreachable, m.lastOutcome);
  TEST_ASSERT_FALSE(m.hasData);
  TEST_ASSERT_EQUAL(0u, r.client.printersCalls);
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, r.app->mode());
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Alerting, r.app->mode());
  TEST_ASSERT_EQUAL(AlertKind::ServerUnreachable, r.app->lastEvents().items[0].kind);
  TEST_ASSERT_EQUAL_UINT32(3, r.app->state().counters.wifiFailures);
  TEST_ASSERT_EQUAL_UINT32(3, r.app->state().counters.pollFailures);
}

void test_unauthorized_marks_api_key_step() {
  Rig r;
  r.client.printersError = FetchResult{FetchError::Unauthorized, 401, ParseResult::Ok};
  App& app = r.boot(WakeCause::PowerOn);
  TEST_ASSERT_EQUAL(StepState::Ok, app.model().connection.server);
  TEST_ASSERT_EQUAL(StepState::Failed, app.model().connection.apiKey);
  TEST_ASSERT_EQUAL(0u, r.client.queueCalls);
}

void test_server_down_marks_server_step_and_keeps_old_data_stale() {
  Rig r;
  r.boot(WakeCause::Timer);
  r.client.printersError = FetchResult{FetchError::Unreachable, 0, ParseResult::Ok};
  r.ntp.epoch = kDay + 3 * config::kPollIntervalSec;
  App& app = r.boot(WakeCause::Button);
  TEST_ASSERT_EQUAL(StepState::Failed, app.model().connection.server);
  TEST_ASSERT_TRUE(app.model().hasData);  // last good poll kept
  TEST_ASSERT_TRUE(app.model().stale);
  TEST_ASSERT_EQUAL_INT64(kDay, app.model().lastSuccessEpoch);
}

void test_queue_failure_keeps_poll() {
  Rig r;
  r.client.queueError = FetchResult{FetchError::HttpStatus, 500, ParseResult::Ok};
  App& app = r.boot(WakeCause::Button);
  TEST_ASSERT_TRUE(app.model().hasData);
  TEST_ASSERT_FALSE(app.model().queueValid);
}

// --- Watchdog ------------------------------------------------------------------------

void test_watchdog_streak_skips_network_once() {
  Rig r;
  r.boot(WakeCause::Watchdog);  // streak 1, completes normally -> reset to 0
  TEST_ASSERT_EQUAL_UINT8(0, r.app->state().watchdogStreak);
  TEST_ASSERT_EQUAL_UINT32(1, r.app->state().counters.watchdogResets);

  // Simulate two hangs: the streak is persisted before the network I/O, and
  // the "hang" means the cycle never reaches sleep. Emulate by booting with
  // a store whose streak is already 1.
  PersistentState s = r.app->state();
  s.watchdogStreak = 1;
  TEST_ASSERT_TRUE(saveRecord(r.store, kPersistentStateVersion, s));
  const unsigned connects = r.wifi.connects;
  r.boot(WakeCause::Watchdog);  // streak 2 -> skip
  TEST_ASSERT_EQUAL(connects, r.wifi.connects);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, r.app->mode());
  TEST_ASSERT_EQUAL_UINT32(config::kPollIntervalSec, r.power.sleeps.back());
  TEST_ASSERT_EQUAL_UINT8(0, r.app->state().watchdogStreak);
}

void test_watchdog_streak_does_not_block_button_wake() {
  Rig r;
  PersistentState s;
  s.watchdogStreak = 5;
  TEST_ASSERT_TRUE(saveRecord(r.store, kPersistentStateVersion, s));
  r.boot(WakeCause::Button);
  TEST_ASSERT_EQUAL(1u, r.wifi.connects);
  TEST_ASSERT_EQUAL(AppMode::Interactive, r.app->mode());
}

void test_streak_persisted_before_network() {
  Rig r;
  PersistentState seen;
  LoadResult seenResult = LoadResult::Empty;
  // A hang inside connect() would reset the MCU: the streak must already be
  // in the store at that point.
  r.wifi.onConnect = [&] { seenResult = loadRecord(r.store, kPersistentStateVersion, seen); };
  r.boot(WakeCause::Watchdog);
  TEST_ASSERT_EQUAL(LoadResult::Ok, seenResult);
  TEST_ASSERT_EQUAL_UINT8(1, seen.watchdogStreak);
  TEST_ASSERT_EQUAL_UINT32(1, seen.counters.watchdogResets);
}

// --- Wi-Fi fast reconnect -----------------------------------------------------------

void test_wifi_cache_persisted_and_used_on_next_wake() {
  Rig r;
  r.cfg.wifi.fastJoin = true;  // exercises the (default-off) fast path
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(WifiJoinPath::Full, r.app->model().connection.wifiJoinPath);
  PersistentState saved;
  TEST_ASSERT_EQUAL(LoadResult::Ok, loadRecord(r.store, kPersistentStateVersion, saved));
  TEST_ASSERT_EQUAL_UINT8(r.wifi.ap.channel, saved.wifi.ap.channel);

  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(2u, r.wifi.connects);
  TEST_ASSERT_EQUAL_UINT8(r.wifi.ap.channel, r.wifi.hints.back().channel);
  TEST_ASSERT_EQUAL(WifiJoinPath::Fast, r.app->model().connection.wifiJoinPath);
  TEST_ASSERT_EQUAL_UINT8(1, r.app->model().connection.wifiAttempts);
}

void test_wifi_stale_cache_falls_back_and_counts_no_failure() {
  Rig r;
  r.cfg.wifi.fastJoin = true;  // exercises the (default-off) fast path
  r.boot(WakeCause::Timer);
  r.wifi.script = {WifiResult::Timeout, WifiResult::Connected};
  r.wifi.ap.channel = 11;
  r.boot(WakeCause::Timer);
  const ConnectionView& c = r.app->model().connection;
  TEST_ASSERT_EQUAL(StepState::Ok, c.wifi);
  TEST_ASSERT_EQUAL(WifiJoinPath::Full, c.wifiJoinPath);
  TEST_ASSERT_EQUAL_UINT8(2, c.wifiAttempts);
  TEST_ASSERT_EQUAL_UINT32(0, r.app->state().counters.wifiFailures);
  TEST_ASSERT_EQUAL_UINT8(11, r.app->state().wifi.ap.channel);
}

void test_wifi_watchdog_wake_drops_cache() {
  Rig r;
  r.boot(WakeCause::Timer);
  TEST_ASSERT_NOT_EQUAL(0, r.app->state().wifi.ap.channel);
  r.boot(WakeCause::Watchdog);
  TEST_ASSERT_EQUAL_UINT8(0, r.wifi.hints.back().channel);  // full join
  TEST_ASSERT_EQUAL(WifiJoinPath::Full, r.app->model().connection.wifiJoinPath);
}

void test_wifi_join_time_reported() {
  Rig r;
  r.wifi.clock = &r.clock;
  r.wifi.connectCostMs = 1200;
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL_UINT32(1200, r.app->model().connection.wifiJoinMs);
}

void test_wifi_failed_wake_drops_cache() {
  // A wake whose joins all fail drops the cached AP (persisted with the
  // rest of the state), so the next wake searches the network.
  Rig r;
  r.cfg.wifi.fastJoin = true;  // exercises the (default-off) fast path
  r.boot(WakeCause::Timer);
  r.wifi.result = WifiResult::Timeout;
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(StepState::Failed, r.app->model().connection.wifi);
  TEST_ASSERT_EQUAL_UINT32(1, r.app->state().counters.wifiFailures);
  PersistentState saved;
  TEST_ASSERT_EQUAL(LoadResult::Ok, loadRecord(r.store, kPersistentStateVersion, saved));
  TEST_ASSERT_EQUAL_UINT8(0, saved.wifi.ap.channel);
}

// --- Persistence -------------------------------------------------------------------

void test_corrupt_store_starts_fresh() {
  Rig r;
  memset(r.block, 0x5A, sizeof r.block);
  App& app = r.boot(WakeCause::PowerOn);
  TEST_ASSERT_EQUAL(LoadResult::Empty, app.stateLoadResult());
  TEST_ASSERT_EQUAL_UINT32(1, app.state().counters.wakes);
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(LoadResult::Ok, r.app->stateLoadResult());
  TEST_ASSERT_EQUAL_UINT32(2, r.app->state().counters.wakes);
}

void test_state_from_other_source_discarded() {
  // Backup RAM survives flashing: a record written by another build (demo,
  // other server) must not show up as this build's data.
  Rig r;
  r.cfg.sourceId = 0x1111;
  r.boot(WakeCause::PowerOn);
  TEST_ASSERT_EQUAL_UINT32(1, r.app->state().counters.wakes);
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL_UINT32(2, r.app->state().counters.wakes);  // same source: kept
  r.cfg.sourceId = 0x2222;
  r.boot(WakeCause::PowerOn);
  TEST_ASSERT_EQUAL_UINT32(1, r.app->state().counters.wakes);  // other source: fresh
  TEST_ASSERT_EQUAL_UINT32(0x2222, r.app->state().sourceId);
}

void test_persistent_state_fits_backup_ram() {
  // The record lives in the platform's retained memory (docs/power.md);
  // 64 bytes at the start are reserved for the wake marker.
  TEST_ASSERT_TRUE(sizeof(PersistentState) + sizeof(RecordHeader) <= 8192 - 64);
}

// --- Review round 1 regressions ------------------------------------------------------

void test_alert_screen_kept_on_refresh() {
  Rig r;
  r.client.setStatus(makeStatus(1, PrintState::Failed));
  App& app = r.boot(WakeCause::Timer);
  r.run(config::kInteractiveRefreshSec * 1000 + 500);
  TEST_ASSERT_EQUAL(AppMode::Alerting, app.mode());
  TEST_ASSERT_EQUAL_STRING("alerts", r.view.calls.back().c_str());
  TEST_ASSERT_FALSE(r.view.saw("data"));
}

void test_failed_refreshes_do_not_raise_server_alert() {
  Rig r;
  App& app = r.boot(WakeCause::Button);
  r.client.printersError = FetchResult{FetchError::Unreachable, 0, ParseResult::Ok};
  for (int i = 0; i < 11; ++i) {  // >= five failed 30 s refreshes while the user looks
    r.touch.tap();
    r.run(15000);
  }
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_EQUAL(0u, app.state().log.size());
  TEST_ASSERT_EQUAL_UINT8(0, app.state().alerts.consecutiveFailures);
  TEST_ASSERT_FALSE(app.model().queueValid);  // queue of the old poll not shown as current
  TEST_ASSERT_TRUE(app.state().counters.pollFailures >= 5);
}

void test_unknown_clock_sleeps_poll_interval() {
  Rig r;
  r.ntp.ok = false;
  r.client.setStatus(makeStatus(1, PrintState::Running, 18));
  App& app = r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
  TEST_ASSERT_EQUAL_UINT32(config::kPollIntervalSec, r.power.sleeps.back());
  TEST_ASSERT_EQUAL(WakeReason::Poll, app.state().nextWake.reason);
}

void test_ntp_once_per_wake() {
  Rig r;
  r.boot(WakeCause::Button);
  r.touch.tap();
  r.run(config::kInteractiveRefreshSec * 1000 + 500);
  TEST_ASSERT_TRUE(r.client.printersCalls >= 2);
  TEST_ASSERT_EQUAL(1u, r.ntp.syncs);
}

void test_failed_ntp_not_retried_on_refresh() {
  Rig r;
  r.ntp.ok = false;
  App& app = r.boot(WakeCause::Button);
  r.touch.tap();
  r.run(config::kInteractiveRefreshSec * 1000 + 500);
  TEST_ASSERT_TRUE(r.client.printersCalls >= 2);
  TEST_ASSERT_EQUAL(1u, r.ntp.syncs);
  TEST_ASSERT_EQUAL_UINT32(1, app.state().counters.ntpFailures);
}

void test_manual_refresh_restarts_idle_timer() {
  Rig r;
  r.wifi.clock = &r.clock;
  r.wifi.connectCostMs = 20000;  // a slow re-join inside the refresh
  App& app = r.boot(WakeCause::Button);
  r.wifi.connected = false;      // link dropped meanwhile
  r.view.nextAction = ViewAction::RefreshNow;
  r.touch.tap();
  r.run(500);
  r.run((config::kIdleTimeoutSec - 2) * 1000);
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
}

// --- Mains mode (external power) ---------------------------------------------------

namespace {

constexpr uint32_t kDebounceMs = config::kPowerDebounceMs;
// 21:58 and 06:58 Vienna (winter, UTC+1): two minutes before quiet hours
// start / end.
constexpr int64_t kBeforeQuiet = kNight - 2 * 3600 + 120 - 240;
constexpr int64_t kBeforeQuietEnds = kNight + 7 * 3600 - 120;

/// Boots on a PC port (full battery, USB host) and runs past the debounce.
App& bootOnMains(Rig& r, WakeCause cause) {
  r.battery.info = FakeBattery::onCable();
  r.battery.info = FakeBattery::charging();
  App& app = r.boot(cause);
  r.run(kDebounceMs + 1000);
  TEST_ASSERT_TRUE(app.onMains());
  return app;
}

}  // namespace

void test_mains_detected_never_sleeps_and_polls_every_30s() {
  Rig r;
  App& app = bootOnMains(r, WakeCause::Button);
  const unsigned polls = r.client.printersCalls;
  const unsigned feeds = r.power.feeds;
  r.run(10 * 60 * 1000);
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_TRUE(r.power.sleeps.empty());
  TEST_ASSERT_EQUAL(0u, r.wifi.powerOffs);
  TEST_ASSERT_TRUE(r.view.displayOn);
  // One refresh per kMainsRefreshSec.
  const unsigned refreshes = r.client.printersCalls - polls;
  TEST_ASSERT_UINT_WITHIN(1, 10 * 60 / config::kMainsRefreshSec, refreshes);
  TEST_ASSERT_TRUE(r.power.feeds - feeds >= 10 * 60 * 2);  // fed every loop pass
  TEST_ASSERT_TRUE(app.model().device.mains);
  TEST_ASSERT_TRUE(r.view.last.device.battery.charging);
  TEST_ASSERT_EQUAL_UINT8(100, r.view.last.device.battery.percent);
}

void test_mains_without_chassis_and_by_usb_host() {
  Rig r;
  r.battery.info = FakeBattery::noChassis();
  App& app = r.boot(WakeCause::Button);
  r.run(kDebounceMs + 1000);
  TEST_ASSERT_TRUE(app.onMains());

  // Discharging battery, but a USB host is talking to the device.
  Rig r2;
  r2.battery.info = FakeBattery::charging();
  App& app2 = r2.boot(WakeCause::Button);
  r2.run(kDebounceMs + 1000);
  TEST_ASSERT_TRUE(app2.onMains());
  r2.run(config::kIdleTimeoutSec * 2000);
  TEST_ASSERT_TRUE(r2.power.sleeps.empty());
}

void test_cold_boot_without_gauge_is_mains_at_once() {
  // A board without a fuel gauge (CrowPanel 7"): the first screens already
  // show mains, not battery for the debounce time.
  Rig r;
  r.battery.info = FakeBattery::noChassis();
  App& app = r.boot(WakeCause::PowerOn);
  TEST_ASSERT_TRUE(app.onMains());
  TEST_ASSERT_TRUE(app.model().device.mains);
  TEST_ASSERT_TRUE(r.view.last.device.mains);
}

void test_gauge_glitch_on_timer_wake_still_sleeps() {
  // A battery device whose first gauge read fails on a background wake:
  // no instant mains, the wake ends in sleep as before.
  Rig r;
  r.battery.failReads = 1;
  App& app = r.boot(WakeCause::Timer);
  TEST_ASSERT_FALSE(app.onMains());
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
  TEST_ASSERT_FALSE(r.power.sleeps.empty());
}

void test_battery_interactive_wake_unchanged() {
  Rig r;
  App& app = r.boot(WakeCause::Button);
  r.run(config::kIdleTimeoutSec * 1000 - 1000);
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_FALSE(app.onMains());
  r.run(2000);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
  TEST_ASSERT_FALSE(r.power.sleeps.empty());
  TEST_ASSERT_FALSE(app.model().device.mains);
}

void test_mains_mode_disabled_keeps_battery_rules() {
  Rig r;
  r.cfg.mainsMode = false;
  r.battery.info = FakeBattery::noChassis();
  App& app = r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
  r.boot(WakeCause::Button);
  r.run(config::kIdleTimeoutSec * 1000);
  TEST_ASSERT_FALSE(r.app->onMains());
  TEST_ASSERT_EQUAL(AppMode::Sleeping, r.app->mode());
}

void test_mains_timer_wake_stays_awake_with_display_on() {
  Rig r;
  r.battery.info = FakeBattery::onCable();
  r.battery.info = FakeBattery::charging();  // PC port: strong sign, the wake waits for it
  App& app = r.boot(WakeCause::Timer);
  // Not confirmed yet: awake, display still off.
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_FALSE(r.view.displayOn);
  r.run(kDebounceMs + 1000);
  TEST_ASSERT_TRUE(app.onMains());
  TEST_ASSERT_TRUE(r.view.displayOn);
  TEST_ASSERT_EQUAL_STRING("data", r.view.calls.back().c_str());
  r.run(5 * 60 * 1000);
  TEST_ASSERT_TRUE(r.power.sleeps.empty());
  TEST_ASSERT_TRUE(r.view.displayOn);
}

void test_battery_timer_wake_with_lagging_current_sleeps() {
  Rig r;
  // Right after the wake the sleeping gauge still reports the sleep draw
  // (~0 mA): no strong sign of mains, so the background wake sleeps at once.
  r.battery.info = FakeBattery::onCable();
  App& app = r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
  TEST_ASSERT_FALSE(app.onMains());
  TEST_ASSERT_EQUAL(1u, r.power.sleeps.size());
  TEST_ASSERT_FALSE(r.view.saw("on"));
}

void test_battery_timer_wake_with_stale_current_never_lights_display() {
  Rig r;
  // Even if the stale reading lasts longer than the short debounce (the
  // gauge samples every 20 s in its SLEEP mode): sleep without a lit display.
  r.battery.info = FakeBattery::onCable();
  r.wifi.clock = &r.clock;
  r.wifi.connectCostMs = 3000;
  App& app = r.boot(WakeCause::Timer);
  r.run(20000);
  TEST_ASSERT_FALSE(app.onMains());
  TEST_ASSERT_FALSE(r.view.saw("on"));
  TEST_ASSERT_TRUE(r.power.sleeps.size() >= 1);
}

void test_wall_charger_full_battery_detected_while_in_use() {
  Rig r;
  // Wall charger (no USB host), full battery: only the resting current
  // tells; confirmed after the long debounce while the user looks at it.
  r.battery.info = FakeBattery::onCable();
  App& app = r.boot(WakeCause::Button);
  r.run(config::kPowerWeakDebounceMs - 2000);
  TEST_ASSERT_FALSE(app.onMains());
  r.run(4000);
  TEST_ASSERT_TRUE(app.onMains());
  r.run(config::kIdleTimeoutSec * 2000);
  TEST_ASSERT_TRUE(r.power.sleeps.empty());
  TEST_ASSERT_TRUE(r.view.displayOn);
}

void test_gauge_without_current_sense_keeps_battery_rules() {
  Rig r;
  // MAX17048 at rest (rate 0): its missing current must not read as "full
  // on the cable" (0 mA >= kMainsEnterCurrentMa), or the device would
  // never sleep again.
  r.battery.info = FakeBattery::voltageGauge(0, false);
  App& app = r.boot(WakeCause::Button);
  r.run(config::kIdleTimeoutSec * 1000 - 2000);
  TEST_ASSERT_FALSE(app.onMains());
  TEST_ASSERT_TRUE(r.power.sleeps.empty());
  // Asleep after the idle timeout, although the weak debounce would have
  // passed by now.
  r.run(config::kPowerWeakDebounceMs);
  TEST_ASSERT_FALSE(app.onMains());
  TEST_ASSERT_FALSE(r.power.sleeps.empty());
}

void test_gauge_without_current_sense_charging_is_mains() {
  Rig r;
  r.battery.info = FakeBattery::voltageGauge(150, true);
  App& app = r.boot(WakeCause::Button);
  r.run(kDebounceMs + 1000);
  TEST_ASSERT_TRUE(app.onMains());
  r.run(config::kIdleTimeoutSec * 2000);
  TEST_ASSERT_TRUE(r.power.sleeps.empty());
}

/// Runs `r` for `totalMs` while the fine charge changes by `q8PerHour`
/// (1/256 % per hour), in 10 s steps; `touch`: a key every step (the user
/// keeps it awake on battery).
void runSocGauge(Rig& r, uint32_t totalMs, int32_t q8PerHour, bool touch = false) {
  for (uint32_t t = 0; t < totalMs; t += 10000) {
    if (touch) r.touch.tap();
    r.run(10000, config::kPowerSampleMs);
    const int32_t soc = r.battery.info.socQ8 + q8PerHour / 360;
    r.battery.info = FakeBattery::socGauge(static_cast<uint16_t>(soc));
  }
}

void test_soc_gauge_charging_is_mains() {
  // MAX17043: neither current nor rate. The charge rising at +30 %/h is
  // charging once a window is measured (2 min), then mains.
  Rig r;
  r.battery.info = FakeBattery::socGauge(50 * 256);
  App& app = r.boot(WakeCause::Button);
  TEST_ASSERT_FALSE(app.model().device.battery.rateKnown);  // nothing measured yet
  runSocGauge(r, 60000, 30 * 256, true);
  TEST_ASSERT_FALSE(app.onMains());
  TEST_ASSERT_TRUE(r.power.sleeps.empty());
  runSocGauge(r, 70000 + kDebounceMs, 30 * 256, true);
  TEST_ASSERT_TRUE(app.model().device.battery.rateKnown);
  // About +30 %/h (the charge moves in 10 s steps).
  TEST_ASSERT_INT_WITHIN(40, 300, app.model().device.battery.rateDeciPctPerHour);
  TEST_ASSERT_TRUE(app.model().device.battery.charging);
  TEST_ASSERT_TRUE(app.onMains());
  runSocGauge(r, config::kIdleTimeoutSec * 2000, 30 * 256);
  TEST_ASSERT_TRUE(r.power.sleeps.empty());
  // Unplugged: the charge falls. The window running at the time may still
  // average a rise; the one after it ends charging.
  runSocGauge(r, 250000 + kDebounceMs, -20 * 256);
  TEST_ASSERT_FALSE(app.model().device.battery.charging);
  TEST_ASSERT_FALSE(app.onMains());
}

void test_soc_gauge_discharging_keeps_battery_rules() {
  Rig r;
  r.battery.info = FakeBattery::socGauge(60 * 256);
  App& app = r.boot(WakeCause::Button);
  runSocGauge(r, 130000, -15 * 256, true);
  TEST_ASSERT_TRUE(app.model().device.battery.rateKnown);
  TEST_ASSERT_TRUE(app.model().device.battery.rateDeciPctPerHour < 0);
  TEST_ASSERT_FALSE(app.model().device.battery.charging);
  TEST_ASSERT_FALSE(app.onMains());
  // Left alone, it sleeps after the idle timeout as on battery.
  runSocGauge(r, config::kIdleTimeoutSec * 1000 + 10000, -15 * 256);
  TEST_ASSERT_FALSE(app.onMains());
  TEST_ASSERT_FALSE(r.power.sleeps.empty());
}

void test_soc_gauge_trend_spans_sleeps() {
  // The window runs across deep sleep: charged by 3 % during a 10 min
  // sleep (+18 %/h), the next wake is charging, and stays awake on mains.
  Rig r;
  r.battery.info = FakeBattery::socGauge(40 * 256);
  r.boot(WakeCause::Timer);
  TEST_ASSERT_FALSE(r.power.sleeps.empty());
  r.clock.advanceMs(600000);
  r.battery.info = FakeBattery::socGauge(43 * 256);
  App& app = r.boot(WakeCause::Timer);
  TEST_ASSERT_TRUE(app.model().device.battery.charging);
  r.run(kDebounceMs + 1000, config::kPowerSampleMs);
  TEST_ASSERT_TRUE(app.onMains());
}

void test_battery_timer_wake_slow_poll_does_not_confirm_mains() {
  Rig r;
  // The poll blocks longer than the debounce; the lagging average reads
  // "on the cable" at both ends of it.
  r.wifi.clock = &r.clock;
  r.wifi.connectCostMs = kDebounceMs + 3000;
  r.battery.info = FakeBattery::onCable();
  App& app = r.boot(WakeCause::Timer);
  TEST_ASSERT_FALSE(app.onMains());
  TEST_ASSERT_FALSE(r.view.displayOn);
  r.battery.info = FakeBattery::discharging();
  r.run(config::kPowerSampleMs, config::kPowerSampleMs);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
  TEST_ASSERT_FALSE(r.view.saw("on"));
}

void test_plug_in_while_awake_switches_to_mains() {
  Rig r;
  App& app = r.boot(WakeCause::Button);
  r.run(28000);
  r.battery.info = FakeBattery::onCable();
  // The idle timeout (30 s) passes while the plug-in is being debounced:
  // no sleep while a change to mains is pending.
  r.run(3000);
  TEST_ASSERT_FALSE(app.onMains());
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  r.run(60000);
  TEST_ASSERT_TRUE(app.onMains());
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_TRUE(r.power.sleeps.empty());
  TEST_ASSERT_TRUE(r.view.displayOn);
}

void test_unplug_falls_back_to_battery() {
  Rig r;
  App& app = bootOnMains(r, WakeCause::Button);
  r.run(5 * 60 * 1000);
  r.battery.info = FakeBattery::discharging();
  r.power.usbHost = false;
  r.run(kDebounceMs + 1000);
  TEST_ASSERT_FALSE(app.onMains());
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_TRUE(r.view.displayOn);
  // A full idle period from the unplug, then sleep.
  r.run(config::kIdleTimeoutSec * 1000 - kDebounceMs - 3000);
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  r.run(kDebounceMs + 3000);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
  TEST_ASSERT_EQUAL(1u, r.power.sleeps.size());
  TEST_ASSERT_FALSE(r.view.displayOn);
}

void test_unplug_in_quiet_hours_lights_display_then_sleeps() {
  Rig r;
  r.ntp.epoch = kNight;
  App& app = bootOnMains(r, WakeCause::Button);
  r.run(config::kIdleTimeoutSec * 1000);
  TEST_ASSERT_FALSE(r.view.displayOn);
  r.battery.info = FakeBattery::discharging();
  r.power.usbHost = false;
  r.run(kDebounceMs + 1000);
  TEST_ASSERT_FALSE(app.onMains());
  TEST_ASSERT_TRUE(r.view.displayOn);
  r.run(config::kIdleTimeoutSec * 1000);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
}

void test_mains_quiet_hours_display_off_keeps_polling() {
  Rig r;
  r.ntp.epoch = kNight;
  App& app = bootOnMains(r, WakeCause::Button);
  // Interactive wake: on for the idle timeout, then off (quiet hours).
  r.run(config::kIdleTimeoutSec * 1000);
  TEST_ASSERT_FALSE(r.view.displayOn);
  TEST_ASSERT_EQUAL_STRING("off", r.view.calls.back().c_str());
  const unsigned polls = r.client.printersCalls;
  const unsigned history = r.client.historyCalls;
  r.view.calls.clear();
  r.run(5 * 60 * 1000 + 30 * 1000);
  TEST_ASSERT_TRUE(r.client.printersCalls - polls >= 9);
  // Today's prints are not fetched for a dark display.
  TEST_ASSERT_EQUAL_UINT(history, r.client.historyCalls);
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_TRUE(r.power.sleeps.empty());
  TEST_ASSERT_FALSE(r.view.displayOn);
  // Nothing is drawn on the dark display.
  TEST_ASSERT_TRUE(r.view.calls.empty());
}

void test_mains_quiet_hours_enter_and_leave() {
  Rig r;
  r.ntp.epoch = kBeforeQuiet;
  bootOnMains(r, WakeCause::Timer);
  TEST_ASSERT_TRUE(r.view.displayOn);
  r.run(60 * 1000);
  TEST_ASSERT_TRUE(r.view.displayOn);  // 21:59
  r.run(2 * 60 * 1000);
  TEST_ASSERT_FALSE(r.view.displayOn);  // 22:01

  Rig r2;
  r2.ntp.epoch = kBeforeQuietEnds;
  bootOnMains(r2, WakeCause::Timer);
  TEST_ASSERT_FALSE(r2.view.displayOn);  // 06:58, background wake
  r2.run(3 * 60 * 1000);
  TEST_ASSERT_TRUE(r2.view.displayOn);  // 07:01
  TEST_ASSERT_EQUAL_STRING("data", r2.view.calls.back().c_str());
}

void test_mains_key_in_quiet_hours_lights_display_for_idle_timeout() {
  Rig r;
  r.ntp.epoch = kNight;
  App& app = bootOnMains(r, WakeCause::Timer);
  TEST_ASSERT_FALSE(r.view.displayOn);
  r.touch.tap();
  r.run(500);
  TEST_ASSERT_TRUE(r.view.displayOn);
  TEST_ASSERT_EQUAL_STRING("data", r.view.calls.back().c_str());
  r.run(500);  // the release of that touch
  // The touch only switched the display on: the view never saw it.
  TEST_ASSERT_FALSE(r.view.saw("touch:down"));
  TEST_ASSERT_FALSE(r.view.saw("touch:up"));
  r.touch.tap();
  r.run(1000);
  TEST_ASSERT_TRUE(r.view.saw("touch:down"));
  TEST_ASSERT_TRUE(r.view.saw("touch:up"));
  r.run(config::kIdleTimeoutSec * 1000 - 2000);
  TEST_ASSERT_TRUE(r.view.displayOn);
  r.run(2000);
  TEST_ASSERT_FALSE(r.view.displayOn);
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_TRUE(r.power.sleeps.empty());
}

void test_mains_alert_in_quiet_hours_lights_display_silently() {
  Rig r;
  r.ntp.epoch = kNight;
  App& app = bootOnMains(r, WakeCause::Timer);
  TEST_ASSERT_FALSE(r.view.displayOn);
  r.client.setStatus(makeStatus(1, PrintState::Failed));
  r.run(config::kMainsRefreshSec * 1000);
  TEST_ASSERT_EQUAL(AppMode::Alerting, app.mode());
  TEST_ASSERT_TRUE(r.view.displayOn);
  TEST_ASSERT_EQUAL_STRING("alerts", r.view.calls.back().c_str());
  r.run(config::kAlertBeepMaxSec * 1000);
  TEST_ASSERT_TRUE(r.buzzer.played.empty());
  // The alert ends without sleeping; it stays unacknowledged and the
  // display goes dark again.
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_FALSE(r.view.displayOn);
  TEST_ASSERT_TRUE(r.power.sleeps.empty());
  TEST_ASSERT_EQUAL(1u, app.state().log.unacknowledgedCount());
  // First touch: display on with the alert; its button acknowledges.
  r.touch.tap();
  r.run(1000);
  TEST_ASSERT_TRUE(r.view.displayOn);
  TEST_ASSERT_EQUAL_STRING("alerts", r.view.calls.back().c_str());
  TEST_ASSERT_EQUAL(1u, app.state().log.unacknowledgedCount());
  r.view.nextAction = ViewAction::Acknowledge;
  r.run(500);
  TEST_ASSERT_EQUAL(0u, app.state().log.unacknowledgedCount());
}

void test_mains_alert_daytime_beeps_then_stays_awake() {
  Rig r;
  App& app = bootOnMains(r, WakeCause::Button);
  r.client.setStatus(makeStatus(1, PrintState::Failed));
  r.run(config::kMainsRefreshSec * 1000);
  TEST_ASSERT_EQUAL(AppMode::Alerting, app.mode());
  TEST_ASSERT_EQUAL(BeepPattern::Problem, r.buzzer.played.back());
  r.run(config::kAlertBeepMaxSec * 1000 + 1000);
  const size_t beeps = r.buzzer.played.size();
  TEST_ASSERT_TRUE(beeps <= config::kAlertBeepMaxSec / config::kAlertBeepRepeatSec + 1);
  r.run(60 * 1000);
  TEST_ASSERT_EQUAL(beeps, r.buzzer.played.size());  // no more beeping
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_TRUE(r.view.displayOn);
  TEST_ASSERT_TRUE(r.power.sleeps.empty());
}

void test_mains_wifi_drop_rejoins_on_next_refresh() {
  Rig r;
  App& app = bootOnMains(r, WakeCause::Button);
  const unsigned joins = r.wifi.connects;
  r.wifi.connected = false;  // AP rebooted
  r.run(config::kMainsRefreshSec * 1000);
  TEST_ASSERT_EQUAL(joins + 1, r.wifi.connects);
  TEST_ASSERT_TRUE(r.wifi.connected);
  TEST_ASSERT_EQUAL(StepState::Ok, app.model().connection.wifi);
}

void test_mains_server_alert_after_three_poll_intervals() {
  Rig r;
  App& app = bootOnMains(r, WakeCause::Button);
  r.client.printersError = {FetchError::Unreachable, 0};
  // Failed 30 s refreshes count once per poll interval, as scheduled polls
  // on battery do: three failures need three intervals (each may start up
  // to one kMainsWifiRetrySec late, the back-off while the server is down).
  r.run(3 * config::kPollIntervalSec * 1000 - 60 * 1000, 1000);
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_EQUAL(0u, app.state().log.size());
  r.run(3 * config::kMainsWifiRetrySec * 1000 + 60 * 1000, 1000);
  TEST_ASSERT_EQUAL(1u, app.state().log.unacknowledgedCount());
  TEST_ASSERT_EQUAL(AlertKind::ServerUnreachable, app.state().log.newest(0).event.kind);
  TEST_ASSERT_TRUE(r.power.sleeps.empty());
}

void test_mains_wifi_outage_backs_off() {
  Rig r;
  App& app = bootOnMains(r, WakeCause::Button);
  r.wifi.connected = false;
  r.wifi.result = WifiResult::NoSsid;
  const unsigned joins = r.wifi.connects;
  r.run(10 * 60 * 1000, 1000);
  // Not every 30 s: after a failed join the next try waits kMainsWifiRetrySec.
  const unsigned tries = (r.wifi.connects - joins) / config::kWifiJoinAttempts;
  TEST_ASSERT_UINT_WITHIN(1, 10 * 60 / config::kMainsWifiRetrySec, tries);
  TEST_ASSERT_TRUE(app.onMains());
  // Back: the next retry connects and the 30 s rhythm resumes.
  r.wifi.result = WifiResult::Connected;
  r.run(config::kMainsWifiRetrySec * 1000, 1000);
  const unsigned polls = r.client.printersCalls;
  r.run(config::kMainsRefreshSec * 1000, 1000);
  TEST_ASSERT_EQUAL(polls + 1, r.client.printersCalls);
}

void test_mains_server_down_backs_off() {
  Rig r;
  App& app = bootOnMains(r, WakeCause::Button);
  r.client.printersError = {FetchError::Unreachable, 0};
  const unsigned polls = r.client.printersCalls;
  r.run(10 * 60 * 1000, 1000);
  // Each unreachable poll may block for the HTTP timeout: retry every
  // kMainsWifiRetrySec, not every 30 s.
  TEST_ASSERT_UINT_WITHIN(1, 10 * 60 / config::kMainsWifiRetrySec, r.client.printersCalls - polls);
  TEST_ASSERT_TRUE(app.onMains());
}

void test_mains_ntp_resync() {
  Rig r;
  bootOnMains(r, WakeCause::Button);
  TEST_ASSERT_EQUAL(1u, r.ntp.syncs);
  r.run(config::kMainsNtpResyncSec * 1000 - 60 * 1000, 1000);
  TEST_ASSERT_EQUAL(1u, r.ntp.syncs);
  r.run(2 * 60 * 1000, 1000);
  TEST_ASSERT_EQUAL(2u, r.ntp.syncs);
}

void test_completed_cycle_clears_watchdog_streak() {
  Rig r;
  r.boot(WakeCause::Watchdog);
  TEST_ASSERT_EQUAL_UINT8(0, r.app->state().watchdogStreak);
  // On mains a later hang is a fresh streak of one, not the second in a row.
  r.battery.info = FakeBattery::onCable();
  r.battery.info = FakeBattery::charging();
  r.boot(WakeCause::Watchdog);
  TEST_ASSERT_EQUAL(AppMode::Interactive, r.app->mode());
  r.run(kDebounceMs + 1000);
  TEST_ASSERT_TRUE(r.app->onMains());
  TEST_ASSERT_EQUAL_UINT8(0, r.app->state().watchdogStreak);
}

// --- LogView -----------------------------------------------------------------------

namespace {
std::string g_log;
void captureLine(const char* line) {
  g_log += line;
  g_log += '\n';
}
}  // namespace

// The [conn] line shows the SSID masked: first character, then one '*' per
// further character (whole UTF-8 sequences), never the SSID itself.
void test_log_view_masks_ssid() {
  struct Case {
    const char* ssid;
    const char* shown;
  };
  static const Case cases[] = {
      {nullptr, "wifi=ok( "},
      {"", "wifi=ok( "},
      {"a", "wifi=ok(a "},
      {"testnet", "wifi=ok(t****** "},
      {"0123456789abcdef0123456789abcdef", "wifi=ok(0******************************* "},
      {"\xc3\x9c" "ber", "wifi=ok(\xc3\x9c*** "},           // "Über": whole first char
      {"W\xc3\xbcrfel", "wifi=ok(W***** "},             // "Würfel": 6 characters
      {"\xf0\x9f\x93\xb6net", "wifi=ok(\xf0\x9f\x93\xb6*** "},  // 4-byte first char
      // Not UTF-8: no raw byte reaches the log.
      {"\xb0\xa1\xb0\xa1", "wifi=ok(* "},  // GBK: all bytes look like UTF-8 continuations
      {"\x80\x81\x82\x83\x84\x85\x86\x87\x88\x89\x8a\x8b", "wifi=ok(* "},  // only continuations
      {"\xc3", "wifi=ok(* "},                                // truncated sequence
      {"\xe2\x82" "x", "wifi=ok(** "},                         // truncated, then ASCII
      {"\xff\xfe" "ab", "wifi=ok(**** "},                      // invalid lead bytes
      {"\xe0\x80\x80" "x", "wifi=ok(** "},                   // overlong 3-byte form
      {"\xed\xa0\x80" "x", "wifi=ok(** "},                   // UTF-16 surrogate
      {"\xf0\x80\x80\x80" "x", "wifi=ok(** "},               // overlong 4-byte form
      {"\xf4\x90\x80\x80" "x", "wifi=ok(** "},               // above U+10FFFF
      {"\xe2\x82\xac" "uro", "wifi=ok(\xe2\x82\xac*** "},       // valid: Euro sign
  };
  for (const Case& c : cases) {
    g_log.clear();
    LogView view(captureLine);
    ViewModel m;
    m.connection.wifi = StepState::Ok;
    m.connection.ssid = c.ssid;
    view.showConnection(m);
    TEST_ASSERT_NOT_EQUAL_MESSAGE(std::string::npos, g_log.find(c.shown), g_log.c_str());
    if (c.ssid != nullptr && strlen(c.ssid) > 1) {
      TEST_ASSERT_EQUAL_MESSAGE(std::string::npos, g_log.find(c.ssid), "raw SSID in the log");
    }
    // Bytes >= 0x80 appear only if the expected text has them (a well-formed
    // first character), never as raw bytes of an invalid SSID.
    bool expectHigh = false;
    for (const char* q = c.shown; *q != '\0'; ++q) expectHigh |= (static_cast<uint8_t>(*q) & 0x80) != 0;
    if (!expectHigh) {
      for (char ch : g_log) {
        TEST_ASSERT_EQUAL_MESSAGE(0, static_cast<uint8_t>(ch) & 0x80, "raw non-ASCII byte in the log");
      }
    }
  }
}

void test_log_view_says_not_configured_and_uses_the_config_zone() {
  g_log.clear();
  LogView view(captureLine);
  ViewModel m;
  m.connection.wifi = StepState::Failed;
  m.connection.wifiResult = WifiResult::NotConfigured;
  m.connection.ssid = "";
  view.showConnection(m);
  TEST_ASSERT_NOT_EQUAL(std::string::npos, g_log.find(" NOT CONFIGURED) server="));
  g_log.clear();
  m.connection.wifiResult = WifiResult::Timeout;
  view.showConnection(m);
  TEST_ASSERT_EQUAL(std::string::npos, g_log.find("NOT CONFIGURED"));
  // Times in the zone of the device config (the ViewModel's), not the
  // constructor's default.
  PollSnapshot poll;
  poll.outcome = PollOutcome::Ok;
  m.poll = &poll;
  m.hasData = true;
  m.lastSuccessEpoch = kDay;  // 10:00 UTC
  TimeZone utc;
  utc.utcOffsetMin = 0;
  utc.euDst = false;
  m.tz = &utc;
  g_log.clear();
  view.showData(m);
  TEST_ASSERT_NOT_EQUAL(std::string::npos, g_log.find("[data] updated 10:00"));
  m.tz = nullptr;  // the default (Vienna)
  g_log.clear();
  view.showData(m);
  TEST_ASSERT_NOT_EQUAL(std::string::npos, g_log.find("[data] updated 11:00"));
}

void test_log_view_runs_end_to_end() {
  g_log.clear();
  FakeClock clock;
  FakeWifi wifi;
  FakeTimeSync ntp;
  ntp.epoch = kDay;
  FakeBambuddyClient client;
  client.addPrinter(makePrinter(1));
  client.setStatus(makeStatus(1, PrintState::Failed));
  FakePower power;
  alignas(8) static uint8_t block[16 * 1024];
  MemoryStateStore store(block, sizeof block);
  FakeTouch touch;
  FakeBuzzer buzzer;
  FakeBattery battery;
  LogView view(captureLine);
  AppDeps deps{clock, wifi, ntp, client, power, store, touch, buzzer, battery, view};
  App app(deps);
  app.begin();
  touch.tap();
  clock.advanceMs(100);
  app.loop();
  view.showData(app.model());
  TEST_ASSERT_NOT_EQUAL(std::string::npos, g_log.find("[conn] wifi=ok(t****** -55dBm full/1/0ms)"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, g_log.find("print_failed"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, g_log.find("[data]  P1S FAILED"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, g_log.find("[dev]  pwr=batt bat=76% 3912mV cur=-110mA"));
  TEST_ASSERT_EQUAL(ViewAction::None, view.tick(app.model()));  // no input of its own

  // A gauge without current sense: the charge rate instead of a current.
  battery.info = FakeBattery::voltageGauge(-31, false);
  clock.advanceMs(config::kPowerSampleMs);
  app.loop();
  view.showData(app.model());
  TEST_ASSERT_NOT_EQUAL(std::string::npos, g_log.find("bat=76% 3912mV cur=-3.1%/h "));
  battery.info = FakeBattery::voltageGauge(182, true);
  clock.advanceMs(config::kPowerSampleMs);
  app.loop();
  view.showData(app.model());
  TEST_ASSERT_NOT_EQUAL(std::string::npos, g_log.find("bat=76% 3912mV chg cur=+18.2%/h "));
}


// --- Today's prints / camera -------------------------------------------------

/// Keeps the app awake (a key every 20 s) for `totalMs`.
void stayAwake(Rig& r, uint32_t totalMs) {
  for (uint32_t t = 0; t < totalMs; t += 20000) {
    r.touch.tap();
    r.run(20000);
  }
}

void test_history_only_while_display_is_on() {
  Rig r;
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL_UINT(0, r.client.historyCalls);
  App& app = r.boot(WakeCause::Button);
  TEST_ASSERT_EQUAL_UINT(1, r.client.historyCalls);
  TEST_ASSERT_EQUAL_STRING("2026-12-15", r.client.lastHistoryDay);
  TEST_ASSERT_TRUE(app.model().historyValid);
  TEST_ASSERT_GREATER_THAN(r.client.lastHistoryFrom, r.client.lastHistoryTo);
  TEST_ASSERT_TRUE(kDay >= r.client.lastHistoryFrom && kDay < r.client.lastHistoryTo);
  // 30 s refreshes reuse it until kHistoryRefreshSec has passed.
  stayAwake(r, 120 * 1000);
  TEST_ASSERT_TRUE(r.client.statusCalls >= 4);
  TEST_ASSERT_EQUAL_UINT(1, r.client.historyCalls);
  stayAwake(r, config::kHistoryRefreshSec * 1000);
  TEST_ASSERT_EQUAL_UINT(2, r.client.historyCalls);
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
}

void test_history_needs_a_clock_and_survives_failures() {
  Rig r;
  r.ntp.ok = false;  // RTC not set either: no "today"
  App& app = r.boot(WakeCause::Button);
  TEST_ASSERT_EQUAL_UINT(0, r.client.historyCalls);
  TEST_ASSERT_FALSE(app.model().historyValid);

  Rig r2;
  r2.client.historyError = FetchResult{FetchError::HttpStatus, 404};  // older server
  App& app2 = r2.boot(WakeCause::Button);
  TEST_ASSERT_EQUAL_UINT(1, r2.client.historyCalls);
  TEST_ASSERT_FALSE(app2.model().historyValid);
  TEST_ASSERT_TRUE(app2.model().queueValid);  // the rest of the poll is unaffected
  // A failed fetch is not retried every 30 s, only at the refresh interval.
  stayAwake(r2, 120 * 1000);
  TEST_ASSERT_EQUAL_UINT(1, r2.client.historyCalls);
  r2.client.historyError = FetchResult{};
  stayAwake(r2, config::kHistoryRefreshSec * 1000);
  TEST_ASSERT_EQUAL_UINT(2, r2.client.historyCalls);
  TEST_ASSERT_TRUE(app2.model().historyValid);
}

void test_history_refetched_after_midnight() {
  Rig r;
  r.ntp.epoch = kNight - 90;  // 23:58:30 Vienna on the 15th
  App& app = r.boot(WakeCause::Button);
  TEST_ASSERT_EQUAL_STRING("2026-12-15", r.client.lastHistoryDay);
  stayAwake(r, 120 * 1000);  // past midnight: the next refresh asks for the new day
  TEST_ASSERT_EQUAL_STRING("2026-12-16", r.client.lastHistoryDay);
  TEST_ASSERT_TRUE(app.model().historyValid);
  TEST_ASSERT_EQUAL_INT64(r.client.lastHistoryTo, app.model().historyDayEnd);
}

void test_history_failed_after_midnight_is_dropped() {
  Rig r;
  r.ntp.epoch = kNight - 90;
  App& app = r.boot(WakeCause::Button);
  TEST_ASSERT_TRUE(app.model().historyValid);
  r.client.historyError = FetchResult{FetchError::HttpStatus, 500};
  stayAwake(r, 120 * 1000);
  // Yesterday's list must not pass for today's.
  TEST_ASSERT_EQUAL_STRING("2026-12-16", r.client.lastHistoryDay);
  TEST_ASSERT_FALSE(app.model().historyValid);
}

void test_history_forced_by_refresh_only() {
  Rig r;
  r.boot(WakeCause::Button);
  TEST_ASSERT_EQUAL_UINT(1, r.client.historyCalls);
  r.view.nextAction = ViewAction::RefreshNow;
  r.touch.tap();
  r.run(500);
  TEST_ASSERT_EQUAL_UINT(2, r.client.historyCalls);
  // A connection retry is a refresh too, but not a request for the list.
  r.view.nextAction = ViewAction::RetryConnection;
  r.touch.tap();
  r.run(500);
  TEST_ASSERT_EQUAL_UINT(2, r.client.historyCalls);
}

struct ByteCounter : ISnapshotSink {
  size_t bytes = 0;
  ParseResult consume(ByteSource& body) override {
    while (body.read() >= 0) ++bytes;
    return ParseResult::Ok;
  }
};

void test_camera_request_with_token() {
  Rig r;
  r.boot(WakeCause::Button);
  ByteCounter sink;
  r.client.snapshot = "\xFF\xD8\xFF\xD9";
  r.client.snapshotLength = 4;
  r.view.sink = &sink;
  r.view.cameraPrinter = 1;
  const unsigned feeds = r.power.feeds;
  r.view.nextAction = ViewAction::Camera;
  r.touch.tap();
  r.run(500);
  TEST_ASSERT_EQUAL_UINT(1, r.client.tokenCalls);
  TEST_ASSERT_EQUAL_UINT(1, r.client.snapshotCalls);
  TEST_ASSERT_EQUAL_STRING("tok", r.client.lastSnapshotToken);
  TEST_ASSERT_EQUAL_UINT(4, sink.bytes);
  TEST_ASSERT_EQUAL_STRING("camera:None", r.view.calls.back().c_str());
  // The watchdog is fed between the two requests and after the snapshot.
  TEST_ASSERT_TRUE(r.power.feeds >= feeds + 2);

  // Rejected token (auth on, key without camera access): try without one;
  // the snapshot's own 401 is what the user sees.
  r.client.tokenError = FetchResult{FetchError::Unauthorized, 401};
  r.client.snapshotError = FetchResult{FetchError::Unauthorized, 401};
  r.view.nextAction = ViewAction::Camera;
  r.touch.tap();
  r.run(500);
  TEST_ASSERT_EQUAL_UINT(2, r.client.snapshotCalls);
  TEST_ASSERT_EQUAL_STRING("", r.client.lastSnapshotToken);
  TEST_ASSERT_EQUAL_STRING("camera:Unauthorized", r.view.calls.back().c_str());

  // An unusable token answer (Parse): also try without one.
  r.client.tokenError = FetchResult{FetchError::Parse, 200, ParseResult::WrongShape};
  r.client.snapshotError = FetchResult{};
  r.view.nextAction = ViewAction::Camera;
  r.touch.tap();
  r.run(500);
  TEST_ASSERT_EQUAL_UINT(3, r.client.snapshotCalls);
  TEST_ASSERT_EQUAL_STRING("camera:None", r.view.calls.back().c_str());

  // No sink (view changed its mind): nothing is fetched.
  r.view.sink = nullptr;
  r.view.nextAction = ViewAction::Camera;
  r.touch.tap();
  r.run(500);
  TEST_ASSERT_EQUAL_UINT(3, r.client.tokenCalls);
}

void test_camera_without_wifi() {
  Rig r;
  r.boot(WakeCause::Button);
  ByteCounter sink;
  r.view.sink = &sink;
  r.wifi.result = WifiResult::Timeout;
  r.wifi.connected = false;
  r.view.nextAction = ViewAction::Camera;
  r.touch.tap();
  r.run(500);
  TEST_ASSERT_EQUAL_UINT(0, r.client.tokenCalls);
  TEST_ASSERT_EQUAL_STRING("camera:WifiDown", r.view.calls.back().c_str());
}

// --- Settings, learned values, timer-wake scheduling -------------------------------

namespace {

/// A Rig with a settings flash (4 sectors of 4 KB, like the QSPI region).
struct FlashRig : Rig {
  uint8_t flashBlock[4 * 4096];
  MemoryNorFlash nor{flashBlock, sizeof flashBlock, 4096};
  FlashRig() { extras.flash = &nor; }
  /// Power loss: backup RAM and the RTC are gone, the flash stays.
  void losePower() {
    memset(block, 0, sizeof block);
    clock.epoch = 0;
  }
};

class FakeLight : public IAmbientLight {
 public:
  int16_t level = 300;
  int16_t read() override { return level; }
};

/// Makes the next key press an EditSetting of `id` by `delta`.
/// The GUI sets `id` to `value` (settingValue() units).
void edit(Rig& r, SettingId id, int32_t value) {
  r.view.nextAction = ViewAction::EditSetting;
  r.view.nextEdit.id = id;
  r.view.nextEdit.value = value;
  r.touch.tap();
  r.clock.advanceMs(100);
  r.app->loop();
}

}  // namespace

// --- Tone output -----------------------------------------------------------------

namespace {

/// A Rig whose board has a speaker (AppExtras::speaker).
struct SpeakerRig : Rig {
  FakeBuzzer speaker;
  SpeakerRig() { extras.speaker = &speaker; }
};

void chooseSpeaker(Rig& r, uint8_t volume) {
  edit(r, SettingId::ToneOutputId, static_cast<int32_t>(ToneOutput::Speaker));
  edit(r, SettingId::Volume, volume);
}

void testTone(Rig& r) {
  r.view.nextAction = ViewAction::TestTone;
  r.touch.tap();
  r.clock.advanceMs(100);
  r.app->loop();
}

}  // namespace

void test_alert_plays_on_chosen_output() {
  SpeakerRig r;
  r.boot(WakeCause::Button);
  // Buzzer by default; the speaker gets the default volume at once.
  TEST_ASSERT_EQUAL_UINT8(config::kSpeakerVolumePercent, r.speaker.volumes.back());
  chooseSpeaker(r, 30);
  TEST_ASSERT_EQUAL(ToneOutput::Speaker, r.app->settings().toneOutput);
  TEST_ASSERT_EQUAL_UINT8(30, r.speaker.volumes.back());
  r.client.setStatus(makeStatus(1, PrintState::Failed));
  r.boot(WakeCause::Timer);  // the setting survives in backup RAM
  TEST_ASSERT_EQUAL(AppMode::Alerting, r.app->mode());
  TEST_ASSERT_EQUAL(1u, r.speaker.played.size());
  TEST_ASSERT_EQUAL(BeepPattern::Problem, r.speaker.played[0]);
  TEST_ASSERT_TRUE(r.buzzer.played.empty());
  TEST_ASSERT_EQUAL_UINT8(30, r.speaker.volumes.back());
}

void test_tone_router_switch_stops_old_output() {
  FakeBuzzer buzzer;
  FakeBuzzer speaker;
  ToneRouter t(buzzer, &speaker);
  t.select(ToneOutput::Speaker, 70);
  TEST_ASSERT_EQUAL_UINT8(70, speaker.volumes.back());
  TEST_ASSERT_EQUAL(1u, buzzer.stops);  // switched away from it
  t.play(BeepPattern::Done);
  speaker.isBusy = true;
  TEST_ASSERT_TRUE(t.busy());
  t.select(ToneOutput::Buzzer, 70);
  TEST_ASSERT_EQUAL(1u, speaker.stops);  // the pattern does not play on
  TEST_ASSERT_FALSE(t.busy());
  t.play(BeepPattern::Short);
  TEST_ASSERT_EQUAL(1u, buzzer.played.size());
  TEST_ASSERT_EQUAL(1u, speaker.played.size());
  t.select(ToneOutput::Buzzer, 70);  // unchanged: nothing stopped
  TEST_ASSERT_EQUAL(1u, buzzer.stops);
  t.stop();
  TEST_ASSERT_EQUAL(2u, buzzer.stops);
  TEST_ASSERT_EQUAL(2u, speaker.stops);
  // Without a speaker everything is the buzzer's.
  ToneRouter only(buzzer, nullptr);
  only.select(ToneOutput::Speaker, 70);
  only.play(BeepPattern::Problem);
  TEST_ASSERT_EQUAL(2u, buzzer.played.size());
  TEST_ASSERT_TRUE(buzzer.volumes.empty());
}

void test_speaker_volume_edit_is_applied_and_persisted() {
  struct R : FlashRig {
    FakeBuzzer speaker;
    R() { extras.speaker = &speaker; }
  } r;
  r.boot(WakeCause::Button);
  chooseSpeaker(r, 70);
  TEST_ASSERT_EQUAL_UINT8(70, r.speaker.volumes.back());  // at once, before the save
  r.run(config::kSettingsSaveDelayMs + 500);
  r.losePower();
  App& app = r.boot(WakeCause::PowerOn);
  TEST_ASSERT_EQUAL_UINT8(70, app.settings().volume);
  TEST_ASSERT_EQUAL(ToneOutput::Speaker, app.settings().toneOutput);
  TEST_ASSERT_EQUAL_UINT8(70, r.speaker.volumes.back());
}

void test_speaker_setting_without_speaker_uses_buzzer() {
  Rig r;
  r.boot(WakeCause::Button);
  edit(r, SettingId::ToneOutputId, static_cast<int32_t>(ToneOutput::Speaker));
  r.client.setStatus(makeStatus(1, PrintState::Failed));
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Alerting, r.app->mode());
  TEST_ASSERT_EQUAL(1u, r.buzzer.played.size());
  TEST_ASSERT_TRUE(r.buzzer.volumes.empty());  // the buzzer has no volume
}

void test_test_tone_plays_once_even_in_quiet_hours() {
  SpeakerRig r;
  r.ntp.epoch = kNight;
  r.boot(WakeCause::Button);
  chooseSpeaker(r, 80);
  testTone(r);
  TEST_ASSERT_EQUAL(1u, r.speaker.played.size());
  TEST_ASSERT_TRUE(r.buzzer.played.empty());
  r.run(30000);
  TEST_ASSERT_EQUAL(1u, r.speaker.played.size());  // once, no repeat
  // On the buzzer when that is chosen, also with tones off.
  edit(r, SettingId::ToneOutputId, static_cast<int32_t>(ToneOutput::Buzzer));
  edit(r, SettingId::Beep, 0);
  testTone(r);
  TEST_ASSERT_EQUAL(1u, r.buzzer.played.size());
  TEST_ASSERT_EQUAL(1u, r.speaker.played.size());
}

void test_quiet_hours_mute_speaker_alerts() {
  SpeakerRig r;
  r.boot(WakeCause::Button);
  chooseSpeaker(r, 50);
  r.ntp.epoch = kNight;
  r.clock.epoch = kNight;
  r.client.setStatus(makeStatus(1, PrintState::Failed));
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Alerting, r.app->mode());
  r.run(30000);
  TEST_ASSERT_TRUE(r.speaker.played.empty());
  TEST_ASSERT_TRUE(r.buzzer.played.empty());
}

// --- Wake by motion ------------------------------------------------------------

namespace {

/// Boots, switches motion wake on in the menu and lets the device fall asleep.
void enableMotionAndSleep(Rig& r) {
  r.boot(WakeCause::PowerOn);
  edit(r, SettingId::MotionWakeId, 1);
  TEST_ASSERT_TRUE(r.app->settings().motionWake);
  r.run(config::kIdleTimeoutSec * 1000 + 1000);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, r.app->mode());
}

/// A motion wake nobody touches: awake for the idle timeout, then asleep.
void unattendedMotionWake(Rig& r) {
  r.boot(WakeCause::Motion);
  r.run(config::kIdleTimeoutSec * 1000 + 1000);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, r.app->mode());
}

}  // namespace

void test_motion_wake_is_interactive_and_counted() {
  Rig r;
  App& app = r.boot(WakeCause::Motion);
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_EQUAL_STRING("on", r.view.calls.front().c_str());
  TEST_ASSERT_EQUAL_STRING("data", r.view.calls.back().c_str());
  TEST_ASSERT_EQUAL(1u, r.wifi.connects);  // refreshed like a key wake
  TEST_ASSERT_EQUAL(WakeCause::Motion, app.model().device.wakeCause);
  TEST_ASSERT_EQUAL_UINT32(1, app.state().counters.motionWakes);
  TEST_ASSERT_EQUAL_UINT32(0, app.state().counters.buttonWakes);
  TEST_ASSERT_EQUAL_UINT8(1, app.state().motionStreak);
}

void test_motion_wake_off_by_default_when_sleeping() {
  Rig r;
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, r.app->mode());
  TEST_ASSERT_EQUAL(1u, r.power.motionSets);
  TEST_ASSERT_FALSE(r.power.motion.enabled);
}

void test_motion_setting_arms_sleep_with_sensitivity() {
  Rig r;
  r.boot(WakeCause::PowerOn);
  edit(r, SettingId::MotionWakeId, 1);
  edit(r, SettingId::MotionSensitivityId, 3);  // mittel -> hoch
  r.run(config::kIdleTimeoutSec * 1000 + 1000);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, r.app->mode());
  TEST_ASSERT_TRUE(r.power.motion.enabled);
  TEST_ASSERT_EQUAL(MotionSensitivity::High, r.power.motion.sensitivity);
  // A timer wake keeps it armed (setting persisted in backup RAM).
  r.boot(WakeCause::Timer);
  TEST_ASSERT_TRUE(r.power.motion.enabled);
}

void test_motion_wake_not_armed_in_quiet_hours() {
  Rig r;
  enableMotionAndSleep(r);
  TEST_ASSERT_TRUE(r.power.motion.enabled);
  r.ntp.epoch = kNight;
  r.clock.epoch = kNight;
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, r.app->mode());
  TEST_ASSERT_FALSE(r.power.motion.enabled);
  // Daytime again: armed.
  r.ntp.epoch = kDay;
  r.clock.epoch = kDay;
  r.boot(WakeCause::Timer);
  TEST_ASSERT_TRUE(r.power.motion.enabled);
}

void test_motion_wake_in_quiet_hours_stays_dark() {
  Rig r;
  enableMotionAndSleep(r);  // armed in the daytime
  // The sleep ends after quiet start (desk vibration at night).
  r.ntp.epoch = kNight;
  r.clock.epoch = kNight;
  App& app = r.boot(WakeCause::Motion);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
  TEST_ASSERT_FALSE(r.view.saw("on"));
  TEST_ASSERT_EQUAL_UINT32(1, app.state().counters.motionWakes);
  TEST_ASSERT_EQUAL_UINT8(0, app.state().motionStreak);
  TEST_ASSERT_FALSE(r.power.motion.enabled);
}

void test_motion_streak_disarms_until_key_press() {
  Rig r;
  enableMotionAndSleep(r);
  for (uint8_t i = 1; i < config::kMotionWakeMaxStreak; ++i) {
    unattendedMotionWake(r);
    TEST_ASSERT_TRUE(r.power.motion.enabled);
  }
  unattendedMotionWake(r);  // the streak is full: bag / pocket
  TEST_ASSERT_EQUAL_UINT8(config::kMotionWakeMaxStreak, r.app->state().motionStreak);
  TEST_ASSERT_FALSE(r.power.motion.enabled);
  // Timer wakes do not re-arm it.
  r.boot(WakeCause::Timer);
  TEST_ASSERT_FALSE(r.power.motion.enabled);
  // A key wake does.
  r.boot(WakeCause::Button);
  TEST_ASSERT_EQUAL_UINT8(0, r.app->state().motionStreak);
  r.run(config::kIdleTimeoutSec * 1000 + 1000);
  TEST_ASSERT_TRUE(r.power.motion.enabled);
}

void test_key_press_after_motion_wake_resets_streak() {
  Rig r;
  enableMotionAndSleep(r);
  for (uint8_t i = 0; i < config::kMotionWakeMaxStreak - 1; ++i) unattendedMotionWake(r);
  // Picked up and used: a key press means the wake was wanted.
  r.boot(WakeCause::Motion);
  r.touch.tap();
  r.run(500);
  TEST_ASSERT_EQUAL_UINT8(0, r.app->state().motionStreak);
  r.run(config::kIdleTimeoutSec * 1000 + 1000);
  TEST_ASSERT_TRUE(r.power.motion.enabled);
}

void test_settings_default_to_app_config() {
  Rig r;
  r.cfg.scheduler.pollIntervalSec = 30 * 60;
  App& app = r.boot(WakeCause::PowerOn);
  TEST_ASSERT_EQUAL_UINT16(30, app.settings().pollIntervalMin);
  TEST_ASSERT_EQUAL_UINT32(30 * 60, app.config().scheduler.pollIntervalSec);
  TEST_ASSERT_EQUAL(1u, r.view.applies);
  TEST_ASSERT_EQUAL(LoadResult::Empty, app.settingsLoadResult());
}

void test_settings_edit_applies_saves_and_drives_sleep() {
  FlashRig r;
  App& app = r.boot(WakeCause::PowerOn);
  edit(r, SettingId::PollInterval, 30);  // 15 -> 30 min
  TEST_ASSERT_EQUAL_UINT16(30, app.settings().pollIntervalMin);
  TEST_ASSERT_EQUAL_UINT32(30 * 60, app.config().scheduler.pollIntervalSec);
  TEST_ASSERT_EQUAL_STRING("data", r.view.calls.back().c_str());
  TEST_ASSERT_EQUAL_UINT32(0, r.nor.programs);  // saved after a pause, not per key
  r.run(config::kSettingsSaveDelayMs + 500);
  TEST_ASSERT_TRUE(r.nor.programs > 0);
  r.run(config::kIdleTimeoutSec * 1000 + 1000);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
  TEST_ASSERT_EQUAL_UINT32(30 * 60, r.power.sleeps.back());
}

void test_settings_saved_before_sleep_even_without_pause() {
  FlashRig r;
  // Save delay longer than the idle timeout: the device sleeps before the
  // debounced save, so only the save in goToSleep() can store the edit.
  r.cfg.settingsSaveDelayMs = (config::kIdleTimeoutSec + 60) * 1000;
  r.boot(WakeCause::PowerOn);
  edit(r, SettingId::Beep, 0);
  const uint32_t before = r.nor.programCalls;
  r.run(config::kIdleTimeoutSec * 1000 - 1000);
  TEST_ASSERT_EQUAL_UINT32(before, r.nor.programCalls);  // not saved while awake
  r.run(2000);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, r.app->mode());
  TEST_ASSERT_TRUE(r.nor.programCalls > before);  // saved on the way to sleep
  r.losePower();
  App& app = r.boot(WakeCause::PowerOn);
  TEST_ASSERT_FALSE(app.settings().beepEnabled);
}

void test_settings_survive_power_loss_and_skip_flash_on_normal_wakes() {
  FlashRig r;
  r.boot(WakeCause::PowerOn);
  edit(r, SettingId::IdleTimeout, 60);  // 30 -> 60 s
  r.run(config::kSettingsSaveDelayMs + 500);
  // Normal wake: the backup-RAM copy, no flash read.
  const uint32_t programs = r.nor.programs;
  App& a1 = r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(LoadResult::Empty, a1.settingsLoadResult());
  TEST_ASSERT_EQUAL_UINT16(60, a1.settings().idleTimeoutSec);
  TEST_ASSERT_EQUAL_UINT32(programs, r.nor.programs);
  // Power loss: from flash.
  r.losePower();
  App& a2 = r.boot(WakeCause::PowerOn);
  TEST_ASSERT_EQUAL(LoadResult::Ok, a2.settingsLoadResult());
  TEST_ASSERT_EQUAL_UINT16(60, a2.settings().idleTimeoutSec);
  TEST_ASSERT_EQUAL_UINT32(60, a2.config().idleTimeoutSec);
  TEST_ASSERT_TRUE(a2.model().device.flashOk);
}

void test_corrupt_flash_settings_fall_back_to_defaults() {
  FlashRig r;
  r.boot(WakeCause::PowerOn);
  edit(r, SettingId::PollInterval, 30);
  r.run(config::kSettingsSaveDelayMs + 500);
  for (size_t i = sizeof(FlashSlotHeader); i < 64; ++i) r.flashBlock[i] ^= 0x5A;
  r.losePower();
  App& app = r.boot(WakeCause::PowerOn);
  TEST_ASSERT_NOT_EQUAL(LoadResult::Ok, app.settingsLoadResult());
  TEST_ASSERT_EQUAL_UINT16(config::kPollIntervalSec / 60, app.settings().pollIntervalMin);
}

void test_settings_version_bump_loads_defaults() {
  FlashRig r;
  FlashLog log(r.nor, 0, kFlashLogSectors, kFlashSlotBytes);
  Settings old;
  old.pollIntervalMin = 60;
  log.saveValue(static_cast<uint16_t>(kSettingsVersion + 1), old);  // "another firmware"
  App& app = r.boot(WakeCause::PowerOn);
  TEST_ASSERT_EQUAL(LoadResult::BadVersion, app.settingsLoadResult());
  TEST_ASSERT_EQUAL_UINT16(config::kPollIntervalSec / 60, app.settings().pollIntervalMin);
}

void test_settings_v2_record_migrates() {
  FlashRig r;
  FlashLog log(r.nor, 0, kFlashLogSectors, kFlashSlotBytes);
  // A record of the firmware before uiDensity: the prefix of Settings.
  Settings old;
  old.pollIntervalMin = 60;
  old.flipped = true;
  old.touchCalibrated = true;
  old.touchXLeft = 300;
  old.touchXRight = 3800;
  old.touchYTop = 250;
  old.touchYBottom = 3700;
  TEST_ASSERT_TRUE(log.save(kSettingsV2, &old, kSettingsV2Bytes));
  App& app = r.boot(WakeCause::PowerOn);
  TEST_ASSERT_EQUAL(LoadResult::Ok, app.settingsLoadResult());
  TEST_ASSERT_EQUAL_UINT16(60, app.settings().pollIntervalMin);
  TEST_ASSERT_TRUE(app.settings().flipped);
  TEST_ASSERT_TRUE(app.settings().touchCalibrated);
  TEST_ASSERT_EQUAL_INT16(3700, app.settings().touchYBottom);
  TEST_ASSERT_EQUAL(UiDensity::Auto, app.settings().uiDensity);
  // The next save writes the current version.
  edit(r, SettingId::UiDensityId, static_cast<int32_t>(UiDensity::Large));
  r.run(config::kSettingsSaveDelayMs + 500);
  FlashLog again(r.nor, 0, kFlashLogSectors, kFlashSlotBytes);
  Settings stored;
  TEST_ASSERT_EQUAL(LoadResult::Ok, again.loadValue(kSettingsVersion, stored));
  TEST_ASSERT_EQUAL_UINT16(60, stored.pollIntervalMin);
  TEST_ASSERT_EQUAL(UiDensity::Large, stored.uiDensity);
}

void test_settings_v2_record_of_wrong_size_loads_defaults() {
  FlashRig r;
  FlashLog log(r.nor, 0, kFlashLogSectors, kFlashSlotBytes);
  Settings old;
  old.pollIntervalMin = 60;
  TEST_ASSERT_TRUE(log.save(kSettingsV2, &old, kSettingsV2Bytes - 2));
  App& app = r.boot(WakeCause::PowerOn);
  TEST_ASSERT_NOT_EQUAL(LoadResult::Ok, app.settingsLoadResult());
  TEST_ASSERT_EQUAL_UINT16(config::kPollIntervalSec / 60, app.settings().pollIntervalMin);
}

void test_settings_v3_record_migrates() {
  FlashRig r;
  FlashLog log(r.nor, 0, kFlashLogSectors, kFlashSlotBytes);
  // A record of the firmware before toneOutput / volume: its whole struct
  // (40 bytes), whose tail padding byte is where toneOutput is now.
  Settings old;
  old.pollIntervalMin = 30;
  old.uiDensity = UiDensity::Large;
  uint8_t record[kSettingsV3RecordBytes];
  memcpy(record, &old, kSettingsV3Bytes);
  record[kSettingsV3Bytes] = 0xA5;  // padding: garbage
  TEST_ASSERT_TRUE(log.save(kSettingsV3, record, sizeof record));
  App& app = r.boot(WakeCause::PowerOn);
  TEST_ASSERT_EQUAL(LoadResult::Ok, app.settingsLoadResult());
  TEST_ASSERT_EQUAL_UINT16(30, app.settings().pollIntervalMin);
  TEST_ASSERT_EQUAL(UiDensity::Large, app.settings().uiDensity);
  TEST_ASSERT_EQUAL(ToneOutput::Buzzer, app.settings().toneOutput);
  TEST_ASSERT_EQUAL_UINT8(config::kSpeakerVolumePercent, app.settings().volume);
}

void test_factory_reset_restores_defaults_at_once() {
  FlashRig r;
  r.boot(WakeCause::PowerOn);
  edit(r, SettingId::PollInterval, 10);
  edit(r, SettingId::Flip, 1);
  TEST_ASSERT_TRUE(r.app->settings().flipped);
  r.view.nextAction = ViewAction::FactoryReset;
  r.touch.tap();
  r.clock.advanceMs(100);
  r.app->loop();
  TEST_ASSERT_FALSE(r.app->settings().flipped);
  TEST_ASSERT_EQUAL_UINT16(config::kPollIntervalSec / 60, r.app->settings().pollIntervalMin);
  TEST_ASSERT_FALSE(r.view.applied.flipped);
  r.losePower();  // saved immediately, not after the delay
  TEST_ASSERT_EQUAL_UINT16(config::kPollIntervalSec / 60,
                           r.boot(WakeCause::PowerOn).settings().pollIntervalMin);
}

void test_disabled_alert_kind_is_silent() {
  Rig r;
  r.boot(WakeCause::PowerOn);
  edit(r, SettingId::AlertFailed, 0);
  r.run(config::kIdleTimeoutSec * 1000 + 1000);
  r.client.setStatus(makeStatus(1, PrintState::Failed));
  r.app->loop();  // timer wake
  TEST_ASSERT_EQUAL(AppMode::Sleeping, r.app->mode());
  TEST_ASSERT_EQUAL(0u, r.app->state().log.size());
  TEST_ASSERT_TRUE(r.buzzer.played.empty());
}

void test_beep_switched_off_still_shows_alert() {
  Rig r;
  r.boot(WakeCause::PowerOn);
  edit(r, SettingId::Beep, 0);
  r.run(config::kIdleTimeoutSec * 1000 + 1000);
  r.client.setStatus(makeStatus(1, PrintState::Failed));
  r.app->loop();
  TEST_ASSERT_EQUAL(AppMode::Alerting, r.app->mode());
  TEST_ASSERT_TRUE(r.view.displayOn);
  r.run(60 * 1000);
  TEST_ASSERT_TRUE(r.buzzer.played.empty());
}

void test_gentle_beep_once() {
  Rig r;
  r.boot(WakeCause::PowerOn);
  edit(r, SettingId::BeepStyleId, 1);
  edit(r, SettingId::BeepRepeat, 0);
  r.run(config::kIdleTimeoutSec * 1000 + 1000);
  r.client.setStatus(makeStatus(1, PrintState::Failed));
  r.app->loop();
  r.run(60 * 1000);
  TEST_ASSERT_EQUAL(1u, r.buzzer.played.size());
  TEST_ASSERT_EQUAL(BeepPattern::Short, r.buzzer.played[0]);
}

void test_quiet_hours_switched_off_beeps_at_night() {
  Rig r;
  r.ntp.epoch = kNight;
  r.boot(WakeCause::PowerOn);
  edit(r, SettingId::QuietEnabled, 0);
  r.run(config::kIdleTimeoutSec * 1000 + 1000);
  r.client.setStatus(makeStatus(1, PrintState::Failed));
  r.ntp.epoch = r.clock.epoch;
  r.app->loop();
  TEST_ASSERT_EQUAL(1u, r.buzzer.played.size());
}

void test_flip_and_calibration_reach_the_touch_panel() {
  Rig r;
  r.boot(WakeCause::PowerOn);
  TEST_ASSERT_FALSE(r.touch.flipped);
  TEST_ASSERT_TRUE(r.touch.calibrations >= 1);
  // Uncalibrated: the config.h defaults.
  TEST_ASSERT_EQUAL_INT16(config::kTouchRawXLeft, r.touch.calibration.rawXLeft);
  edit(r, SettingId::Flip, 1);
  TEST_ASSERT_TRUE(r.view.applied.flipped);
  TEST_ASSERT_TRUE(r.touch.flipped);
  // A new calibration from the calibration page.
  TouchCalibration c;
  c.rawXLeft = 3900;
  c.rawXRight = 150;
  c.rawYTop = 300;
  c.rawYBottom = 3700;
  c.swapXY = true;
  r.view.nextCalibration = c;
  r.view.nextAction = ViewAction::SaveCalibration;
  r.run(500);
  TEST_ASSERT_TRUE(r.app->settings().touchCalibrated);
  TEST_ASSERT_EQUAL_INT16(3900, r.touch.calibration.rawXLeft);
  TEST_ASSERT_EQUAL_INT16(150, r.touch.calibration.rawXRight);
  TEST_ASSERT_TRUE(r.touch.calibration.swapXY);
  // Kept across a reset (backup RAM) and applied at boot.
  r.touch.calibration = TouchCalibration{};
  r.boot(WakeCause::Button);
  TEST_ASSERT_EQUAL_INT16(3900, r.touch.calibration.rawXLeft);
  // A calibration that cannot be a panel is rejected.
  TouchCalibration bad = c;
  bad.rawXRight = 3850;
  r.view.nextCalibration = bad;
  r.view.nextAction = ViewAction::SaveCalibration;
  r.run(500);
  TEST_ASSERT_EQUAL_INT16(150, r.app->settings().touchXRight);
  // Factory reset drops it.
  r.view.nextAction = ViewAction::FactoryReset;
  r.run(500);
  TEST_ASSERT_FALSE(r.app->settings().touchCalibrated);
  TEST_ASSERT_EQUAL_INT16(config::kTouchRawXLeft, r.touch.calibration.rawXLeft);
}

void test_manual_and_auto_brightness() {
  Rig r;
  FakeLight light;
  r.extras.light = &light;
  r.boot(WakeCause::PowerOn);
  TEST_ASSERT_EQUAL_UINT8(config::kBacklightPercent, r.view.brightness);
  edit(r, SettingId::Brightness, 90);
  TEST_ASSERT_EQUAL_UINT8(90, r.view.brightness);
  edit(r, SettingId::AutoBrightness, 1);
  const uint8_t office = r.view.brightness;
  TEST_ASSERT_EQUAL_UINT8(lightToBrightness(300, BrightnessConfig{}), office);
  light.level = 0;  // dark room: follows after the smoothing
  r.run(20 * 1000);
  TEST_ASSERT_EQUAL_UINT8(BrightnessConfig{}.minPercent, r.view.brightness);
}

void test_mains_mode_switched_off_returns_to_battery_rules() {
  Rig r;
  r.battery.info = FakeBattery::charging();
  App& app = r.boot(WakeCause::PowerOn);
  r.run(config::kPowerDebounceMs + 2000);
  TEST_ASSERT_TRUE(app.onMains());
  edit(r, SettingId::MainsMode, 0);
  TEST_ASSERT_FALSE(app.onMains());
  r.run(config::kIdleTimeoutSec * 1000 + 2000);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
}

void test_battery_countdown_learns_over_wakes() {
  FlashRig r;
  r.battery.info.remainingMah = 500;
  r.battery.info.fullMah = 640;
  App& a1 = r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL_INT32(-1, a1.model().device.minutesLeft);
  // 4 h later 20 mAh less: 5 mAh/h.
  r.ntp.epoch = kDay + 4 * 3600;
  r.battery.info.remainingMah = 480;
  App& a2 = r.boot(WakeCause::Button);  // interactive: the model is filled
  TEST_ASSERT_EQUAL_INT32(480 / 5 * 60, a2.model().device.minutesLeft);
  TEST_ASSERT_EQUAL_UINT32(5000, a2.model().device.consumptionMilliMahPerHour);
  // Learned values survive a power loss (copied to flash).
  r.losePower();
  App& a3 = r.boot(WakeCause::PowerOn);
  TEST_ASSERT_EQUAL_UINT32(5000, a3.state().battery.rateMilliMahPerHour);
}

void test_battery_countdown_unknown_while_charging() {
  Rig r;
  r.battery.info.remainingMah = 500;
  r.boot(WakeCause::Timer);
  r.ntp.epoch = kDay + 4 * 3600;
  r.battery.info.remainingMah = 480;
  r.battery.info.charging = true;
  r.battery.info.currentMa = 200;
  App& app = r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL_INT32(-1, app.model().device.minutesLeft);
  TEST_ASSERT_EQUAL_UINT16(0, app.state().battery.windows);  // charging window not learned
}

void test_full_cell_on_charger_is_not_learned() {
  // MAX17048 (percent units): a full cell resting on the charger reads rate
  // 0 and "not charging". Its zero-drop 48 h windows must not decay the
  // learned rate.
  Rig r;
  r.battery.info = FakeBattery::voltageGauge(0, false);
  r.battery.info.percent = 100;
  r.boot(WakeCause::Timer);
  r.ntp.epoch = kDay + 49 * 3600;
  App& app = r.boot(WakeCause::Button);
  TEST_ASSERT_EQUAL_UINT16(0, app.state().battery.windows);
  // Only the learner skips it: on its own the device still reads as battery.
  TEST_ASSERT_FALSE(app.model().device.onCable);
  // Below full it learns again.
  r.battery.info.percent = 90;
  r.boot(WakeCause::Timer);
  r.ntp.epoch = kDay + 59 * 3600;
  r.battery.info.percent = 85;
  TEST_ASSERT_EQUAL_UINT16(1, r.boot(WakeCause::Timer).state().battery.windows);
}

void test_failed_settings_save_is_retried_and_shown() {
  FlashRig r;
  r.boot(WakeCause::PowerOn);
  r.nor.failAtProgram = r.nor.programs + 1;  // the flash fails from the next write on
  edit(r, SettingId::Beep, 0);
  r.run(config::kSettingsSaveDelayMs + 500);
  TEST_ASSERT_FALSE(r.app->model().device.flashOk);
  r.nor.revive();  // transient failure over
  r.run(config::kSettingsSaveDelayMs + 500);  // retried after the delay
  TEST_ASSERT_TRUE(r.app->model().device.flashOk);
  FlashLog log(r.nor, 0, kFlashLogSectors, kFlashSlotBytes);
  Settings stored;
  TEST_ASSERT_EQUAL(LoadResult::Ok, log.loadValue(kSettingsVersion, stored));
  TEST_ASSERT_FALSE(stored.beepEnabled);
}

void test_failed_save_gives_up_across_wakes() {
  FlashRig r;
  r.boot(WakeCause::PowerOn);
  r.nor.failAtProgram = r.nor.programs + 1;  // broken from the next write on
  edit(r, SettingId::Beep, 0);
  r.run(8 * (config::kSettingsSaveDelayMs + 500), 250);  // stays awake: many chances
  TEST_ASSERT_FALSE(r.app->model().device.flashOk);
  const uint32_t calls = r.nor.programCalls + r.nor.eraseCalls;
  TEST_ASSERT_TRUE(calls > 0);
  r.run(8 * (config::kSettingsSaveDelayMs + 500), 250);
  // Every wake is a boot: further wakes must not try again either.
  for (int i = 0; i < 5; ++i) r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL_UINT32(calls, r.nor.programCalls + r.nor.eraseCalls);
  TEST_ASSERT_TRUE(r.app->state().settingsSaveFails >= kMaxSettingsSaveTries);
  // A new edit tries again (and works once the flash is back).
  r.nor.revive();
  r.boot(WakeCause::Button);
  edit(r, SettingId::Beep, 1);
  r.run(config::kSettingsSaveDelayMs + 500);
  TEST_ASSERT_TRUE(r.app->model().device.flashOk);
}

void test_unsaved_change_is_saved_on_next_wake() {
  FlashRig r;
  r.boot(WakeCause::PowerOn);
  r.nor.failAtProgram = r.nor.programs + 1;
  edit(r, SettingId::Beep, 0);
  r.run(config::kSettingsSaveDelayMs + 500);  // one failed attempt
  r.nor.revive();
  r.boot(WakeCause::Timer);  // saved before this wake sleeps again
  r.losePower();
  TEST_ASSERT_FALSE(r.boot(WakeCause::PowerOn).settings().beepEnabled);
}

void test_restored_battery_window_does_not_count_off_time() {
  FlashRig r;
  r.battery.info.remainingMah = 500;
  r.boot(WakeCause::Timer);
  r.ntp.epoch = kDay + 4 * 3600;
  r.battery.info.remainingMah = 480;
  r.boot(WakeCause::Timer);  // learned 5 mAh/h, checkpointed to flash
  // Off for two days (chassis switched off), then the same charge again.
  r.losePower();
  r.ntp.epoch = kDay + 52 * 3600;
  r.battery.info.remainingMah = 300;  // e.g. another battery
  App& app = r.boot(WakeCause::PowerOn);
  TEST_ASSERT_EQUAL_UINT32(5000, app.state().battery.rateMilliMahPerHour);
  TEST_ASSERT_EQUAL_UINT16(1, app.state().battery.windows);
}

void test_countdown_hidden_on_usb_with_mains_mode_off() {
  Rig r;
  r.cfg.mainsMode = false;
  r.battery.info.remainingMah = 500;
  r.boot(WakeCause::Timer);
  r.ntp.epoch = kDay + 4 * 3600;
  r.battery.info.remainingMah = 480;
  TEST_ASSERT_TRUE(r.boot(WakeCause::Button).model().device.minutesLeft > 0);
  r.battery.info = FakeBattery::charging();
  r.clock.advanceMs(config::kPowerSampleMs + 10);
  r.app->loop();
  r.clock.advanceMs(config::kPowerSampleMs + 10);
  r.app->loop();
  TEST_ASSERT_EQUAL_INT32(-1, r.app->model().device.minutesLeft);
  TEST_ASSERT_TRUE(r.app->model().device.onCable);  // the page shows "– (USB)", not "lernt noch"
  ui::UiData d;
  toUiData(r.app->model(), UiContext{}, d);
  TEST_ASSERT_TRUE(d.battery.onCable);
  TEST_ASSERT_FALSE(d.battery.external);
}

void test_factory_reset_sanitizes_odd_config() {
  FlashRig r;
  r.cfg.scheduler.pollIntervalSec = 7 * 60;  // not a menu option
  r.boot(WakeCause::PowerOn);
  r.view.nextAction = ViewAction::FactoryReset;
  r.touch.tap();
  r.clock.advanceMs(100);
  r.app->loop();
  const uint16_t afterReset = r.app->settings().pollIntervalMin;
  r.losePower();
  TEST_ASSERT_EQUAL_UINT16(afterReset, r.boot(WakeCause::PowerOn).settings().pollIntervalMin);
}

// Timer wake (docs/power.md "Timer wake"): the scheduling side.

void test_timer_wake_chain_keeps_rescheduling() {
  Rig r;
  r.boot(WakeCause::PowerOn);
  r.run(config::kIdleTimeoutSec * 1000 + 1000);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, r.app->mode());
  const uint32_t wakesBefore = r.app->state().counters.timerWakes;
  const size_t sleepsBefore = r.power.sleeps.size();
  for (int i = 0; i < 5; ++i) {
    r.ntp.epoch = r.clock.epoch;  // SNTP agrees with the RTC
    r.app->loop();                // the wake after sleep()
    TEST_ASSERT_EQUAL(AppMode::Sleeping, r.app->mode());
    TEST_ASSERT_EQUAL(WakeCause::Timer, r.app->model().device.wakeCause);
    TEST_ASSERT_EQUAL_UINT32(config::kPollIntervalSec, r.power.sleeps.back());
    // The fake RTC advanced by the slept ticks: the wake is due right now.
    TEST_ASSERT_EQUAL_INT64(r.clock.epoch, r.app->state().nextWake.wakeEpoch);
  }
  TEST_ASSERT_EQUAL_UINT32(wakesBefore + 5, r.app->state().counters.timerWakes);
  TEST_ASSERT_EQUAL(sleepsBefore + 5, r.power.sleeps.size());
}

void test_sleep_without_clock_uses_poll_interval() {
  Rig r;
  r.ntp.ok = false;
  App& app = r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
  TEST_ASSERT_EQUAL_UINT32(config::kPollIntervalSec, r.power.sleeps.back());
  TEST_ASSERT_EQUAL_INT64(0, app.state().nextWake.wakeEpoch);
}

void test_sleep_is_bounded_by_min_and_interval() {
  Rig r;
  // Pre-finish target in 5 min, but at least 10 min of sleep.
  r.cfg.scheduler.minSleepSec = 600;
  r.client.setStatus(makeStatus(1, PrintState::Running, 10));
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, r.app->mode());
  TEST_ASSERT_EQUAL_UINT32(600, r.power.sleeps.back());
}

void test_slow_rtc_is_learned_and_compensated() {
  Rig r;
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL_UINT32(config::kPollIntervalSec, r.power.sleeps.back());
  // The RTC counted 900 ticks, but 1125 s really passed (ULP 20 % slow).
  r.ntp.epoch = kDay + 1125;
  r.app->loop();
  TEST_ASSERT_EQUAL_INT32(225, r.app->state().clockCorrectionSec * -1);
  TEST_ASSERT_EQUAL_UINT32(1250000, r.app->state().rtc.ppm);
  // Next sleep: 900 real seconds = 720 ticks of that RTC.
  TEST_ASSERT_EQUAL_UINT32(720, r.power.sleeps.back());
  TEST_ASSERT_EQUAL_INT64(kDay + 1125 + config::kPollIntervalSec,
                          r.app->state().nextWake.wakeEpoch);
}

void test_rtc_rate_learned_from_short_wake_cycles() {
  Rig r;
  r.cfg.scheduler.pollIntervalSec = 5 * 60;  // shorter than the 10-min window
  r.boot(WakeCause::Timer);
  // Each 300-tick sleep really lasts 375 s (RTC 20 % slow); every wake syncs.
  int64_t real = kDay;
  for (int i = 0; i < 3; ++i) {
    real += 375;
    r.ntp.epoch = real;
    r.app->loop();
  }
  TEST_ASSERT_EQUAL_UINT32(1250000, r.app->state().rtc.ppm);
  TEST_ASSERT_EQUAL_UINT32(240, r.power.sleeps.back());  // 300 real s = 240 ticks
}

void test_prefinish_switched_off_wakes_at_eta() {
  Rig r;
  r.boot(WakeCause::PowerOn);
  edit(r, SettingId::AlertPreFinish, 0);
  r.client.setStatus(makeStatus(1, PrintState::Running, 10));
  r.view.nextAction = ViewAction::RefreshNow;
  r.touch.tap();
  r.clock.advanceMs(100);
  r.app->loop();
  r.run(config::kIdleTimeoutSec * 1000 + 1000);
  TEST_ASSERT_EQUAL(WakeReason::Finish, r.app->state().nextWake.reason);
  TEST_ASSERT_TRUE(r.buzzer.played.empty());
}


// --- Firmware update ---------------------------------------------------------------

namespace {

/// Scripted IOtaService.
struct FakeOta : IOtaService {
  bool isConfigured = true;
  OtaError checkResult = OtaError::None;
  OtaError downloadResult = OtaError::None;
  OtaError installResult = OtaError::InstallFailed;
  int16_t http = 0;
  OtaManifest manifest;
  unsigned checks = 0, downloads = 0, installs = 0;
  std::function<void()> onInstall;
  std::function<void()> onDownload;

  FakeOta() { setVersion("9.0.0"); }
  void setVersion(const char* v) {
    snprintf(manifest.version, sizeof manifest.version, "%s", v);
    parseVersion(v, manifest.parsed);
    manifest.size = 300000;
  }
  bool configured() override { return isConfigured; }
  OtaError check(OtaManifest& out) override {
    ++checks;
    out = checkResult == OtaError::None ? manifest : OtaManifest{};
    return checkResult;
  }
  OtaError download(const OtaManifest& m, IOtaProgress* p) override {
    ++downloads;
    if (onDownload) onDownload();
    TEST_ASSERT_EQUAL_STRING(manifest.version, m.version);
    if (p != nullptr) {
      for (uint32_t d = 0; d <= m.size; d += m.size / 50) p->onProgress(d, m.size);
    }
    return downloadResult;
  }
  OtaError install(const OtaManifest&) override {
    ++installs;
    if (onInstall) onInstall();
    return installResult;
  }
  int16_t lastHttpStatus() override { return http; }
};

/// Button wake with `ota` installed; the view then returns `action` once.
App& bootWithOta(Rig& r, FakeOta& ota) {
  r.extras.ota = &ota;
  return r.boot(WakeCause::Button);
}

void press(Rig& r, ViewAction action) {
  r.view.nextAction = action;
  r.touch.tap();
  r.run(500);
}

}  // namespace

void test_ota_check_finds_newer_version() {
  Rig r;
  FakeOta ota;
  App& app = bootWithOta(r, ota);
  TEST_ASSERT_TRUE(app.model().otaConfigured);
  press(r, ViewAction::OtaCheck);
  TEST_ASSERT_EQUAL(1u, ota.checks);
  TEST_ASSERT_TRUE(r.view.otaShown.size() >= 2);
  TEST_ASSERT_EQUAL(OtaPhase::Checking, r.view.otaShown.front().phase);
  const OtaStatus& s = app.model().ota;
  TEST_ASSERT_EQUAL(OtaPhase::Available, s.phase);
  TEST_ASSERT_EQUAL_STRING("9.0.0", s.version);
  TEST_ASSERT_EQUAL_UINT32(300000, s.size);
  TEST_ASSERT_EQUAL_STRING("9.0.0", s.announced);
  TEST_ASSERT_EQUAL(0u, ota.downloads);  // installing needs a second press
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
}

void test_ota_check_up_to_date_and_errors() {
  Rig r;
  FakeOta ota;
  ota.setVersion(kFirmwareVersion);
  App& app = bootWithOta(r, ota);
  press(r, ViewAction::OtaCheck);
  TEST_ASSERT_EQUAL(OtaPhase::UpToDate, app.model().ota.phase);
  TEST_ASSERT_EQUAL_STRING("", app.model().ota.announced);
  // Install is ignored unless an update was found.
  press(r, ViewAction::OtaInstall);
  TEST_ASSERT_EQUAL(0u, ota.downloads);

  ota.checkResult = OtaError::HttpStatus;
  ota.http = 404;
  press(r, ViewAction::OtaCheck);
  TEST_ASSERT_EQUAL(OtaPhase::Failed, app.model().ota.phase);
  TEST_ASSERT_EQUAL(OtaError::HttpStatus, app.model().ota.error);
  TEST_ASSERT_EQUAL(404, app.model().ota.httpStatus);
  press(r, ViewAction::OtaInstall);
  TEST_ASSERT_EQUAL(0u, ota.downloads);

  ota.isConfigured = false;
  press(r, ViewAction::OtaCheck);
  TEST_ASSERT_EQUAL(OtaError::NotConfigured, app.model().ota.error);
  TEST_ASSERT_FALSE(app.model().otaConfigured);
  TEST_ASSERT_EQUAL(2u, ota.checks);  // not asked when not configured
}

void test_ota_check_joins_wifi_or_reports_it() {
  Rig r;
  FakeOta ota;
  App& app = bootWithOta(r, ota);
  r.wifi.connected = false;
  r.wifi.result = WifiResult::NoSsid;
  press(r, ViewAction::OtaCheck);
  TEST_ASSERT_EQUAL(OtaError::WifiDown, app.model().ota.error);
  TEST_ASSERT_EQUAL(0u, ota.checks);
  r.wifi.result = WifiResult::Connected;
  press(r, ViewAction::OtaCheck);
  TEST_ASSERT_EQUAL(OtaPhase::Available, app.model().ota.phase);
}

void test_ota_install_downloads_persists_and_installs() {
  Rig r;
  FakeOta ota;
  App& app = bootWithOta(r, ota);
  press(r, ViewAction::OtaCheck);
  bool persistedBeforeInstall = false;
  ota.onInstall = [&] {
    // The installing screen is up and the state is saved before the copy.
    TEST_ASSERT_EQUAL(OtaPhase::Installing, r.view.otaShown.back().phase);
    PersistentState saved;
    persistedBeforeInstall = loadRecord(r.store, kPersistentStateVersion, saved) == LoadResult::Ok &&
                             strcmp(saved.otaAnnounced, "9.0.0") == 0;
  };
  r.view.otaShown.clear();
  memset(r.block, 0, sizeof r.block);  // only the install path may save it again
  press(r, ViewAction::OtaInstall);
  TEST_ASSERT_EQUAL(1u, ota.downloads);
  TEST_ASSERT_EQUAL(1u, ota.installs);
  TEST_ASSERT_TRUE(persistedBeforeInstall);
  // Downloading is on screen before the Wi-Fi rejoin and the first progress.
  TEST_ASSERT_EQUAL(OtaPhase::Downloading, r.view.otaShown.front().phase);
  TEST_ASSERT_EQUAL(0, r.view.otaShown.front().percent);
  // Progress: 0 % first, steps of >= 5 %, 100 % last, then installing.
  std::vector<uint8_t> pct;
  for (const OtaStatus& s : r.view.otaShown) {
    if (s.phase == OtaPhase::Downloading) pct.push_back(s.percent);
  }
  TEST_ASSERT_TRUE(pct.size() >= 3 && pct.size() <= 22);
  TEST_ASSERT_EQUAL(0, pct.front());
  TEST_ASSERT_EQUAL(100, pct.back());
  TEST_ASSERT_TRUE(pct.size() < 2 || pct[1] > 0);  // 0 % drawn once
  for (size_t i = 1; i < pct.size(); ++i) TEST_ASSERT_TRUE(pct[i] >= pct[i - 1] + 5 || pct[i] == 100);
  // The fake installer returns: that is a failure on the device.
  TEST_ASSERT_EQUAL(OtaPhase::Failed, app.model().ota.phase);
  TEST_ASSERT_EQUAL(OtaError::InstallFailed, app.model().ota.error);
  TEST_ASSERT_TRUE(r.power.feeds > 0);
}

void test_ota_install_download_failure() {
  Rig r;
  FakeOta ota;
  ota.downloadResult = OtaError::HashMismatch;
  App& app = bootWithOta(r, ota);
  press(r, ViewAction::OtaCheck);
  press(r, ViewAction::OtaInstall);
  TEST_ASSERT_EQUAL(OtaPhase::Failed, app.model().ota.phase);
  TEST_ASSERT_EQUAL(OtaError::HashMismatch, app.model().ota.error);
  TEST_ASSERT_EQUAL(0u, ota.installs);
}

void test_ota_refused_on_low_battery() {
  Rig r;
  FakeOta ota;
  r.battery.info.percent = 29;
  App& app = bootWithOta(r, ota);
  press(r, ViewAction::OtaCheck);
  press(r, ViewAction::OtaInstall);
  TEST_ASSERT_EQUAL(OtaError::LowBattery, app.model().ota.error);
  TEST_ASSERT_EQUAL(0u, ota.downloads);
  // Exactly at the limit it proceeds.
  r.battery.info.percent = config::kOtaMinBatteryPercent;
  press(r, ViewAction::OtaCheck);
  press(r, ViewAction::OtaInstall);
  TEST_ASSERT_EQUAL(1u, ota.downloads);
}

void test_ota_low_battery_ok_on_cable() {
  // On a charger below the limit: refused until charged to the limit (the
  // charging flag lags an unplug, so it is no proof of power right now).
  Rig r;
  FakeOta ota;
  r.extras.ota = &ota;
  App& app = bootOnMains(r, WakeCause::Button);
  r.battery.info.percent = 10;
  press(r, ViewAction::OtaCheck);
  press(r, ViewAction::OtaInstall);
  TEST_ASSERT_EQUAL(0u, ota.downloads);
  TEST_ASSERT_EQUAL(OtaError::LowBattery, app.model().ota.error);
  r.battery.info.percent = 30;
  press(r, ViewAction::OtaCheck);
  press(r, ViewAction::OtaInstall);
  TEST_ASSERT_EQUAL(1u, ota.downloads);
}

void test_ota_daily_check_on_mains_announces_only() {
  Rig r;
  FakeOta ota;
  r.extras.ota = &ota;
  App& app = bootOnMains(r, WakeCause::Button);
  TEST_ASSERT_EQUAL(0u, ota.checks);  // not during the boot poll
  r.run(config::kMainsRefreshSec * 1000);
  TEST_ASSERT_EQUAL(1u, ota.checks);  // the first refresh on mains
  TEST_ASSERT_EQUAL_STRING("9.0.0", app.model().ota.announced);
  TEST_ASSERT_EQUAL(0u, ota.downloads);  // never installs by itself
  TEST_ASSERT_EQUAL(OtaPhase::Idle, app.model().ota.phase);
  r.run(60 * 60 * 1000, 30000);  // an hour of refreshes: no second check
  TEST_ASSERT_EQUAL(1u, ota.checks);
  // A day later (SNTP on mains resyncs hourly: move its time along).
  r.clock.epoch += config::kOtaCheckIntervalSec + 3600;
  r.ntp.epoch += config::kOtaCheckIntervalSec + 3600;
  r.run(60 * 1000, 30000);
  TEST_ASSERT_EQUAL(2u, ota.checks);
  // Disappears once the server no longer has a newer version.
  ota.setVersion("0.0.1");
  r.clock.epoch += config::kOtaCheckIntervalSec + 3600;
  r.ntp.epoch += config::kOtaCheckIntervalSec + 3600;
  r.run(60 * 1000, 30000);
  TEST_ASSERT_EQUAL(3u, ota.checks);
  TEST_ASSERT_EQUAL_STRING("", app.model().ota.announced);
}

void test_ota_no_daily_check_on_battery() {
  Rig r;
  FakeOta ota;
  r.extras.ota = &ota;
  r.boot(WakeCause::Button);
  r.run(20 * 1000);
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(0u, ota.checks);
}

void test_ota_gauge_glitch_counts_as_empty() {
  Rig r;
  FakeOta ota;
  App& app = bootWithOta(r, ota);  // the gauge answered (76 %)
  press(r, ViewAction::OtaCheck);
  r.battery.info = BatteryInfo{};  // now it does not: no "USB only" pass
  press(r, ViewAction::OtaInstall);
  TEST_ASSERT_EQUAL(OtaError::LowBattery, app.model().ota.error);
  TEST_ASSERT_EQUAL(0u, ota.downloads);
}

void test_ota_without_chassis_installs() {
  Rig r;
  FakeOta ota;
  r.battery.info = BatteryInfo{};  // never a gauge: powered by USB
  App& app = bootWithOta(r, ota);
  press(r, ViewAction::OtaCheck);
  press(r, ViewAction::OtaInstall);
  TEST_ASSERT_EQUAL(1u, ota.downloads);
  TEST_ASSERT_EQUAL(OtaError::InstallFailed, app.model().ota.error);
}

void test_ota_install_rejoins_wifi() {
  Rig r;
  FakeOta ota;
  App& app = bootWithOta(r, ota);
  press(r, ViewAction::OtaCheck);
  r.wifi.connected = false;
  r.wifi.result = WifiResult::NoSsid;
  press(r, ViewAction::OtaInstall);
  TEST_ASSERT_EQUAL(OtaError::WifiDown, app.model().ota.error);
  TEST_ASSERT_EQUAL(0u, ota.downloads);
  // Back: the next check + install rejoins and downloads.
  r.wifi.result = WifiResult::Connected;
  press(r, ViewAction::OtaCheck);
  r.wifi.connected = false;
  const unsigned joins = r.wifi.connects;
  press(r, ViewAction::OtaInstall);
  TEST_ASSERT_EQUAL(joins + 1, r.wifi.connects);
  TEST_ASSERT_EQUAL(1u, ota.downloads);
}

void test_ota_install_saves_pending_settings_first() {
  FlashRig r;
  FakeOta ota;
  r.extras.ota = &ota;
  r.boot(WakeCause::Button);
  edit(r, SettingId::Beep, 0);  // saved only after kSettingsSaveDelayMs
  press(r, ViewAction::OtaCheck);
  bool stored = false;
  ota.onInstall = [&] {
    FlashLog log(r.nor, 0, kFlashLogSectors, kFlashSlotBytes);
    Settings s;
    stored = log.loadValue(kSettingsVersion, s) == LoadResult::Ok && !s.beepEnabled;
  };
  press(r, ViewAction::OtaInstall);
  TEST_ASSERT_EQUAL(1u, ota.installs);
  TEST_ASSERT_TRUE(stored);
}

void test_ota_refused_while_leaving_mains() {
  Rig r;
  FakeOta ota;
  r.extras.ota = &ota;
  App& app = bootOnMains(r, WakeCause::Button);
  press(r, ViewAction::OtaCheck);
  // Unplugged at 12 %: mains is still the decision while the debounce runs.
  r.battery.info = FakeBattery::discharging();
  r.battery.info.percent = 12;
  r.power.usbHost = false;
  r.run(1500);
  TEST_ASSERT_TRUE(app.onMains());
  press(r, ViewAction::OtaInstall);
  TEST_ASSERT_EQUAL(OtaError::LowBattery, app.model().ota.error);
  TEST_ASSERT_EQUAL(0u, ota.downloads);
}

void test_ota_low_battery_needs_usb_host_now() {
  // Below the limit no cable counts any more (a USB host alone does not
  // power the device with a chassis; a charger's flag lags an unplug).
  Rig r;
  FakeOta ota;
  r.cfg.mainsMode = false;
  r.battery.info = FakeBattery::charging();
  r.battery.info.percent = 20;
  r.power.usbHost = true;
  App& app = bootWithOta(r, ota);
  press(r, ViewAction::OtaCheck);
  press(r, ViewAction::OtaInstall);
  TEST_ASSERT_EQUAL(OtaError::LowBattery, app.model().ota.error);
  TEST_ASSERT_EQUAL(0u, ota.downloads);
  r.battery.info.percent = 30;  // charged up to the limit
  press(r, ViewAction::OtaCheck);
  press(r, ViewAction::OtaInstall);
  TEST_ASSERT_EQUAL(1u, ota.downloads);
}

void test_ota_power_rechecked_after_download() {
  Rig r;
  FakeOta ota;
  r.battery.info = FakeBattery::discharging();
  r.battery.info.percent = 31;
  App& app = bootWithOta(r, ota);
  press(r, ViewAction::OtaCheck);
  // Drained below the limit during the download.
  ota.onDownload = [&] { r.battery.info.percent = 29; };
  press(r, ViewAction::OtaInstall);
  TEST_ASSERT_EQUAL(1u, ota.downloads);
  TEST_ASSERT_EQUAL(0u, ota.installs);
  TEST_ASSERT_EQUAL(OtaError::LowBattery, app.model().ota.error);
}

void test_ota_install_checkpoints_learned_values() {
  FlashRig r;
  FakeOta ota;
  r.extras.ota = &ota;
  r.battery.info.remainingMah = 500;
  r.boot(WakeCause::Timer);
  r.ntp.epoch = kDay + 4 * 3600;
  r.battery.info.remainingMah = 480;
  r.boot(WakeCause::Timer);  // learned 5 mAh/h, checkpointed
  // 4 h later (a new window; the 12 h checkpoint is not due) the estimate
  // moves on.
  r.ntp.epoch = kDay + 8 * 3600;
  r.battery.info.remainingMah = 450;
  App& app = r.boot(WakeCause::Button);
  const uint32_t rate = app.state().battery.rateMilliMahPerHour;
  TEST_ASSERT_NOT_EQUAL(5000u, rate);
  press(r, ViewAction::OtaCheck);
  uint32_t stored = 0;
  ota.onInstall = [&] {
    FlashLog log(r.nor, kFlashLogSectors, kFlashLogSectors, kFlashSlotBytes);
    LearnedValues v;
    if (log.loadValue(kLearnedVersion, v) == LoadResult::Ok) stored = v.battery.rateMilliMahPerHour;
  };
  press(r, ViewAction::OtaInstall);
  TEST_ASSERT_EQUAL(1u, ota.installs);
  TEST_ASSERT_EQUAL_UINT32(rate, stored);
}

// --- Power log ------------------------------------------------------------------

namespace {

/// A Rig with a power log over 4 sectors of 4 KB.
struct PowerLogRig : Rig {
  uint8_t logBlock[4 * 4096];
  MemoryNorFlash nor{logBlock, sizeof logBlock, 4096};
  PowerLog log{nor};
  PowerLogRig() {
    extras.powerLog = &log;
    battery.info.remainingMah = 500;
    battery.info.standbyMa = -2;
  }
  std::vector<PowerEvent> records() {
    std::vector<PowerEvent> out;
    PowerLog::Cursor c = log.begin();
    uint32_t seq = 0;
    PowerEvent e;
    while (!c.done()) {
      if (log.next(c, 1000, seq, e)) out.push_back(e);
    }
    return out;
  }
};

}  // namespace

void test_power_log_records_wake_and_sleep() {
  PowerLogRig r;
  r.clock.epoch = kDay - 5;
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, r.app->mode());
  const std::vector<PowerEvent> recs = r.records();
  TEST_ASSERT_EQUAL(2, recs.size());
  const PowerEvent& w = recs[0];
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(PowerEventType::Wake), w.type);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(WakeCause::Timer), w.cause);
  TEST_ASSERT_EQUAL_UINT32(kDay - 5, w.epoch);
  TEST_ASSERT_EQUAL_UINT16(500, w.batMah);
  TEST_ASSERT_EQUAL_INT16(-110, w.avgMa);
  TEST_ASSERT_EQUAL_INT16(-2, w.standbyMa);
  TEST_ASSERT_EQUAL_UINT8(kPowerFlagBattery, w.flags);
  TEST_ASSERT_EQUAL_UINT32(1, w.wakes);
  const PowerEvent& s = recs[1];
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(PowerEventType::Sleep), s.type);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(WakeReason::Poll), s.cause);
  TEST_ASSERT_EQUAL_UINT32(kDay, s.epoch);  // after SNTP
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(PollOutcome::Ok), s.outcome);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(WifiJoinPath::Full), s.wifiPath);
  TEST_ASSERT_EQUAL_UINT8(1, s.wifiAttempts);
  TEST_ASSERT_EQUAL_UINT32(r.power.sleeps.back(), s.sleepSec);
  TEST_ASSERT_EQUAL_UINT8(0, s.flags & kPowerFlagMotionArmed);
  TEST_ASSERT_EQUAL_UINT32(0, s.logErrors);
}

void test_power_log_sleep_drain_on_info() {
  PowerLogRig r;
  r.clock.epoch = kDay - 5;
  r.boot(WakeCause::Timer);
  const uint32_t slept = r.power.sleeps.back();
  r.battery.info.remainingMah = 499;  // 1 mAh during the sleep
  r.boot(WakeCause::Button);
  const DeviceStatus& d = r.app->model().device;
  TEST_ASSERT_EQUAL_INT32(static_cast<int32_t>(3600000 / slept), d.sleepDrainMilliMahPerHour);
  TEST_ASSERT_EQUAL_UINT32(3, d.powerLogCount);
  TEST_ASSERT_EQUAL_UINT32(kDay - 5, d.powerLogSinceEpoch);
  TEST_ASSERT_EQUAL_UINT32(0, d.powerLogErrors);
}

void test_power_log_failure_does_not_stop_the_wake() {
  PowerLogRig r;
  r.nor.failAtProgram = 1;  // the flash dies on the first write
  r.boot(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, r.app->mode());
  TEST_ASSERT_EQUAL(1, r.power.sleeps.size());
  r.boot(WakeCause::Button);
  TEST_ASSERT_EQUAL(AppMode::Interactive, r.app->mode());
  TEST_ASSERT_TRUE(r.app->model().device.powerLogErrors > 0);
  TEST_ASSERT_EQUAL_INT32(-1, r.app->model().device.sleepDrainMilliMahPerHour);
}

void test_power_log_watchdog_skip_still_logged() {
  PowerLogRig r;
  r.boot(WakeCause::Watchdog);
  PersistentState s = r.app->state();
  s.watchdogStreak = 1;  // a hang before (see test_watchdog_streak_skips_network_once)
  TEST_ASSERT_TRUE(saveRecord(r.store, kPersistentStateVersion, s));
  r.boot(WakeCause::Watchdog);  // streak reached: no network, straight to sleep
  TEST_ASSERT_EQUAL(1u, r.wifi.connects);
  const std::vector<PowerEvent> recs = r.records();
  TEST_ASSERT_EQUAL(4, recs.size());
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(WakeCause::Watchdog), recs[2].cause);
  TEST_ASSERT_EQUAL_UINT32(2, recs[2].watchdogResets);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(PollOutcome::Unreachable), recs[3].outcome);
}

// --- Device config (app/config_service.h) ------------------------------------------

namespace {

/// A Rig with the device's settings flash (8 sectors: settings, learned
/// values, device config) and a ConfigService on it, as main.cpp wires it.
struct ConfigRig : Rig {
  uint8_t flashBlock[8 * 4096];
  MemoryNorFlash nor{flashBlock, sizeof flashBlock, 4096};
  ConfigService service{&nor};
  ConfigRig() {
    extras.flash = &nor;
    extras.config = &service;
  }
  App& bootWith(WakeCause cause, const DeviceConfig* seed = nullptr) {
    service.begin(seed);
    return boot(cause);
  }
};

DeviceConfig homeConfig() {
  DeviceConfig c = defaultDeviceConfig();
  copyString(c.wifiSsid, "home");
  copyString(c.wifiPassword, "secret-pass");
  copyString(c.serverUrl, "http://192.0.2.5:8000");
  copyString(c.apiKey, "bb_abcdefghijkl1234");
  return c;
}

}  // namespace

void test_config_is_handed_to_the_network_objects_at_boot() {
  ConfigRig r;
  const DeviceConfig seed = homeConfig();
  App& app = r.bootWith(WakeCause::PowerOn, &seed);
  TEST_ASSERT_TRUE(app.configured());
  TEST_ASSERT_EQUAL_STRING("home", r.wifi.ssidSet.c_str());
  TEST_ASSERT_EQUAL_STRING("secret-pass", r.wifi.passwordSet.c_str());
  TEST_ASSERT_EQUAL_STRING("home", app.model().connection.ssid);
  TEST_ASSERT_EQUAL_STRING("http://192.0.2.5:8000", r.client.serverUrl);
  TEST_ASSERT_EQUAL_STRING("bb_abcdefghijkl1234", r.client.apiKey);
  TEST_ASSERT_EQUAL_STRING(config::kTimeZoneName, r.client.timeZone);
  TEST_ASSERT_EQUAL_STRING(config::kNtpServer, r.ntp.server.c_str());
  TEST_ASSERT_EQUAL_UINT32(configSourceId(seed), app.config().sourceId);
  TEST_ASSERT_EQUAL_UINT32(configSourceId(seed), app.state().sourceId);
  TEST_ASSERT_EQUAL_STRING("192.0.2.5:8000", app.model().server);
  TEST_ASSERT_EQUAL_PTR(&app.config().timeZone, app.model().tz);
  TEST_ASSERT_EQUAL(1u, r.wifi.connects);
  TEST_ASSERT_TRUE(app.model().hasData);
  ui::UiData ui;
  toUiData(app.model(), UiContext{}, ui);
  TEST_ASSERT_EQUAL_STRING("192.0.2.5:8000", ui.connection.server);
}

void test_unconfigured_device_neither_joins_nor_alerts() {
  ConfigRig r;
  App& app = r.bootWith(WakeCause::PowerOn);
  TEST_ASSERT_FALSE(app.configured());
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_EQUAL(0u, r.wifi.connects);
  TEST_ASSERT_EQUAL(StepState::Failed, app.model().connection.wifi);
  TEST_ASSERT_EQUAL(WifiResult::NotConfigured, app.model().connection.wifiResult);
  TEST_ASSERT_EQUAL(StepState::Skipped, app.model().connection.server);
  ui::UiData ui;
  toUiData(app.model(), UiContext{}, ui);
  TEST_ASSERT_EQUAL(ui::ConnError::NotConfigured, ui.connection.error);
  TEST_ASSERT_EQUAL_STRING("", ui.connection.server);
  // Refreshes while awake cost nothing (no join) and raise nothing.
  r.run(25000);
  TEST_ASSERT_EQUAL(0u, r.wifi.connects);
  TEST_ASSERT_EQUAL(0u, r.ntp.syncs);
  TEST_ASSERT_EQUAL(0u, r.client.printersCalls);
  // Background wakes sleep the normal interval: no hot loop, no alert.
  for (int i = 0; i < 5; ++i) r.bootWith(WakeCause::Timer);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, r.app->mode());
  TEST_ASSERT_EQUAL_UINT32(config::kPollIntervalSec, r.power.sleeps.back());
  TEST_ASSERT_EQUAL(0u, r.wifi.connects);
  TEST_ASSERT_EQUAL(0u, r.app->state().log.size());
  TEST_ASSERT_TRUE(r.buzzer.played.empty());
  TEST_ASSERT_EQUAL_UINT32(0, r.app->state().counters.pollFailures);
  TEST_ASSERT_EQUAL_UINT32(0, r.app->state().counters.wifiFailures);
}

namespace {

/// The rig's Wi-Fi with a LAN address while connected (for the phone
/// setup server).
class AddressedWifi : public FakeWifi {
 public:
  explicit AddressedWifi(FakeWifi& w) : w_(w) {}
  bool isConnected() override { return w_.isConnected(); }
  bool localIp(char* buf, size_t size) override {
    snprintf(buf, size, "%s", w_.isConnected() ? "192.168.1.50" : "");
    return w_.isConnected();
  }

 private:
  FakeWifi& w_;
};

struct PhoneRig : ConfigRig {
  FakeListener net;
  AddressedWifi lan{wifi};
  FakeRandom random;
  char buf[kPhoneSetupBufferBytes];
  PhoneSetup phone{net, lan, clock, random, service, buf, sizeof buf};
  PhoneRig() { extras.phone = &phone; }
  void ask() {
    view.nextAction = ViewAction::PhoneSetup;
    touch.tap();
    clock.advanceMs(100);
    app->loop();
  }
};

}  // namespace

void test_phone_setup_joins_wifi_and_keeps_the_device_awake() {
  PhoneRig r;
  App& app = r.bootWith(WakeCause::PowerOn);
  TEST_ASSERT_FALSE(app.configured());
  // The wizard's Wi-Fi step stored a network; URL and key are missing, so
  // no poll cycle joins it.
  const ConfigAssignment wifi[] = {{"wifi.ssid", "home"}, {"wifi.password", "secret-pass"}};
  TEST_ASSERT_EQUAL(ConfigError::Ok, r.service.set(wifi, 2));
  r.run(1000);
  TEST_ASSERT_EQUAL(0u, r.wifi.connects);
  r.ask();
  TEST_ASSERT_EQUAL(1u, r.wifi.connects);
  TEST_ASSERT_EQUAL_STRING("home", r.wifi.ssidSet.c_str());
  PhoneSetupStatus s;
  r.phone.status(s);
  TEST_ASSERT_EQUAL(PhoneSetupState::Waiting, s.state);
  TEST_ASSERT_TRUE(r.net.opened);
  // Far past the idle timeout: awake while the phone may still send.
  r.run(config::kIdleTimeoutSec * 1000 * 3);
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_TRUE(r.power.sleeps.empty());
  // The phone stores URL and key: the poll loop serves it.
  const std::string body = "pin=004242&url=http%3A%2F%2F192.0.2.5%3A8000&key=bb_abcdefghijkl1234";
  r.net.push("POST /setup HTTP/1.1\r\nHost: 192.168.1.50\r\nContent-Type: "
             "application/x-www-form-urlencoded\r\nX-Pocket-Setup: 1\r\nContent-Length: " +
             std::to_string(body.size()) + "\r\n\r\n" + body);
  r.run(1000);
  r.phone.status(s);
  TEST_ASSERT_EQUAL(PhoneSetupState::Testing, s.state);
  TEST_ASSERT_TRUE(app.configured());
  r.phone.finish(true, "ok");
  r.run(1000);
  TEST_ASSERT_FALSE(r.phone.active());
  // Then the normal idle rules again.
  r.run(config::kIdleTimeoutSec * 1000 + 1000);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
}

void test_phone_setup_without_network_and_before_sleep() {
  PhoneRig r;
  App& app = r.bootWith(WakeCause::PowerOn);
  r.ask();  // no network configured: nothing to join, no server
  TEST_ASSERT_EQUAL(0u, r.wifi.connects);
  PhoneSetupStatus s;
  r.phone.status(s);
  TEST_ASSERT_EQUAL(PhoneSetupState::NoWifi, s.state);
  TEST_ASSERT_FALSE(r.net.opened);
  // Running, then the time is up: the device sleeps after the idle timeout
  // and the server is closed.
  const DeviceConfig home = homeConfig();
  r.bootWith(WakeCause::PowerOn, &home);
  r.ask();
  TEST_ASSERT_TRUE(r.net.opened);
  r.run(kPhoneSetupMaxMs + config::kIdleTimeoutSec * 1000 + 2000, 1000);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, r.app->mode());
  TEST_ASSERT_FALSE(r.net.opened);
  (void)app;
}

void test_config_from_another_thread_applies_without_reboot() {
  ConfigRig r;
  App& app = r.bootWith(WakeCause::PowerOn);
  TEST_ASSERT_FALSE(app.configured());
  r.view.calls.clear();
  // The shell sets the values one by one; the app picks them up in loop().
  TEST_ASSERT_EQUAL(ConfigError::Ok, r.service.set("wifi.ssid", "home"));
  TEST_ASSERT_EQUAL(ConfigError::Ok, r.service.set("wifi.password", "secret-pass"));
  TEST_ASSERT_EQUAL(ConfigError::Ok, r.service.set("bambuddy.url", "http://192.0.2.5:8000"));
  TEST_ASSERT_EQUAL(ConfigError::Ok, r.service.set("bambuddy.api_key", "bb_abcdefghijkl1234"));
  const uint32_t seq = r.service.changeSeq();
  r.clock.advanceMs(10);
  app.loop();
  TEST_ASSERT_TRUE(app.configured());
  TEST_ASSERT_EQUAL_STRING("home", r.wifi.ssidSet.c_str());
  TEST_ASSERT_EQUAL_STRING("bb_abcdefghijkl1234", r.client.apiKey);
  // Refreshed at once, showing the steps on the lit display.
  TEST_ASSERT_EQUAL(1u, r.wifi.connects);
  TEST_ASSERT_TRUE(r.view.count("conn") >= 2);
  TEST_ASSERT_EQUAL_STRING("data", r.view.calls.back().c_str());
  TEST_ASSERT_TRUE(app.model().hasData);
  TEST_ASSERT_EQUAL_UINT32(configSourceId(r.service.current()), app.state().sourceId);
  bool ok = false;
  TEST_ASSERT_TRUE(r.service.savedChange(seq, ok));
  TEST_ASSERT_TRUE(ok);
  // In flash: a reboot (power loss) comes up configured.
  memset(r.block, 0, sizeof r.block);
  r.wifi.connected = false;
  App& again = r.bootWith(WakeCause::PowerOn);
  TEST_ASSERT_TRUE(again.configured());
  TEST_ASSERT_EQUAL_STRING("home", r.wifi.ssidSet.c_str());
}

void test_connection_test_applies_the_guis_change_first() {
  ConfigRig r;
  App& app = r.bootWith(WakeCause::PowerOn);
  TEST_ASSERT_FALSE(app.configured());
  r.view.calls.clear();
  // The setup wizard stores its last value and asks for the test in the
  // same pass: the test must run with the new values, and only once.
  r.view.onTick = [&r] {
    r.view.onTick = nullptr;
    const ConfigAssignment all[] = {{"wifi.ssid", "home"},
                                    {"wifi.password", "secret-pass"},
                                    {"bambuddy.url", "http://192.0.2.5:8000"},
                                    {"bambuddy.api_key", "bb_abcdefghijkl1234"}};
    TEST_ASSERT_EQUAL(ConfigError::Ok, r.service.set(all, 4));
  };
  r.view.nextAction = ViewAction::RetryConnection;
  r.clock.advanceMs(10);
  app.loop();
  TEST_ASSERT_TRUE(app.configured());
  TEST_ASSERT_EQUAL(1u, r.wifi.connects);
  TEST_ASSERT_TRUE(r.view.count("conn") >= 2);  // the steps
  TEST_ASSERT_EQUAL_STRING("data", r.view.calls.back().c_str());
  TEST_ASSERT_TRUE(app.model().hasData);
  bool ok = false;
  TEST_ASSERT_TRUE(r.service.savedChange(r.service.changeSeq(), ok));
  TEST_ASSERT_TRUE(ok);
  // The change's own refresh was this test.
  const unsigned polls = r.client.printersCalls;
  r.clock.advanceMs(10);
  app.loop();
  TEST_ASSERT_EQUAL(1u, r.wifi.connects);
  TEST_ASSERT_EQUAL(polls, r.client.printersCalls);
}

void test_time_zone_change_before_a_test_refetches_history() {
  ConfigRig r;
  const DeviceConfig seed = homeConfig();
  App& app = r.bootWith(WakeCause::PowerOn, &seed);
  TEST_ASSERT_TRUE(app.model().hasData);
  const unsigned before = r.client.historyCalls;
  r.view.onTick = [&r] {
    r.view.onTick = nullptr;
    TEST_ASSERT_EQUAL(ConfigError::Ok, r.service.set("time.zone", "Europe/London"));
  };
  r.view.nextAction = ViewAction::RetryConnection;
  r.clock.advanceMs(10);
  app.loop();
  // Another day boundary: "Heute" is fetched again at once.
  TEST_ASSERT_EQUAL(before + 1, r.client.historyCalls);
}

void test_changed_network_drops_the_link_and_rejoins() {
  ConfigRig r;
  const DeviceConfig seed = homeConfig();
  App& app = r.bootWith(WakeCause::PowerOn, &seed);
  TEST_ASSERT_TRUE(r.wifi.connected);
  TEST_ASSERT_EQUAL_UINT8(6, app.state().wifi.ap.channel);
  const unsigned disconnects = r.wifi.disconnects;
  const unsigned setServers = r.client.setServerCalls;
  r.service.set("wifi.ssid", "other");
  r.clock.advanceMs(10);
  app.loop();
  TEST_ASSERT_EQUAL(disconnects + 1, r.wifi.disconnects);
  TEST_ASSERT_EQUAL_STRING("other", r.wifi.ssidSet.c_str());
  TEST_ASSERT_EQUAL(2u, r.wifi.connects);
  TEST_ASSERT_EQUAL_UINT8(0, r.wifi.hints.back().channel);  // the old channel is not tried
  TEST_ASSERT_EQUAL(setServers, r.client.setServerCalls);   // the server did not change
  TEST_ASSERT_TRUE(app.model().hasData);  // same server: data kept
}

void test_changed_server_drops_the_old_servers_data() {
  ConfigRig r;
  const DeviceConfig seed = homeConfig();
  r.client.setStatus(makeStatus(1, PrintState::Failed));
  App& app = r.bootWith(WakeCause::Timer, &seed);
  TEST_ASSERT_EQUAL(AppMode::Alerting, app.mode());
  TEST_ASSERT_EQUAL(1u, app.state().log.unacknowledgedCount());
  const uint32_t oldSource = app.state().sourceId;
  // A new key for the same server keeps everything.
  r.service.set("bambuddy.api_key", "bb_other_key_000");
  r.clock.advanceMs(10);
  app.loop();
  TEST_ASSERT_EQUAL_STRING("bb_other_key_000", r.client.apiKey);
  TEST_ASSERT_EQUAL_UINT32(oldSource, app.state().sourceId);
  TEST_ASSERT_EQUAL(1u, app.state().log.unacknowledgedCount());
  // Another server: its data and alerts are not this one's.
  r.client.setStatus(makeStatus(1, PrintState::Idle));
  const size_t beeps = r.buzzer.played.size();
  r.service.set("bambuddy.url", "http://192.0.2.6:8000");
  r.clock.advanceMs(10);
  app.loop();
  TEST_ASSERT_NOT_EQUAL(oldSource, app.state().sourceId);
  TEST_ASSERT_EQUAL_UINT32(configSourceId(r.service.current()), app.state().sourceId);
  TEST_ASSERT_EQUAL(0u, app.state().log.size());
  TEST_ASSERT_EQUAL(AppMode::Interactive, app.mode());
  TEST_ASSERT_TRUE(app.model().hasData);  // the new server's first poll
  TEST_ASSERT_EQUAL(PrintState::Idle, app.state().lastGoodPoll.printers[0].state);
  TEST_ASSERT_EQUAL_STRING("192.0.2.6:8000", app.model().server);
  r.run(config::kAlertBeepRepeatSec * 1000 + 500);
  TEST_ASSERT_EQUAL(beeps, r.buzzer.played.size());  // no more beeping
}

void test_time_zone_and_ntp_changes_apply() {
  ConfigRig r;
  const DeviceConfig seed = homeConfig();
  App& app = r.bootWith(WakeCause::PowerOn, &seed);
  const unsigned syncs = r.ntp.syncs;
  const unsigned history = r.client.historyCalls;
  r.service.set("time.zone", "America/New_York");
  r.service.set("time.utc_offset", "-300");
  r.service.set("time.eu_dst", "off");
  r.service.set("time.ntp_server", "192.0.2.1");
  r.clock.advanceMs(10);
  app.loop();
  TEST_ASSERT_EQUAL_INT16(-300, app.config().timeZone.utcOffsetMin);
  TEST_ASSERT_FALSE(app.config().timeZone.euDst);
  TEST_ASSERT_EQUAL_STRING("America/New_York", r.client.timeZone);
  TEST_ASSERT_EQUAL_STRING("192.0.2.1", r.ntp.server.c_str());
  TEST_ASSERT_EQUAL(syncs + 1, r.ntp.syncs);  // asked the new server
  TEST_ASSERT_EQUAL(history + 1, r.client.historyCalls);  // the day changed with the zone
  ui::UiData ui;
  toUiData(app.model(), UiContext{}, ui);
  TEST_ASSERT_EQUAL_INT16(-300, ui.tz.utcOffsetMin);
}

void test_unchanged_config_does_not_refresh() {
  ConfigRig r;
  const DeviceConfig seed = homeConfig();
  App& app = r.bootWith(WakeCause::PowerOn, &seed);
  const unsigned polls = r.client.printersCalls;
  r.service.set("wifi.ssid", "x");
  r.service.set("wifi.ssid", "home");  // back to what is applied
  r.clock.advanceMs(10);
  app.loop();
  TEST_ASSERT_EQUAL(polls, r.client.printersCalls);
  TEST_ASSERT_EQUAL(1u, r.wifi.connects);
}

void test_reset_config_goes_offline_quietly() {
  ConfigRig r;
  const DeviceConfig seed = homeConfig();
  App& app = r.bootWith(WakeCause::PowerOn, &seed);
  r.service.reset();
  r.clock.advanceMs(10);
  app.loop();
  TEST_ASSERT_FALSE(app.configured());
  TEST_ASSERT_FALSE(r.wifi.connected);
  TEST_ASSERT_EQUAL(WifiResult::NotConfigured, app.model().connection.wifiResult);
  TEST_ASSERT_EQUAL(1u, r.wifi.connects);
}

void test_config_change_during_sleep_entry_is_saved() {
  ConfigRig r;
  const DeviceConfig seed = homeConfig();
  // The shell sets a value while the background wake runs; the wake ends
  // in goToSleep() without another loop() pass (a deep sleep resets).
  r.wifi.onConnect = [&r] { r.service.set("time.ntp_server", "192.0.2.1"); };
  App& app = r.bootWith(WakeCause::Timer, &seed);
  TEST_ASSERT_EQUAL(AppMode::Sleeping, app.mode());
  bool ok = false;
  TEST_ASSERT_TRUE(r.service.savedChange(r.service.changeSeq(), ok));
  TEST_ASSERT_TRUE(ok);
  TEST_ASSERT_EQUAL_STRING("192.0.2.1", r.ntp.server.c_str());
  // In flash: the next boot (after the reset of a deep sleep) has it.
  ConfigService again(&r.nor);
  again.begin();
  TEST_ASSERT_EQUAL_STRING("192.0.2.1", again.current().ntpServer);
}

void test_wifi_scan_runs_on_the_app_thread() {
  ConfigRig r;
  App& app = r.bootWith(WakeCause::PowerOn);
  WifiScanEntry a;
  copyString(a.ssid, "b-net");
  a.rssi = -70;
  WifiScanEntry b = a;
  copyString(b.ssid, "a-net");
  b.rssi = -40;
  r.wifi.scanAps = {a, b, a};
  app.loop();
  TEST_ASSERT_EQUAL(0u, r.wifi.scans);  // nobody asked
  r.service.requestScan();
  app.loop();
  TEST_ASSERT_EQUAL(1u, r.wifi.scans);
  TEST_ASSERT_EQUAL_UINT32(1, r.service.scanSeq());
  WifiScanList l;
  TEST_ASSERT_TRUE(r.service.scanResult(l));
  TEST_ASSERT_EQUAL_UINT8(2, l.count);
  TEST_ASSERT_EQUAL_STRING("a-net", l.items[0].ssid);
  r.wifi.scanOk = false;
  r.service.requestScan();
  app.loop();
  TEST_ASSERT_FALSE(r.service.scanResult(l));
  TEST_ASSERT_EQUAL_UINT32(2, r.service.scanSeq());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_power_on_shows_connection_then_data);
  RUN_TEST(test_timer_wake_without_events_sleeps_silently);
  RUN_TEST(test_running_print_schedules_prefinish_wake);
  RUN_TEST(test_sleep_return_wakes_on_next_loop);
  RUN_TEST(test_failed_print_alerts_with_problem_beep);
  RUN_TEST(test_alert_repeats_then_sleeps_unacknowledged);
  RUN_TEST(test_touch_silences_and_acknowledge_action_acknowledges);
  RUN_TEST(test_touch_reaches_view_press_and_release);
  RUN_TEST(test_quiet_hours_light_display_but_do_not_beep);
  RUN_TEST(test_alert_plays_on_chosen_output);
  RUN_TEST(test_tone_router_switch_stops_old_output);
  RUN_TEST(test_speaker_volume_edit_is_applied_and_persisted);
  RUN_TEST(test_speaker_setting_without_speaker_uses_buzzer);
  RUN_TEST(test_test_tone_plays_once_even_in_quiet_hours);
  RUN_TEST(test_quiet_hours_mute_speaker_alerts);
  RUN_TEST(test_unknown_clock_still_beeps);
  RUN_TEST(test_prefinish_short_beep_once);
  RUN_TEST(test_finish_alert_done_pattern);
  RUN_TEST(test_new_alert_during_interactive_refresh);
  RUN_TEST(test_interactive_refresh_and_idle_timeout);
  RUN_TEST(test_refresh_now_action_polls);
  RUN_TEST(test_wifi_failure_steps_and_server_alert_after_three);
  RUN_TEST(test_unauthorized_marks_api_key_step);
  RUN_TEST(test_server_down_marks_server_step_and_keeps_old_data_stale);
  RUN_TEST(test_queue_failure_keeps_poll);
  RUN_TEST(test_watchdog_streak_skips_network_once);
  RUN_TEST(test_watchdog_streak_does_not_block_button_wake);
  RUN_TEST(test_streak_persisted_before_network);
  RUN_TEST(test_wifi_cache_persisted_and_used_on_next_wake);
  RUN_TEST(test_wifi_stale_cache_falls_back_and_counts_no_failure);
  RUN_TEST(test_wifi_watchdog_wake_drops_cache);
  RUN_TEST(test_wifi_join_time_reported);
  RUN_TEST(test_wifi_failed_wake_drops_cache);
  RUN_TEST(test_corrupt_store_starts_fresh);
  RUN_TEST(test_persistent_state_fits_backup_ram);
  RUN_TEST(test_alert_screen_kept_on_refresh);
  RUN_TEST(test_failed_refreshes_do_not_raise_server_alert);
  RUN_TEST(test_unknown_clock_sleeps_poll_interval);
  RUN_TEST(test_ntp_once_per_wake);
  RUN_TEST(test_failed_ntp_not_retried_on_refresh);
  RUN_TEST(test_manual_refresh_restarts_idle_timer);
  RUN_TEST(test_log_view_masks_ssid);
  RUN_TEST(test_log_view_says_not_configured_and_uses_the_config_zone);
  RUN_TEST(test_log_view_runs_end_to_end);
  RUN_TEST(test_state_from_other_source_discarded);
  RUN_TEST(test_mains_detected_never_sleeps_and_polls_every_30s);
  RUN_TEST(test_mains_without_chassis_and_by_usb_host);
  RUN_TEST(test_cold_boot_without_gauge_is_mains_at_once);
  RUN_TEST(test_gauge_glitch_on_timer_wake_still_sleeps);
  RUN_TEST(test_battery_interactive_wake_unchanged);
  RUN_TEST(test_mains_mode_disabled_keeps_battery_rules);
  RUN_TEST(test_mains_timer_wake_stays_awake_with_display_on);
  RUN_TEST(test_battery_timer_wake_with_lagging_current_sleeps);
  RUN_TEST(test_battery_timer_wake_with_stale_current_never_lights_display);
  RUN_TEST(test_wall_charger_full_battery_detected_while_in_use);
  RUN_TEST(test_gauge_without_current_sense_keeps_battery_rules);
  RUN_TEST(test_gauge_without_current_sense_charging_is_mains);
  RUN_TEST(test_soc_gauge_charging_is_mains);
  RUN_TEST(test_soc_gauge_discharging_keeps_battery_rules);
  RUN_TEST(test_soc_gauge_trend_spans_sleeps);
  RUN_TEST(test_battery_timer_wake_slow_poll_does_not_confirm_mains);
  RUN_TEST(test_plug_in_while_awake_switches_to_mains);
  RUN_TEST(test_unplug_falls_back_to_battery);
  RUN_TEST(test_unplug_in_quiet_hours_lights_display_then_sleeps);
  RUN_TEST(test_mains_quiet_hours_display_off_keeps_polling);
  RUN_TEST(test_mains_quiet_hours_enter_and_leave);
  RUN_TEST(test_mains_key_in_quiet_hours_lights_display_for_idle_timeout);
  RUN_TEST(test_mains_alert_in_quiet_hours_lights_display_silently);
  RUN_TEST(test_mains_alert_daytime_beeps_then_stays_awake);
  RUN_TEST(test_mains_wifi_drop_rejoins_on_next_refresh);
  RUN_TEST(test_mains_server_alert_after_three_poll_intervals);
  RUN_TEST(test_mains_wifi_outage_backs_off);
  RUN_TEST(test_mains_server_down_backs_off);
  RUN_TEST(test_mains_ntp_resync);
  RUN_TEST(test_completed_cycle_clears_watchdog_streak);
  RUN_TEST(test_history_only_while_display_is_on);
  RUN_TEST(test_history_needs_a_clock_and_survives_failures);
  RUN_TEST(test_history_refetched_after_midnight);
  RUN_TEST(test_history_failed_after_midnight_is_dropped);
  RUN_TEST(test_history_forced_by_refresh_only);
  RUN_TEST(test_camera_request_with_token);
  RUN_TEST(test_camera_without_wifi);
  RUN_TEST(test_motion_wake_is_interactive_and_counted);
  RUN_TEST(test_motion_wake_off_by_default_when_sleeping);
  RUN_TEST(test_motion_setting_arms_sleep_with_sensitivity);
  RUN_TEST(test_motion_wake_not_armed_in_quiet_hours);
  RUN_TEST(test_motion_wake_in_quiet_hours_stays_dark);
  RUN_TEST(test_motion_streak_disarms_until_key_press);
  RUN_TEST(test_key_press_after_motion_wake_resets_streak);
  RUN_TEST(test_settings_default_to_app_config);
  RUN_TEST(test_settings_edit_applies_saves_and_drives_sleep);
  RUN_TEST(test_settings_saved_before_sleep_even_without_pause);
  RUN_TEST(test_settings_survive_power_loss_and_skip_flash_on_normal_wakes);
  RUN_TEST(test_corrupt_flash_settings_fall_back_to_defaults);
  RUN_TEST(test_settings_version_bump_loads_defaults);
  RUN_TEST(test_settings_v2_record_migrates);
  RUN_TEST(test_settings_v2_record_of_wrong_size_loads_defaults);
  RUN_TEST(test_settings_v3_record_migrates);
  RUN_TEST(test_factory_reset_restores_defaults_at_once);
  RUN_TEST(test_disabled_alert_kind_is_silent);
  RUN_TEST(test_beep_switched_off_still_shows_alert);
  RUN_TEST(test_gentle_beep_once);
  RUN_TEST(test_quiet_hours_switched_off_beeps_at_night);
  RUN_TEST(test_flip_and_calibration_reach_the_touch_panel);
  RUN_TEST(test_manual_and_auto_brightness);
  RUN_TEST(test_mains_mode_switched_off_returns_to_battery_rules);
  RUN_TEST(test_battery_countdown_learns_over_wakes);
  RUN_TEST(test_battery_countdown_unknown_while_charging);
  RUN_TEST(test_full_cell_on_charger_is_not_learned);
  RUN_TEST(test_failed_settings_save_is_retried_and_shown);
  RUN_TEST(test_failed_save_gives_up_across_wakes);
  RUN_TEST(test_unsaved_change_is_saved_on_next_wake);
  RUN_TEST(test_restored_battery_window_does_not_count_off_time);
  RUN_TEST(test_countdown_hidden_on_usb_with_mains_mode_off);
  RUN_TEST(test_factory_reset_sanitizes_odd_config);
  RUN_TEST(test_timer_wake_chain_keeps_rescheduling);
  RUN_TEST(test_sleep_without_clock_uses_poll_interval);
  RUN_TEST(test_sleep_is_bounded_by_min_and_interval);
  RUN_TEST(test_slow_rtc_is_learned_and_compensated);
  RUN_TEST(test_rtc_rate_learned_from_short_wake_cycles);
  RUN_TEST(test_prefinish_switched_off_wakes_at_eta);
  RUN_TEST(test_ota_check_finds_newer_version);
  RUN_TEST(test_ota_check_up_to_date_and_errors);
  RUN_TEST(test_ota_check_joins_wifi_or_reports_it);
  RUN_TEST(test_ota_install_downloads_persists_and_installs);
  RUN_TEST(test_ota_install_download_failure);
  RUN_TEST(test_ota_refused_on_low_battery);
  RUN_TEST(test_ota_low_battery_ok_on_cable);
  RUN_TEST(test_ota_daily_check_on_mains_announces_only);
  RUN_TEST(test_ota_no_daily_check_on_battery);
  RUN_TEST(test_ota_gauge_glitch_counts_as_empty);
  RUN_TEST(test_ota_without_chassis_installs);
  RUN_TEST(test_ota_install_rejoins_wifi);
  RUN_TEST(test_ota_install_saves_pending_settings_first);
  RUN_TEST(test_ota_refused_while_leaving_mains);
  RUN_TEST(test_ota_low_battery_needs_usb_host_now);
  RUN_TEST(test_ota_power_rechecked_after_download);
  RUN_TEST(test_ota_install_checkpoints_learned_values);
  RUN_TEST(test_power_log_records_wake_and_sleep);
  RUN_TEST(test_power_log_sleep_drain_on_info);
  RUN_TEST(test_power_log_failure_does_not_stop_the_wake);
  RUN_TEST(test_power_log_watchdog_skip_still_logged);
  RUN_TEST(test_config_is_handed_to_the_network_objects_at_boot);
  RUN_TEST(test_unconfigured_device_neither_joins_nor_alerts);
  RUN_TEST(test_phone_setup_joins_wifi_and_keeps_the_device_awake);
  RUN_TEST(test_phone_setup_without_network_and_before_sleep);
  RUN_TEST(test_config_from_another_thread_applies_without_reboot);
  RUN_TEST(test_connection_test_applies_the_guis_change_first);
  RUN_TEST(test_time_zone_change_before_a_test_refetches_history);
  RUN_TEST(test_changed_network_drops_the_link_and_rejoins);
  RUN_TEST(test_changed_server_drops_the_old_servers_data);
  RUN_TEST(test_time_zone_and_ntp_changes_apply);
  RUN_TEST(test_unchanged_config_does_not_refresh);
  RUN_TEST(test_reset_config_goes_offline_quietly);
  RUN_TEST(test_config_change_during_sleep_entry_is_saved);
  RUN_TEST(test_wifi_scan_runs_on_the_app_thread);
  return UNITY_END();
}
