// Tests of the Zephyr platform layer (zephyr/app/src/zephyr_*.cpp) on
// native_sim: the parts with logic of their own (flash geometry, state
// store bounds, clock, touch latch, the TCP deadline, the panel's flip and
// byte order on a recording display, the buzzer pattern on a GPIO pin). The shared code on
// top is tested by the CMake host tests (test/CMakeLists.txt: `cmake -S test -B build/test
// && cmake --build build/test -j && ctest --test-dir build/test`).
//
// SPDX-License-Identifier: AGPL-3.0-or-later

#include <string.h>

#include <zephyr/drivers/buzzer.h>
#include <zephyr/drivers/gpio/gpio_emul.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/net/socket.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/ztest.h>

#include "platform/flash_log.h"
#include "platform/persist.h"
#include "test_display.h"
#include "zephyr_platform.h"

using namespace pocket;

// --- Flash -------------------------------------------------------------------

ZTEST(pocket_flash, test_geometry_and_nor_ops) {
  zp::ZephyrNorFlash flash(PARTITION_ID(test_partition));
  zassert_equal(flash.size(), 0x4000u);
  zassert_equal(flash.sectorSize(), 4096u);
  zassert_true(flash.eraseSector(0));
  zassert_false(flash.eraseSector(100), "unaligned erase must fail");
  const char msg[] = "pocket";
  zassert_true(flash.program(16, msg, sizeof msg));
  char back[sizeof msg] = {};
  zassert_true(flash.read(16, back, sizeof back));
  zassert_mem_equal(back, msg, sizeof msg);
  zassert_false(flash.read(0x4000 - 2, back, 4), "read past the end must fail");
}

ZTEST(pocket_flash, test_missing_partition) {
  zp::ZephyrNorFlash flash(-1);
  zassert_equal(flash.size(), 0u);
  char b;
  zassert_false(flash.read(0, &b, 1));
}

ZTEST(pocket_flash, test_flash_log_round_trip) {
  // The shared settings store (wear spreading, CRC) on the flash_map API.
  zp::ZephyrNorFlash flash(PARTITION_ID(test_partition));
  FlashLog log(flash, 0, 4, 64);
  zassert_true(log.erase());
  for (uint32_t i = 0; i < 200; ++i) zassert_true(log.saveValue(1, i));
  uint32_t v = 0;
  zassert_equal(log.loadValue(1, v), LoadResult::Ok);
  zassert_equal(v, 199u);
  FlashLog again(flash, 0, 4, 64);  // fresh scan, as after a reset
  zassert_equal(again.loadValue(1, v), LoadResult::Ok);
  zassert_equal(v, 199u);
}

ZTEST_SUITE(pocket_flash, NULL, NULL, NULL, NULL, NULL);

// --- State store / clock ----------------------------------------------------------

ZTEST(pocket_state, test_ram_fallback_bounds) {
  zp::ZephyrStateStore store;  // no zephyr,state-store: RAM fallback
  const size_t cap = store.capacity();
  zassert_true(cap >= 512);
  uint8_t b[4] = {1, 2, 3, 4};
  zassert_true(store.write(cap - 4, b, 4));
  zassert_false(store.write(cap - 3, b, 4));
  zassert_false(store.read(cap + 1, b, 0));
  struct Rec {
    uint32_t a;
    uint16_t b;
  } rec{0xC0FFEE, 7}, out{};
  zassert_true(saveRecord(store, 3, rec));
  zassert_equal(loadRecord(store, 3, out), LoadResult::Ok);
  zassert_equal(out.a, 0xC0FFEEu);
  zassert_equal(loadRecord(store, 4, out), LoadResult::BadVersion);
}

ZTEST(pocket_state, test_clock) {
  zp::ZephyrClock clock;
  clock.begin();  // no RTC on native_sim
  zassert_equal(clock.nowEpoch(), 0, "unset clock reads 0");
  clock.setEpoch(1797415200);
  k_msleep(1100);
  const int64_t now = clock.nowEpoch();
  zassert_true(now >= 1797415201 && now <= 1797415202, "now=%lld", (long long)now);
}

