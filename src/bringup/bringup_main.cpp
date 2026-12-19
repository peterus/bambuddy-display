// CrowPanel display bring-up (envs crowpanel7_bringup / crowpanel5_bringup,
// docs/crowpanel.md "Bring-up firmware"): the real panel, touch and STC8
// drivers without the app, to check pins, timings and touch on a new board.
//
// On screen:
//   - a 1 px white frame on the outermost pixels with red 8x8 corner marks:
//     all four must be visible and must not wander (porches, drift),
//   - colour bars (white, yellow, cyan, green, magenta, red, blue, black):
//     red / blue swapped or missing bits show here,
//   - 32-step ramps of red, green, blue and grey: banding steps must be even,
//   - the touch readout in the middle band: "X=... Y=..." of the last
//     touch (mapped coordinates), updated while a finger is down,
//   - a white bar sliding through the lower half of the band, double
//     buffered through present(): it must move smoothly without tearing,
//   - a white square wherever the panel is touched.
// At boot, after the picture is up: a buzzer chirp, then the backlight
// steps 100 -> 50 -> 10 -> 100 % (STC8 levels, logged).
// Corner taps (100 x 100 px): top-left cycles the backlight 100/50/10 %,
// top-right beeps (STC8 buzzer), bottom-left clears the touch marks,
// bottom-right toggles the 180 degree flip.
// Serial (115200): every init step, the I2C scan and GT911 info at boot,
// every touch (raw -> mapped), and every 5 s frames per second, the longest
// bounce refill against its budget, heap and PSRAM.
// Every 15 s a Wi-Fi scan (no connection, nothing stored) adds radio and
// PSRAM load, the condition under which these panels are known to drift.

#include <Arduino.h>
#include <WiFi.h>
#include <esp_cpu.h>
#include <esp_heap_caps.h>
#include <sdkconfig.h>
#include <string.h>

#include "platform/esp32/crowpanel/crowpanel_i2c.h"
#include "platform/esp32/crowpanel/crowpanel_pins.h"
#include "platform/esp32/crowpanel/gt911_touch.h"
#include "platform/esp32/crowpanel/rgb_panel.h"
#include "platform/stc8.h"

using namespace pocket;
using namespace pocket::crowpanel;

namespace {

constexpr int W = kWidth;
constexpr int H = kHeight;
constexpr int kBandY = 200;  ///< the middle band: touch readout, then the bar
constexpr int kBandH = 80;
constexpr int kTextH = 40;   ///< readout strip at the top of the band
constexpr int kBarY = kBandY + kTextH;
constexpr int kBarH = kBandH - kTextH;
constexpr int kBarW = 40;
constexpr int kCorner = 100;  ///< corner tap zones

RgbPanel g_panel(boardMcu());
Gt911Touch g_touch;
Stc8Buzzer g_buzzer;
Color* g_fb[2] = {nullptr, nullptr};
int g_back = 0;  ///< buffer index to draw the next frame into
int g_barX = 0;
int g_barStep = 4;
uint8_t g_brightness = 100;
bool g_flipped = false;
bool g_wasPressed = false;
uint32_t g_touches = 0;

constexpr Color rgb(uint8_t r, uint8_t g, uint8_t b) {
  return static_cast<Color>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

void fill(Color* fb, int x, int y, int w, int h, Color c) {
  for (int j = y; j < y + h; ++j) {
    Color* row = fb + static_cast<size_t>(j) * W;
    for (int i = x; i < x + w; ++i) row[i] = c;
  }
}

void drawPattern(Color* fb) {
  fill(fb, 0, 0, W, H, 0);
  const Color bars[] = {rgb(255, 255, 255), rgb(255, 255, 0), rgb(0, 255, 255),
                            rgb(0, 255, 0),     rgb(255, 0, 255), rgb(255, 0, 0),
                            rgb(0, 0, 255),     rgb(0, 0, 0)};
  for (int i = 0; i < 8; ++i) fill(fb, i * W / 8, 0, W / 8, kBandY, bars[i]);
  // Ramps below the band: red, green, blue, grey (32 steps each).
  const int rampY = kBandY + kBandH;
  const int rampH = (H - rampY) / 4;
  for (int s = 0; s < 32; ++s) {
    const uint8_t v = static_cast<uint8_t>(s * 255 / 31);
    const int x = s * W / 32, w = (s + 1) * W / 32 - x;
    fill(fb, x, rampY, w, rampH, rgb(v, 0, 0));
    fill(fb, x, rampY + rampH, w, rampH, rgb(0, v, 0));
    fill(fb, x, rampY + 2 * rampH, w, rampH, rgb(0, 0, v));
    fill(fb, x, rampY + 3 * rampH, w, H - rampY - 3 * rampH, rgb(v, v, v));
  }
  // Frame and corner marks last, on top of everything.
  const Color white = rgb(255, 255, 255), red = rgb(255, 0, 0);
  fill(fb, 0, 0, W, 1, white);
  fill(fb, 0, H - 1, W, 1, white);
  fill(fb, 0, 0, 1, H, white);
  fill(fb, W - 1, 0, 1, H, white);
  fill(fb, 1, 1, 8, 8, red);
  fill(fb, W - 9, 1, 8, 8, red);
  fill(fb, 1, H - 9, 8, 8, red);
  fill(fb, W - 9, H - 9, 8, 8, red);
}

void drawBand(Color* fb) {
  fill(fb, 1, kBarY, W - 2, kBarH, rgb(40, 40, 40));
  fill(fb, 1 + g_barX, kBarY, kBarW, kBarH, rgb(255, 255, 255));
}

// --- Touch readout: a 5x7 font for the few characters it needs, 4x scaled.

constexpr int kGlyphW = 5;
constexpr int kGlyphH = 7;
constexpr int kScale = 4;
constexpr int kAdvance = (kGlyphW + 1) * kScale;

/// Rows of a glyph, bit 4 = leftmost column.
const uint8_t* glyph(char c) {
  static const uint8_t kDigits[10][kGlyphH] = {
      {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},
      {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}, {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},
      {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},
      {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
      {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}};
  static const uint8_t kX[kGlyphH] = {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11};
  static const uint8_t kY[kGlyphH] = {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04};
  static const uint8_t kEq[kGlyphH] = {0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00};
  static const uint8_t kDash[kGlyphH] = {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00};
  if (c >= '0' && c <= '9') return kDigits[c - '0'];
  if (c == 'X') return kX;
  if (c == 'Y') return kY;
  if (c == '=') return kEq;
  if (c == '-') return kDash;
  return nullptr;  // space
}

/// Draws `text` (white on black) into the readout strip of both buffers.
void drawReadout(const char* text) {
  static Color strip[(W - 2) * kTextH];
  for (Color& c : strip) c = 0;
  const int top = (kTextH - kGlyphH * kScale) / 2;
  int x0 = 16;
  for (const char* p = text; *p != '\0' && x0 + kAdvance <= W - 2; ++p, x0 += kAdvance) {
    const uint8_t* g = glyph(*p);
    if (g == nullptr) continue;
    for (int row = 0; row < kGlyphH; ++row) {
      for (int col = 0; col < kGlyphW; ++col) {
        if ((g[row] & (0x10 >> col)) == 0) continue;
        for (int dy = 0; dy < kScale; ++dy) {
          Color* line = strip + (top + row * kScale + dy) * (W - 2) + x0 + col * kScale;
          for (int dx = 0; dx < kScale; ++dx) line[dx] = rgb(255, 255, 255);
        }
      }
    }
  }
  g_panel.push(1, kBandY, W - 2, kTextH, strip);
}

void showTouch(int x, int y) {
  char text[24];
  snprintf(text, sizeof text, "X=%d  Y=%d", x, y);
  drawReadout(text);
}

void resetPicture() {
  for (Color* fb : g_fb) drawPattern(fb);
  drawReadout("X=-  Y=-");
}

void i2cScan() {
  Serial.print("[i2c] devices:");
  for (uint8_t a = 0x08; a < 0x78; ++a) {
    if (i2cProbe(a)) Serial.printf(" 0x%02X", a);
  }
  Serial.println("  (0x30 STC8, 0x51 RTC, 0x5D/0x14 GT911, 0x36 fuel gauge)");
}

void handleTouch() {
  const TouchSample s = g_touch.read();
  if (s.pressed) {
    ++g_touches;
    // Mark into both buffers (push() writes both), clipped by the panel.
    Color mark[9 * 9];
    for (Color& c : mark) c = rgb(255, 255, 255);
    g_panel.push(s.point.x - 4, s.point.y - 4, 9, 9, mark);
    static uint32_t lastLog = 0;
    if (millis() - lastLog >= 50) {
      lastLog = millis();
      Serial.printf("[touch] raw %d,%d -> %d,%d\n", s.rawX, s.rawY, s.point.x, s.point.y);
      showTouch(s.point.x, s.point.y);
    }
  }
  if (s.pressed && !g_wasPressed) {
    const bool left = s.point.x < kCorner, right = s.point.x >= W - kCorner;
    const bool top = s.point.y < kCorner, bottom = s.point.y >= H - kCorner;
    if (top && left) {
      g_brightness = g_brightness == 100 ? 50 : g_brightness == 50 ? 10 : 100;
      g_panel.setBrightness(g_brightness);
      Serial.printf("[stc8] brightness %u %% (command %u)\n", g_brightness,
                    stc8::backlightLevel(g_brightness));
    } else if (top && right) {
      Serial.println("[stc8] beep");
      g_buzzer.play(BeepPattern::Done);
    } else if (bottom && left) {
      Serial.println("[panel] clear");
      resetPicture();
    } else if (bottom && right) {
      g_flipped = !g_flipped;
      g_panel.setFlipped(g_flipped);
      g_touch.setFlipped(g_flipped);
      Serial.printf("[panel] flipped %s\n", g_flipped ? "on" : "off");
    }
  }
  g_wasPressed = s.pressed;
}

}  // namespace

/// Plays a pattern to its end (blocking; boot only).
void beepNow(BeepPattern p) {
  g_buzzer.play(p);
  for (uint32_t t0 = millis(); g_buzzer.busy() && millis() - t0 < 2000;) {
    g_buzzer.update();
    delay(5);
  }
}

namespace {

/// MB/s of `bytes` moved in `cycles` CPU cycles.
unsigned mbps(size_t bytes, uint32_t cycles) {
  const uint32_t us = cycles / (ESP.getCpuFreqMHz() > 0 ? ESP.getCpuFreqMHz() : 240);
  return us > 0 ? static_cast<unsigned>(bytes / us) : 0;
}

/// The same 256 KB PSRAM benchmark as the Zephyr app's perf log
/// (zephyr/app/src/perf.cpp), with the panel running, to compare both.
void benchmarkPsram() {
  constexpr size_t kSize = 256 * 1024;
  constexpr size_t kChunk = 2 * 1024;
  auto* a = static_cast<uint8_t*>(heap_caps_aligned_alloc(64, kSize, MALLOC_CAP_SPIRAM));
  auto* b = static_cast<uint8_t*>(heap_caps_aligned_alloc(64, kSize, MALLOC_CAP_SPIRAM));
  static uint8_t internal[kChunk];
  if (a == nullptr || b == nullptr) {
    Serial.println("[perf] PSRAM benchmark: no memory");
  } else {
    memset(internal, 0x5a, sizeof internal);
    uint32_t t = esp_cpu_get_cycle_count();
    memset(a, 0xa5, kSize);
    const unsigned fill = mbps(kSize, esp_cpu_get_cycle_count() - t);
    t = esp_cpu_get_cycle_count();
    memcpy(b, a, kSize);
    const unsigned copy = mbps(kSize, esp_cpu_get_cycle_count() - t);
    t = esp_cpu_get_cycle_count();
    for (size_t off = 0; off < kSize; off += kChunk) memcpy(a + off, internal, kChunk);
    const unsigned toPsram = mbps(kSize, esp_cpu_get_cycle_count() - t);
    t = esp_cpu_get_cycle_count();
    volatile uint32_t sum = 0;
    for (size_t off = 0; off < kSize; off += 4) sum += *reinterpret_cast<const uint32_t*>(b + off);
    const unsigned read = mbps(kSize, esp_cpu_get_cycle_count() - t);
    Serial.printf("[perf] CPU %lu MHz, dcache %u KB line %u B\n",
                  static_cast<unsigned long>(ESP.getCpuFreqMHz()),
                  static_cast<unsigned>(CONFIG_ESP32S3_DATA_CACHE_SIZE / 1024),
                  static_cast<unsigned>(CONFIG_ESP32S3_DATA_CACHE_LINE_SIZE));
    Serial.printf("[perf] PSRAM %u MHz %s: memset %u, memcpy psram->psram %u, internal->psram %u, "
                  "read %u MB/s\n",
                  static_cast<unsigned>(CONFIG_SPIRAM_SPEED),
#ifdef CONFIG_SPIRAM_MODE_OCT
                  "octal",
#else
                  "quad",
#endif
                  fill, copy, toPsram, read);
  }
  heap_caps_free(a);
  heap_caps_free(b);
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.printf("\n[bringup] %s, PCLK %lu Hz, porches h %u/%u/%u v %u/%u/%u, pclk %s edge\n",
                kBoardName, static_cast<unsigned long>(kRgbPclkHz), kHsyncPulse,
                kHsyncBackPorch, kHsyncFrontPorch, kVsyncPulse, kVsyncBackPorch,
                kVsyncFrontPorch, kPclkActiveNeg ? "falling" : "rising");
  Serial.printf("[init 1/6] PSRAM %u KB (expect 8192), free heap %u KB\n",
                static_cast<unsigned>(ESP.getPsramSize() / 1024),
                static_cast<unsigned>(ESP.getFreeHeap() / 1024));
  Serial.println("[init 2/6] I2C SDA 15 / SCL 16 @ 400 kHz, STC8 0x30 + GT911 0x5D/0x14");
  const bool bus = beginBus();
  Serial.printf("[init 2/6] STC8 + GT911 %s\n", bus ? "ok" : "MISSING (after 3 recoveries)");
  i2cScan();
  Serial.println("[init 3/6] buzzer off (STC8 247), GT911 configuration");
  g_buzzer.begin();
  g_touch.begin();

  Serial.println("[init 4/6] frame buffers in PSRAM, esp_lcd RGB panel with bounce buffers");
  void* a = nullptr;
  void* b = nullptr;
  if (!g_panel.frameBuffers(a, b) || !g_panel.begin()) {
    Serial.println("[init 4/6] panel setup FAILED");
    return;
  }
  g_fb[0] = static_cast<Color*>(a);
  g_fb[1] = static_cast<Color*>(b);
  resetPicture();
  drawBand(g_fb[0]);
  g_panel.present(g_fb[0]);
  g_back = 1;
  Serial.printf("[init 5/6] backlight on (STC8 0, then level %u)\n",
                stc8::backlightLevel(g_brightness));
  g_panel.setBrightness(g_brightness);
  g_panel.setBacklight(true);
  benchmarkPsram();
  Serial.println("[init 6/6] chirp (STC8 246/247), backlight steps 100 -> 50 -> 10 -> 100 %");
  beepNow(BeepPattern::Short);
  for (uint8_t level : {50, 10, 100}) {
    delay(800);
    g_panel.setBrightness(level);
    Serial.printf("[stc8] brightness %u %% (command %u)\n", level, stc8::backlightLevel(level));
  }
  WiFi.mode(WIFI_STA);
  Serial.println("[bringup] running; corner taps: TL brightness, TR beep, BL clear, BR flip");
}

void loop() {
  if (!g_panel.running()) {
    delay(1000);
    return;
  }
  handleTouch();
  g_buzzer.update();

  // Animated band: draw into the hidden buffer, then swap.
  // The bar stays inside the frame (x = 1 .. W - 2).
  constexpr int kBarMaxX = W - 2 - kBarW;
  g_barX += g_barStep;
  if (g_barX <= 0 || g_barX >= kBarMaxX) {
    g_barX = g_barX <= 0 ? 0 : kBarMaxX;
    g_barStep = -g_barStep;
  }
  drawBand(g_fb[g_back]);
  g_panel.present(g_fb[g_back]);
  g_back ^= 1;

  static uint32_t lastStats = 0, lastFrames = 0, lastScan = 0;
  const uint32_t now = millis();
  if (now - lastStats >= 5000) {
    const uint32_t frames = g_panel.frames();
    Serial.printf(
        "[stats] %.1f fps scan-out, bounce refill max %lu us of %lu us, heap %u KB (min %u), "
        "PSRAM free %u KB, touches %lu\n",
                  (frames - lastFrames) * 1000.0f / (now - lastStats),
                  static_cast<unsigned long>(g_panel.takeMaxFillMicros()),
                  static_cast<unsigned long>(RgbPanel::fillBudgetMicros()),
                  static_cast<unsigned>(ESP.getFreeHeap() / 1024),
                  static_cast<unsigned>(ESP.getMinFreeHeap() / 1024),
                  static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                  static_cast<unsigned long>(g_touches));
    lastStats = now;
    lastFrames = frames;
  }
  if (now - lastScan >= 15000) {
    lastScan = now;
    const int n = WiFi.scanComplete();
    if (n >= 0) Serial.printf("[wifi] load scan: %d networks\n", n);
    WiFi.scanDelete();
    WiFi.scanNetworks(true);  // async: keeps the radio busy while drawing
  }
}