ZTEST_SUITE(pocket_state, NULL, NULL, NULL, NULL, NULL);

// --- Touch -------------------------------------------------------------------

namespace {
void report(int x, int y, bool down) {
  input_report_abs(NULL, INPUT_ABS_X, x, false, K_FOREVER);
  input_report_abs(NULL, INPUT_ABS_Y, y, false, K_FOREVER);
  input_report_key(NULL, INPUT_BTN_TOUCH, down ? 1 : 0, true, K_FOREVER);
}
}  // namespace

ZTEST(pocket_touch, test_press_release_and_latch) {
  zp::ZephyrTouch touch(800, 480);
  report(100, 50, true);
  TouchSample s = touch.read();
  zassert_true(s.pressed);
  zassert_equal(s.point.x, 100);
  zassert_equal(s.point.y, 50);
  report(100, 50, false);
  zassert_false(touch.read().pressed);
  // A tap between two reads is still seen once.
  report(10, 20, true);
  report(10, 20, false);
  zassert_true(touch.read().pressed);
  zassert_false(touch.read().pressed);
}

ZTEST(pocket_touch, test_flip_and_clamp) {
  zp::ZephyrTouch touch(800, 480);
  touch.setFlipped(true);
  report(0, 0, true);
  TouchSample s = touch.read();
  zassert_equal(s.point.x, 799);
  zassert_equal(s.point.y, 479);
  touch.setFlipped(false);
  report(900, 500, true);
  s = touch.read();
  zassert_equal(s.point.x, 799);
  zassert_equal(s.point.y, 479);
  report(0, 0, false);
  (void)touch.read();
}

ZTEST(pocket_touch, test_report_wakes_the_loop) {
  zp::ZephyrTouch touch(800, 480);
  report(300, 200, true);
  (void)touch.read();
  (void)zp::ZephyrTouch::waitEvent(0);  // whatever earlier tests left
  // Nothing new: the wait runs to its timeout.
  int64_t t0 = k_uptime_get();
  zassert_false(zp::ZephyrTouch::waitEvent(20));
  zassert_true(k_uptime_get() - t0 >= 20);
  // The same report again (a finger held still) is nothing new either.
  report(300, 200, true);
  zassert_false(zp::ZephyrTouch::waitEvent(0));
  // A move ends the wait at once, as does the release.
  report(310, 200, true);
  t0 = k_uptime_get();
  zassert_true(zp::ZephyrTouch::waitEvent(1000));
  zassert_true(k_uptime_get() - t0 < 1000);
  report(310, 200, false);
  zassert_true(zp::ZephyrTouch::waitEvent(1000));
  (void)touch.read();
  // A tap within one pass: one wake for both reports; the read that hands
  // on the press wakes the loop again for the release.
  report(50, 60, true);
  report(50, 60, false);
  zassert_true(zp::ZephyrTouch::waitEvent(0));
  zassert_true(touch.read().pressed);
  zassert_true(zp::ZephyrTouch::waitEvent(0));
  zassert_false(touch.read().pressed);
  zassert_false(zp::ZephyrTouch::waitEvent(0));
}

ZTEST_SUITE(pocket_touch, NULL, NULL, NULL, NULL, NULL);

// --- TCP ---------------------------------------------------------------------
// A loopback server on the host (native_sim offloaded sockets) answers one
// request; a second one accepts but never answers (deadline test).

namespace {

int g_listenFd = -1;
uint16_t g_port = 0;
bool g_silent = false;
K_THREAD_STACK_DEFINE(g_serverStack, 4096);
struct k_thread g_serverThread;

void server(void*, void*, void*) {
  const int fd = zsock_accept(g_listenFd, NULL, NULL);
  if (fd < 0) return;
  char req[256];
  (void)zsock_recv(fd, req, sizeof req, 0);
  if (g_silent) {
    k_msleep(1500);
  } else {
    const char resp[] = "HTTP/1.0 200 OK\r\nContent-Length: 5\r\n\r\nhello";
    (void)zsock_send(fd, resp, sizeof resp - 1, 0);
  }
  zsock_close(fd);
}

void startServer(bool silent) {
  g_silent = silent;
  g_listenFd = zsock_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  zassert_true(g_listenFd >= 0);
  int one = 1;
  zsock_setsockopt(g_listenFd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in a = {};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(0x7f000001);
  a.sin_port = 0;
  zassert_equal(zsock_bind(g_listenFd, reinterpret_cast<struct sockaddr*>(&a), sizeof a), 0);
  socklen_t len = sizeof a;
  zassert_equal(zsock_getsockname(g_listenFd, reinterpret_cast<struct sockaddr*>(&a), &len), 0);
  g_port = ntohs(a.sin_port);
  zassert_equal(zsock_listen(g_listenFd, 1), 0);
  k_thread_create(&g_serverThread, g_serverStack, K_THREAD_STACK_SIZEOF(g_serverStack), server,
                  NULL, NULL, NULL, K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
}

void stopServer() {
  k_thread_join(&g_serverThread, K_SECONDS(5));
  zsock_close(g_listenFd);
  g_listenFd = -1;
}

}  // namespace

ZTEST(pocket_tcp, test_request_response) {
  startServer(false);
  zp::ZephyrTcpConnection tcp;
  zassert_true(tcp.connect("127.0.0.1", g_port, 3000));
  const char req[] = "GET / HTTP/1.0\r\n\r\n";
  zassert_true(tcp.write(req, sizeof req - 1));
  char buf[64] = {};
  const size_t n = tcp.readBytes(buf, sizeof buf - 1);
  zassert_true(n > 0);
  zassert_not_null(strstr(buf, "hello"));
  zassert_equal(tcp.read(), -1, "end of stream after close");
  zassert_false(tcp.timedOut());
  tcp.stop();
  stopServer();
}

ZTEST(pocket_tcp, test_deadline) {
  startServer(true);
  zp::ZephyrTcpConnection tcp;
  zassert_true(tcp.connect("127.0.0.1", g_port, 500));
  zassert_true(tcp.write("x", 1));
  const int64_t t0 = k_uptime_get();
  zassert_equal(tcp.read(), -1);
  const int64_t waited = k_uptime_get() - t0;
  zassert_true(tcp.timedOut());
  zassert_true(waited < 1000, "waited %lld ms", (long long)waited);
  tcp.stop();
  stopServer();
}

ZTEST(pocket_tcp, test_connect_refused) {
  zp::ZephyrTcpConnection tcp;
  // Port 1 on loopback: nothing listens.
  zassert_false(tcp.connect("127.0.0.1", 1, 1000));
  zassert_equal(tcp.read(), -1);
}

ZTEST_SUITE(pocket_tcp, NULL, NULL, NULL, NULL, NULL);

// --- Panel -------------------------------------------------------------------
// ZephyrPanel on the recording display (chosen zephyr,display, 800x480). In
// the rgb565x variant the display only takes big-endian RGB565.

namespace {

const struct device* const kTestDisplay = DEVICE_DT_GET(DT_NODELABEL(test_display));
constexpr bool kBigEndian = DT_PROP(DT_NODELABEL(test_display), rgb565x_only);

const test_display_record& rec() { return *test_display_get(kTestDisplay); }

/// What the display must receive for pixel value v.
uint16_t onWire(uint16_t v) { return kBigEndian ? BSWAP_16(v) : v; }

/// Pixels 0x1101, 0x1102, ... (distinct bytes, so a swap shows).
void fill(ui::Color* px, size_t n) {
  for (size_t i = 0; i < n; ++i) px[i] = static_cast<ui::Color>(0x1101 + i);
}

void checkWrite(int x, int y, int w, int h, bool reversed, int line) {
  const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
  zassert_equal(rec().writes, 1u, "line %d: %u writes", line, rec().writes);
  zassert_equal(rec().x, x, "line %d: x=%u", line, rec().x);
  zassert_equal(rec().y, y, "line %d: y=%u", line, rec().y);
  zassert_equal(rec().desc.width, w, "line %d", line);
  zassert_equal(rec().desc.height, h, "line %d", line);
  zassert_equal(rec().desc.pitch, w, "line %d", line);
  zassert_equal(rec().desc.buf_size, n * sizeof(ui::Color), "line %d", line);
  zassert_equal(rec().copied, n, "line %d", line);
  for (size_t i = 0; i < n; ++i) {
    const uint16_t src = static_cast<uint16_t>(0x1101 + (reversed ? n - 1 - i : i));
    zassert_equal(rec().pixels[i], onWire(src), "line %d: pixel %zu is 0x%04x", line, i,
                  rec().pixels[i]);
  }
}

void panelBefore(void*) { test_display_reset(kTestDisplay); }

}  // namespace

ZTEST(pocket_panel, test_geometry_and_format) {
  zp::ZephyrPanel panel;
  zassert_true(panel.ready());
  zassert_equal(panel.width(), 800);
  zassert_equal(panel.height(), 480);
  // RGB565 is current: left alone. RGB565X only: switching is tried once.
  zassert_equal(rec().setFormatCalls, kBigEndian ? 1u : 0u);
}

ZTEST(pocket_panel, test_push_unflipped) {
  zp::ZephyrPanel panel;
  test_display_reset(kTestDisplay);
  ui::Color px[6];
  fill(px, 6);
  panel.push(10, 20, 3, 2, px);
  checkWrite(10, 20, 3, 2, false, __LINE__);
}

ZTEST(pocket_panel, test_push_flipped) {
  zp::ZephyrPanel panel;
  panel.setFlipped(true);
  ui::Color px[800];

  // Even count: the rect moves to (W-x-w, H-y-h), pixels run backwards.
  test_display_reset(kTestDisplay);
  fill(px, 6);
  panel.push(10, 20, 3, 2, px);
  checkWrite(800 - 10 - 3, 480 - 20 - 2, 3, 2, true, __LINE__);

  // Odd count (the middle pixel stays).
  test_display_reset(kTestDisplay);
  fill(px, 9);
  panel.push(0, 0, 3, 3, px);
  checkWrite(797, 477, 3, 3, true, __LINE__);

  // A single pixel, corner to corner, both ways.
  test_display_reset(kTestDisplay);
  fill(px, 1);
  panel.push(0, 0, 1, 1, px);
  checkWrite(799, 479, 1, 1, true, __LINE__);
  test_display_reset(kTestDisplay);
  fill(px, 1);
  panel.push(799, 479, 1, 1, px);
  checkWrite(0, 0, 1, 1, true, __LINE__);

  // A full top row becomes the bottom row.
  test_display_reset(kTestDisplay);
  fill(px, 800);
  panel.push(0, 0, 800, 1, px);
  checkWrite(0, 479, 800, 1, true, __LINE__);

  // Unflipped again.
  panel.setFlipped(false);
  test_display_reset(kTestDisplay);
  fill(px, 6);
  panel.push(10, 20, 3, 2, px);
  checkWrite(10, 20, 3, 2, false, __LINE__);
}

ZTEST(pocket_panel, test_push_empty) {
  zp::ZephyrPanel panel;
  test_display_reset(kTestDisplay);
  ui::Color px[1] = {0x1234};
  panel.push(0, 0, 0, 1, px);
  panel.push(0, 0, 1, 0, px);
  panel.push(0, 0, -1, 1, px);
  panel.setFlipped(true);
  panel.push(0, 0, 0, 0, px);
  zassert_equal(rec().writes, 0u);
  zassert_equal(px[0], 0x1234, "buffer untouched");
}

ZTEST(pocket_panel, test_wake_sleep_blanking) {
  zp::ZephyrPanel panel;
  test_display_reset(kTestDisplay);
  panel.wake();
  zassert_equal(rec().blankingOff, 1u);
  zassert_equal(rec().blankingOn, 0u);
  zassert_false(rec().blanked);
  panel.sleep();
  zassert_equal(rec().blankingOn, 1u);
  zassert_true(rec().blanked);
  panel.wake();
  zassert_equal(rec().blankingOff, 2u);
  zassert_false(rec().blanked);
}

ZTEST_SUITE(pocket_panel, NULL, NULL, panelBefore, NULL, NULL);

// --- Buzzer ------------------------------------------------------------------
// ZephyrBuzzer on a gpio-buzzer (alias buzzer0) at pin 3 of the emulated
// GPIO port.

namespace {

const struct device* const kBuzzerDev = DEVICE_DT_GET(DT_ALIAS(buzzer0));
const struct gpio_dt_spec kBuzzerPin = GPIO_DT_SPEC_GET(DT_ALIAS(buzzer0), gpios);

int pin() { return gpio_emul_output_get(kBuzzerPin.port, kBuzzerPin.pin); }

void buzzerBefore(void*) {
  zassert_ok(buzzer_stop(kBuzzerDev));
  zassert_equal(pin(), 0);
}

struct Edge {
  int64_t atMs;
  int level;
};

}  // namespace

ZTEST(pocket_buzzer, test_problem_pattern_timeline) {
  zp::ZephyrBuzzer buzzer;
  buzzer.begin();

  // 2700 Hz 150 ms, pause 100, 150, pause 100, 150 (src/platform/tone.cpp);
  // a GPIO buzzer sounds for any frequency.
  const int64_t t0 = k_uptime_get();
  buzzer.play(BeepPattern::Problem);
  zassert_equal(pin(), 1, "sounds at once");
  zassert_true(buzzer.busy());

  Edge edges[16];
  size_t nEdges = 0;
  edges[nEdges++] = {0, 1};
  int last = 1;
  for (int64_t at = 10; at <= 900; at += 10) {
    k_sleep(K_TIMEOUT_ABS_MS(t0 + at));
    const int64_t el = k_uptime_get() - t0;
    buzzer.update();
    const bool on = el < 150 || (el >= 250 && el < 400) || (el >= 500 && el < 650);
    zassert_equal(pin(), on ? 1 : 0, "pin at %lld ms", (long long)el);
    zassert_equal(buzzer.busy(), el < 650, "busy at %lld ms", (long long)el);
    if (pin() != last && nEdges < ARRAY_SIZE(edges)) {
      last = pin();
      edges[nEdges++] = {el, last};
    }
  }

  const Edge expected[] = {{0, 1}, {150, 0}, {250, 1}, {400, 0}, {500, 1}, {650, 0}};
  zassert_equal(nEdges, ARRAY_SIZE(expected), "%zu edges", nEdges);
  for (size_t i = 0; i < nEdges; ++i) {
    zassert_equal(edges[i].atMs, expected[i].atMs, "edge %zu at %lld ms", i,
                  (long long)edges[i].atMs);
    zassert_equal(edges[i].level, expected[i].level, "edge %zu", i);
  }
  zassert_equal(pin(), 0, "ends silent");
  zassert_false(buzzer.busy());
}

ZTEST(pocket_buzzer, test_stop_silences_at_once) {
  zp::ZephyrBuzzer buzzer;
  buzzer.begin();
  buzzer.play(BeepPattern::Done);
  zassert_equal(pin(), 1);
  k_msleep(50);
  buzzer.update();
  zassert_equal(pin(), 1);
  zassert_true(buzzer.busy());
  buzzer.stop();
  zassert_equal(pin(), 0, "silent right after stop()");
  zassert_false(buzzer.busy());
  k_msleep(300);
  buzzer.update();
  zassert_equal(pin(), 0, "stays silent");

  // Playable again after a stop.
  buzzer.play(BeepPattern::Short);
  zassert_equal(pin(), 1);
  k_msleep(130);
  buzzer.update();
  zassert_equal(pin(), 0);
  zassert_false(buzzer.busy());
}

ZTEST(pocket_buzzer, test_not_begun_is_silent) {
  zp::ZephyrBuzzer buzzer;  // no begin(): not ready
  buzzer.play(BeepPattern::Problem);
  zassert_equal(pin(), 0);
  zassert_false(buzzer.busy());
}

ZTEST_SUITE(pocket_buzzer, NULL, NULL, buzzerBefore, NULL, NULL);

// --- Panel direct mode -------------------------------------------------------
// The test display keeps two frame buffers like the ESP32-S3 RGB driver.

namespace {
constexpr bool kRgb565x = DT_PROP(DT_CHOSEN(zephyr_display), rgb565x_only);
}  // namespace

ZTEST(pocket_direct, test_frame_buffers_and_present) {
  zp::ZephyrPanel panel;
  void* first = nullptr;
  void* second = nullptr;
  zassert_equal(panel.directCapable(), !kRgb565x);
  const bool ok = panel.frameBuffers(first, second);
  if (kRgb565x) {
    // Byte-swapped panels keep the band path (LVGL draws native RGB565).
    zassert_false(ok);
    zassert_false(panel.direct());
    return;
  }
  zassert_true(ok);
  zassert_true(panel.direct());
  zassert_not_null(first);
  zassert_not_null(second);
  zassert_not_equal(first, second);
  void* const fb0 = test_display_fb(kTestDisplay, 0);
  void* const fb1 = test_display_fb(kTestDisplay, 1);
  zassert_true((first == fb0 && second == fb1) || (first == fb1 && second == fb0));

  // Probe: two no-copy presents (a, then b) prove the driver alternates
  // exactly two buffers; LVGL's first frame goes into the back buffer.
  const test_display_record* rec = test_display_get(kTestDisplay);
  zassert_equal(rec->presents, 2u);
  zassert_equal(rec->copies, 0u);
  zassert_equal(rec->waits, 1u, "the second present waited for the switch");
  zassert_equal(display_get_framebuffer(kTestDisplay), first);

  // Before LVGL draws: wait until the panel has left that buffer, once.
  panel.prepareFrame();
  zassert_equal(rec->waits, 2u);
  panel.prepareFrame();
  zassert_equal(rec->writes, 3u, "no further wait without a new frame");

  // Each present shows the buffer without a copy and makes the other one
  // the back buffer: LVGL's alternation and the driver's stay in step.
  panel.present(first);
  zassert_equal(rec->presents, 3u);
  zassert_equal(rec->copies, 0u);
  zassert_equal(display_get_framebuffer(kTestDisplay), second);
  panel.prepareFrame();
  zassert_equal(rec->waits, 3u);
  panel.present(second);
  zassert_equal(rec->presents, 4u);
  zassert_equal(rec->copies, 0u);
  zassert_equal(display_get_framebuffer(kTestDisplay), first);
  panel.prepareFrame();
  zassert_equal(rec->timeouts, 0u);
}

ZTEST(pocket_direct, test_panel_late_and_out_of_step) {
  zp::ZephyrPanel panel;
  void* first = nullptr;
  void* second = nullptr;
  test_display_set_auto_vsync(kTestDisplay, true);
  if (!panel.frameBuffers(first, second)) {
    ztest_test_skip();  // rgb565x variant: no direct mode
  }
  panel.prepareFrame();
  test_display_reset(kTestDisplay);
  const test_display_record* rec = test_display_get(kTestDisplay);

  // The panel does not switch in time: prepareFrame() gives up but keeps
  // the wait for the next frame.
  panel.present(first);
  test_display_set_auto_vsync(kTestDisplay, false);
  panel.prepareFrame();
  zassert_equal(rec->timeouts, 1u);
  test_display_vsync(kTestDisplay);
  panel.prepareFrame();
  zassert_equal(rec->timeouts, 1u, "switched now");

  // A present the driver refuses (no switch at all) is retried and then
  // dropped; once the panel switches again, the next present is in step.
  panel.present(second);  // in step, pending
  zassert_equal(display_get_framebuffer(kTestDisplay), first);
  test_display_reset(kTestDisplay);
  panel.present(first);  // first is still on the panel: refused
  zassert_true(rec->timeouts >= 5u, "%u timeouts", rec->timeouts);
  zassert_equal(rec->presents, 0u);
  test_display_set_auto_vsync(kTestDisplay, true);
  panel.prepareFrame();
  panel.present(first);
  zassert_equal(display_get_framebuffer(kTestDisplay), second, "back in step");

  // Out of step (LVGL hands over the buffer that is not the driver's back
  // buffer): the frame is copied, then one more no-copy present swaps the
  // alternation back.
  panel.prepareFrame();
  test_display_reset(kTestDisplay);
  panel.present(first);  // the driver's back buffer is `second`
  zassert_equal(rec->copies, 1u);
  zassert_equal(rec->presents, 2u, "copying present + re-sync");
  zassert_equal(display_get_framebuffer(kTestDisplay), second,
                "LVGL draws into `second` next, so must the driver");
}

ZTEST(pocket_direct, test_touch_follows_the_picture) {
  zp::ZephyrPanel panel;
  void* first = nullptr;
  void* second = nullptr;
  test_display_set_auto_vsync(kTestDisplay, true);
  const bool direct = panel.frameBuffers(first, second);
  zp::ZephyrTouch touch(800, 480, &panel);
  touch.setFlipped(true);
  report(0, 0, true);
  const TouchSample s = touch.read();
  // In direct mode the picture cannot rotate, so neither do the touches.
  zassert_equal(s.point.x, direct ? 0 : 799);
  zassert_equal(s.point.y, direct ? 0 : 479);
  report(0, 0, false);
  (void)touch.read();
}

ZTEST(pocket_direct, test_push_draws_into_both_buffers) {
  zp::ZephyrPanel panel;
  void* first = nullptr;
  void* second = nullptr;
  test_display_set_auto_vsync(kTestDisplay, true);
  if (!panel.frameBuffers(first, second)) {
    ztest_test_skip();  // rgb565x variant: no direct mode
  }
  test_display_reset(kTestDisplay);
  ui::Color px[4] = {0x1111, 0x2222, 0x3333, 0x4444};
  panel.push(10, 20, 2, 2, px);
  const test_display_record* rec = test_display_get(kTestDisplay);
  zassert_equal(rec->writes, 0u, "no display_write for an image block");
  void* const fbs[] = {first, second};
  for (void* fb : fbs) {
    const auto* p = static_cast<const ui::Color*>(fb);
    zassert_equal(p[20 * 800 + 10], 0x1111);
    zassert_equal(p[20 * 800 + 11], 0x2222);
    zassert_equal(p[21 * 800 + 10], 0x3333);
    zassert_equal(p[21 * 800 + 11], 0x4444);
  }
  // Out of the screen: dropped
  panel.push(799, 479, 2, 2, px);
  zassert_equal(static_cast<const ui::Color*>(first)[479 * 800 + 799], 0);

  // The 180-degree flip is not available in direct mode: ignored.
  panel.setFlipped(true);
  ui::Color one = 0x5555;
  panel.push(0, 0, 1, 1, &one);
  zassert_equal(static_cast<const ui::Color*>(first)[0], 0x5555);
  zassert_equal(static_cast<const ui::Color*>(second)[0], 0x5555);
}

// Every test starts from the driver's start state and a clean record, so the
// counts do not depend on the order of the tests.
static void direct_before(void*) {
  test_display_reset_frame_buffers(kTestDisplay);
  test_display_reset(kTestDisplay);
}

// LVGL's buffer sync: syncArea() copies a rectangle from the frame on
// screen into the one drawn next (by DMA in the syncdma variant, the DMA
// emulator standing in for the GDMA).
ZTEST(pocket_direct, test_sync_area) {
  zp::ZephyrPanel panel;
  void* first = nullptr;
  void* second = nullptr;
  if (!panel.frameBuffers(first, second)) {
    zassert_false(panel.syncsAreas());
    ztest_test_skip();  // rgb565x variant: no direct mode
  }
  zassert_true(panel.syncsAreas());
  zassert_equal(panel.syncByDma(), IS_ENABLED(CONFIG_POCKET_PANEL_SYNC_DMA));
  const int w = panel.width(), h = panel.height();
  const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
  auto* src = static_cast<uint16_t*>(second);
  auto* dst = static_cast<uint16_t*>(first);
  struct Rect {
    int x, y, w, h;
  };
  // Unaligned edges, whole rows (more than one DMA run), one pixel, the
  // bottom-right corner, a column.
  const Rect rects[] = {{3, 5, 301, 7}, {0, 100, 800, 90}, {17, 0, 1, 1}, {500, 400, 300, 80},
                        {799, 0, 1, 480}};
  for (const Rect& r : rects) {
    for (size_t i = 0; i < n; ++i) {
      src[i] = static_cast<uint16_t>(i * 13 + 1);
      dst[i] = 0xBEEF;
    }
    panel.syncArea(first, r.x, r.y, r.w, r.h);
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        const size_t i = static_cast<size_t>(y) * w + x;
        const bool in = x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
        zassert_equal(dst[i], in ? src[i] : 0xBEEF, "rect %d,%d %dx%d: pixel %d,%d", r.x, r.y,
                      r.w, r.h, x, y);
      }
    }
  }
  zassert_equal(panel.syncByDma(), IS_ENABLED(CONFIG_POCKET_PANEL_SYNC_DMA), "no DMA error");
  // Off the screen, or not a frame buffer: nothing happens.
  dst[0] = 0xBEEF;
  panel.syncArea(first, -1, 0, 4, 4);
  panel.syncArea(first, 798, 0, 4, 4);
  uint16_t other[8] = {};
  panel.syncArea(other, 0, 0, 4, 1);
  zassert_equal(dst[0], 0xBEEF);
  zassert_equal(other[0], 0);
}

ZTEST_SUITE(pocket_direct, NULL, NULL, direct_before, NULL, NULL);

// --- Frame sync row split ----------------------------------------------------

ZTEST(pocket_sync, test_split_row) {
  zp::RowSplit s = zp::splitRow(0x1000 + 10, 200, 64);
  zassert_equal(s.head, 54u);
  zassert_equal(s.mid, 128u);
  zassert_equal(s.tail, 18u);
  s = zp::splitRow(0x1000, 1600, 64);  // a whole row of the 800 px panel
  zassert_equal(s.head, 0u);
  zassert_equal(s.mid, 1600u);
  zassert_equal(s.tail, 0u);
  s = zp::splitRow(0x1001, 100, 64);  // no aligned block inside
  zassert_equal(s.head, 100u);
  zassert_equal(s.mid, 0u);
  zassert_equal(s.tail, 0u);
  s = zp::splitRow(0x1000, 0, 64);
  zassert_equal(s.head + s.mid + s.tail, 0u);
  s = zp::splitRow(0x1010, 112, 64);  // ends on a block boundary
  zassert_equal(s.head, 48u);
  zassert_equal(s.mid, 64u);
  zassert_equal(s.tail, 0u);
}

ZTEST_SUITE(pocket_sync, NULL, NULL, NULL, NULL, NULL);
