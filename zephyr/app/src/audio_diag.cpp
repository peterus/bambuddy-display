// Speaker diagnostics on the shell (CONFIG_POCKET_AUDIO_DIAG, audio-diag.conf).
// SPDX-License-Identifier: AGPL-3.0-or-later
//
//   pocket tone <hz> <ms> <dBFS> [rate]   one tone at an absolute level
//   pocket tone sweep [dBFS] [rate]       a series of tones, 500..4000 Hz
//   pocket audio rate <hz>                sample rate of the speaker stream
//   pocket audio stats [reset]            stream statistics of the driver
//   pocket audio selftest [dBFS] [rate] [rx bytes]
//                                         speaker -> microphone loopback
//   pocket audio dump <hz> <dBFS> [ms] [rx bytes]
//                                         one recording, printed in base64
//                                         (tools/audio_dump.py makes a WAV)
//
// The tones bypass the volume and the alarm patterns: buzzer_i2s_tone_level()
// on the speaker (alias speaker0). The levels printed are the requested
// ones; the driver caps them at the speaker's max-amplitude (-3 dBFS on
// the CrowPanel). Every tone command prints the driver's
// statistics for it (underruns, the fewest blocks queued ahead, the longest
// block synthesis), so a late feeder thread shows up as numbers.
//
// The self-test records the tones with the board's PDM microphone (alias
// mic0, audio-diag.overlay): an I2S controller in standard RX mode clocks
// it at 2.048 MHz and samples its data; PdmDecimator (core/audio_analysis.h)
// turns the bitstream into 32 kHz PCM. It measures the background first,
// then each test tone narrow-band (level, SNR, THD, clicks), and says
// "unreliable" where the background (a 3D printer next to the device) is
// too loud to judge instead of reporting noise as clicks.

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/buzzer.h>
#include <zephyr/drivers/buzzer/i2s_buzzer.h>
#include <zephyr/drivers/i2s.h>
#include <zephyr/kernel.h>
#include <zephyr/multi_heap/shared_multi_heap.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/base64.h>

#include "core/audio_analysis.h"

#if DT_NODE_HAS_STATUS_OKAY(DT_ALIAS(mic0)) && defined(CONFIG_SOC_SERIES_ESP32S3)
#define POCKET_MIC 1
#include <esp_rom_gpio.h>
#include <soc/gpio_sig_map.h>
#endif

namespace {

using pocket::audio::analyzeTone;
using pocket::audio::ClickEvent;
using pocket::audio::dbfs;
using pocket::audio::PdmDecimator;
using pocket::audio::toneAmplitude;
using pocket::audio::ToneReport;

const struct device* const kSpeaker = DEVICE_DT_GET(DT_ALIAS(speaker0));

constexpr float kDefaultLevelDb = -12.0f;

// --- argument parsing ----------------------------------------------------------

bool parseU32(const char* s, uint32_t lo, uint32_t hi, uint32_t& out) {
  char* end = nullptr;
  const unsigned long v = strtoul(s, &end, 10);
  if (end == s || *end != '\0' || v < lo || v > hi) return false;
  out = static_cast<uint32_t>(v);
  return true;
}

/// Level in dBFS ("-12", "-6.5") to tenths of a dB.
bool parseLevel(const char* s, int16_t& db10) {
  char* end = nullptr;
  const float v = strtof(s, &end);
  if (end == s || *end != '\0' || !(v <= 0.0f) || v < BUZZER_I2S_LEVEL_MIN_DB10 / 10.0f) return false;
  db10 = static_cast<int16_t>(lroundf(v * 10.0f));
  return true;
}

// --- speaker -------------------------------------------------------------------

bool streaming() {
  struct buzzer_i2s_stats st;
  buzzer_i2s_get_stats(kSpeaker, &st);
  return st.streaming;
}

/// Waits until the stream (and its hold time) is over, up to `maxMs`.
bool waitIdle(uint32_t maxMs) {
  for (uint32_t t = 0; t < maxMs; t += 10) {
    if (!streaming()) return true;
    k_msleep(10);
  }
  return !streaming();
}

/// Sets the stream's sample rate, after the stream in progress.
bool setRate(const struct shell* sh, uint32_t rate) {
  if (!waitIdle(3000)) {
    shell_error(sh, "speaker still busy");
    return false;
  }
  const int ret = buzzer_i2s_set_sample_rate(kSpeaker, rate);
  if (ret < 0) {
    shell_error(sh, "sample rate %u Hz refused (%d)", rate, ret);
    return false;
  }
  return true;
}

void printStats(const struct shell* sh, const char* what, const struct buzzer_i2s_stats& st) {
  char queued[12];
  if (st.min_queued == UINT32_MAX) {
    strcpy(queued, "-");
  } else {
    snprintk(queued, sizeof queued, "%u", st.min_queued);
  }
  shell_print(sh,
              "%s: rate %u Hz, streams %u, blocks %u, underruns %u, restarts %u, errors %u, "
              "min queued %s/%u, max fill %u us%s",
              what, st.sample_rate, st.streams, st.blocks, st.underruns, st.restarts, st.errors, queued,
              CONFIG_BUZZER_I2S_BLOCK_COUNT - 1, st.max_fill_us, st.streaming ? ", streaming" : "");
}

/// Plays one tone and waits for it; prints the statistics of its stream.
void playTone(const struct shell* sh, uint32_t hz, uint32_t ms, int16_t db10) {
  buzzer_i2s_reset_stats(kSpeaker);
  const int ret = buzzer_i2s_tone_level(kSpeaker, hz, ms, db10);
  if (ret < 0) {
    shell_error(sh, "tone refused (%d)", ret);
    return;
  }
  k_msleep(ms);
  // The stream start (amplifier lead and enable) and the hold after it
  waitIdle(ms + 2000);
  struct buzzer_i2s_stats st;
  buzzer_i2s_get_stats(kSpeaker, &st);
  char what[48];
  snprintk(what, sizeof what, "tone %u Hz %u ms %s%d.%d dBFS req", hz, ms, db10 < 0 ? "-" : "",
           abs(db10) / 10, abs(db10) % 10);
  printStats(sh, what, st);
}

int cmdTone(const struct shell* sh, size_t argc, char** argv) {
  uint32_t hz = 0;
  uint32_t ms = 0;
  int16_t db10 = 0;
  uint32_t rate = 0;
  if (argc < 4 || !parseU32(argv[1], 20, 20000, hz) || !parseU32(argv[2], 1, 60000, ms) ||
      !parseLevel(argv[3], db10) || (argc > 4 && !parseU32(argv[4], 8000, 96000, rate))) {
    shell_error(
        sh,
        "usage: pocket tone <20..20000 Hz> <1..60000 ms> <-90..0 dBFS, capped at max-amplitude> [rate Hz]");
    return -EINVAL;
  }
  if (rate != 0 && !setRate(sh, rate)) return -EIO;
  playTone(sh, hz, ms, db10);
  return 0;
}

int cmdSweep(const struct shell* sh, size_t argc, char** argv) {
  static const uint16_t kFreqs[] = {500, 700, 1000, 1400, 1800, 2000, 2400, 2700, 3000, 3500, 4000};
  int16_t db10 = static_cast<int16_t>(kDefaultLevelDb * 10);
  uint32_t rate = 0;
  if ((argc > 1 && !parseLevel(argv[1], db10)) || (argc > 2 && !parseU32(argv[2], 8000, 96000, rate))) {
    shell_error(sh, "usage: pocket tone sweep [-90..0 dBFS] [rate Hz]");
    return -EINVAL;
  }
  if (rate != 0 && !setRate(sh, rate)) return -EIO;

  // One stream: 300 ms tones, 100 ms gaps (shorter than the hold).
  buzzer_i2s_reset_stats(kSpeaker);
  for (uint16_t hz : kFreqs) {
    struct buzzer_i2s_stats before;
    buzzer_i2s_get_stats(kSpeaker, &before);
    buzzer_i2s_tone_level(kSpeaker, hz, 300, db10);
    k_msleep(400);
    struct buzzer_i2s_stats st;
    buzzer_i2s_get_stats(kSpeaker, &st);
    shell_print(sh, "sweep %u Hz: underruns %u, restarts %u", hz, st.underruns - before.underruns,
                st.restarts - before.restarts);
  }
  waitIdle(2000);
  struct buzzer_i2s_stats st;
  buzzer_i2s_get_stats(kSpeaker, &st);
  printStats(sh, "sweep", st);
  return 0;
}

int cmdRate(const struct shell* sh, size_t argc, char** argv) {
  uint32_t rate = 0;
  if (argc < 2 || !parseU32(argv[1], 8000, 96000, rate)) {
    shell_error(sh, "usage: pocket audio rate <8000..96000 Hz>");
    return -EINVAL;
  }
  if (!setRate(sh, rate)) return -EIO;
  shell_print(sh, "speaker sample rate %u Hz", rate);
  return 0;
}

int cmdStats(const struct shell* sh, size_t argc, char** argv) {
  struct buzzer_i2s_stats st;
  buzzer_i2s_get_stats(kSpeaker, &st);
  printStats(sh, "speaker", st);
  if (argc > 1 && strcmp(argv[1], "reset") == 0) {
    buzzer_i2s_reset_stats(kSpeaker);
    shell_print(sh, "statistics cleared");
  }
  return 0;
}

// --- microphone ------------------------------------------------------------------

#ifdef POCKET_MIC

const struct device* const kMic = DEVICE_DT_GET(DT_ALIAS(mic0));

// 32-bit stereo frames at 32 kHz: a 2.048 MHz bit clock, the microphone's
// clock. 64 PDM bits per PCM sample.
constexpr uint32_t kMicFrameRate = 32000;
constexpr uint32_t kPdmClock = kMicFrameRate * 2 * 32;
constexpr uint32_t kDecimation = 64;
constexpr float kPcmRate = static_cast<float>(kPdmClock / kDecimation);
// GPIO of the microphone clock (audio-diag.overlay: I2S1_I_BCK_GPIO19, the RX bit clock)
constexpr uint32_t kMicClockPin = 19;

// Up to 4 ms of PDM per block, 16 ms queued: the shell thread empties them
// at a cooperative priority while recording (kRecordPriority). The I2S
// driver restarts its DMA from the interrupt after every block, so a
// smaller block (selftest/dump argument) means more restarts: if the clicks
// grow with them, they are lost bits of the recording, not of the speaker.
constexpr size_t kMicBlockBytes = 1024;
constexpr size_t kMicBlockMinBytes = 256;
constexpr size_t kMicBlocks = 4;
constexpr int kRecordPriority = K_PRIO_COOP(CONFIG_NUM_COOP_PRIORITIES - 1);
K_MEM_SLAB_DEFINE_STATIC(g_micSlab, kMicBlockBytes, kMicBlocks, 4);

// Recording lengths at 32 kHz: 150 ms skipped (the microphone wakes up, the
// filters settle, the tone starts after the amplifier lead and fades in),
// then 400 ms analysed.
constexpr size_t kSkipSamples = 4800;
constexpr size_t kTakeSamples = 12800;
// A test tone outlasts the recording.
constexpr uint32_t kTestToneMs = 700;

constexpr uint16_t kTestFreqs[] = {1000, 1800, 2400, 2700, 3000};

size_t g_micConfigured = 0;               ///< block size the RX is configured for, 0: none
size_t g_micBlockBytes = kMicBlockBytes;  ///< block size of the next recording
bool g_micInvert = false;                 ///< clock half of the last self-test

int configureMic() {
  if (g_micConfigured == g_micBlockBytes) return 0;
  if (!device_is_ready(kMic)) return -ENODEV;
  struct i2s_config cfg = {};
  cfg.word_size = 32;
  cfg.channels = 2;
  cfg.format = I2S_FMT_DATA_FORMAT_I2S;
  cfg.options = I2S_OPT_BIT_CLK_CONTROLLER | I2S_OPT_FRAME_CLK_CONTROLLER;
  cfg.frame_clk_freq = kMicFrameRate;
  cfg.mem_slab = &g_micSlab;
  cfg.block_size = g_micBlockBytes;
  cfg.timeout = 200;
  const int ret = i2s_configure(kMic, I2S_DIR_RX, &cfg);
  g_micConfigured = ret == 0 ? g_micBlockBytes : 0;
  return ret;
}

/// PCM samples per RX block.
size_t blockSamples() { return g_micBlockBytes * 8 / kDecimation; }

/// Statistics of one recording.
struct Capture {
  float density = 0.5f;  ///< PDM ones density
  int error = 0;
  uint32_t blocks = 0;  ///< RX blocks read
  /// Time from the first to the last block read, minus what the blocks in
  /// between hold: bits the controller lost (late DMA restart) add to it.
  int32_t excessUs = 0;
  uint32_t maxIntervalUs = 0;  ///< longest time between two blocks
};

/// Records `skip` + `n` samples and keeps the last `n` in `out`. A PDM
/// microphone drives its data in one half of the clock period only;
/// `invertClock` swaps the half the controller samples in.
Capture record(float* out, size_t n, size_t skip, bool invertClock) {
  Capture c;
  c.error = configureMic();
  if (c.error < 0) return c;
  esp_rom_gpio_connect_out_signal(kMicClockPin, I2S1I_BCK_OUT_IDX, invertClock, false);

  PdmDecimator dec;
  dec.reset(kDecimation, static_cast<float>(kPdmClock));
  float chunk[kMicBlockBytes / 4 * 32 / kDecimation + 1];
  size_t have = 0;
  size_t skipped = 0;

  // Cooperative, above the main loop (LVGL frames of up to ~100 ms) while
  // the blocks come in; it waits in i2s_read() between them.
  const k_tid_t self = k_current_get();
  const int prio = k_thread_priority_get(self);
  k_thread_priority_set(self, kRecordPriority);

  uint32_t first = 0;
  uint32_t last = 0;
  c.error = i2s_trigger(kMic, I2S_DIR_RX, I2S_TRIGGER_START);
  while (c.error == 0 && have < n) {
    void* block = nullptr;
    size_t size = 0;
    c.error = i2s_read(kMic, &block, &size);
    if (c.error < 0) break;
    const uint32_t now = k_cycle_get_32();
    if (c.blocks == 0) {
      first = now;
    } else {
      c.maxIntervalUs = MAX(c.maxIntervalUs, k_cyc_to_us_floor32(now - last));
    }
    last = now;
    ++c.blocks;
    const size_t got = dec.process(static_cast<const uint32_t*>(block), size / 4, chunk, ARRAY_SIZE(chunk));
    k_mem_slab_free(&g_micSlab, block);
    for (size_t i = 0; i < got && have < n; ++i) {
      if (skipped < skip) {
        ++skipped;
      } else {
        out[have++] = chunk[i];
      }
    }
  }
  if (i2s_trigger(kMic, I2S_DIR_RX, I2S_TRIGGER_DROP) < 0) {
    (void)i2s_trigger(kMic, I2S_DIR_RX, I2S_TRIGGER_PREPARE);
  }
  k_thread_priority_set(self, prio);
  c.density = dec.onesDensity();
  if (c.blocks > 1) {
    const uint64_t heldUs = static_cast<uint64_t>(c.blocks - 1) * g_micBlockBytes * 8 * 1000000 / kPdmClock;
    c.excessUs = static_cast<int32_t>(k_cyc_to_us_floor32(last - first)) - static_cast<int32_t>(heldUs);
  }
  return c;
}

float rmsDbfs(const float* x, size_t n) {
  float sum = 0.0f;
  for (size_t i = 0; i < n; ++i) sum += x[i] * x[i];
  return dbfs(sqrtf(sum / static_cast<float>(n)));
}

/// Records while the speaker plays `hz` at `db10` (amplifier on);
/// `db10` at the minimum plays digital silence with the amplifier on.
Capture recordTone(float* out, uint32_t hz, int16_t db10, bool invertClock) {
  buzzer_i2s_tone_level(kSpeaker, hz, kTestToneMs, db10);
  Capture c = record(out, kTakeSamples, kSkipSamples, invertClock);
  // Let the tone end (it outlasts the recording); the next one follows
  // within the hold time, so the stream keeps running.
  k_msleep(kTestToneMs + 100 - (kSkipSamples + kTakeSamples) * 1000 / static_cast<uint32_t>(kPcmRate));
  return c;
}

/// dB with one decimal, for printing (printk has no %f).
struct DbText {
  char s[16];
};

DbText db(float v) {
  DbText t;
  const int x = static_cast<int>(lroundf(CLAMP(v, -999.0f, 999.0f) * 10.0f));
  snprintk(t.s, sizeof t.s, "%s%d.%d", x < 0 ? "-" : "", abs(x) / 10, abs(x) % 10);
  return t;
}

/// RX block size argument: 256, 512 or 1024 bytes.
bool parseBlockBytes(const char* s) {
  uint32_t v = 0;
  if (!parseU32(s, kMicBlockMinBytes, kMicBlockBytes, v) || (v & (v - 1)) != 0) return false;
  g_micBlockBytes = v;
  return true;
}

void printRx(const struct shell* sh, const char* what, const Capture& c) {
  shell_print(sh, "%s: rx %u blocks of %u B, %d us beyond their length, longest gap %u us (block %u us)",
              what, c.blocks, g_micBlockBytes, c.excessUs, c.maxIntervalUs,
              static_cast<unsigned>(static_cast<uint64_t>(g_micBlockBytes) * 8 * 1000000 / kPdmClock));
}

/// Each click: time in the recording and where it falls in the RX block
/// (samples since the block began, of blockSamples()), and its size.
void printClicks(const struct shell* sh, uint32_t hz, const ToneReport& r) {
  for (int k = 0; k < r.clickEventsStored; ++k) {
    const ClickEvent& e = r.clickEvents[k];
    const size_t stream = kSkipSamples + e.sample;
    shell_print(sh,
                "selftest: %u Hz: click at %u.%u ms (rx block +%u/%u), %u windows, amp %s dB, phase %u mrad",
                hz, e.sample * 10 / static_cast<uint32_t>(kPcmRate / 100) / 10,
                e.sample * 10 / static_cast<uint32_t>(kPcmRate / 100) % 10,
                static_cast<unsigned>(stream % blockSamples()), static_cast<unsigned>(blockSamples()),
                e.windows, db(e.ampDb).s, static_cast<unsigned>(lroundf(e.phaseRad * 1000.0f)));
  }
}

int cmdSelftest(const struct shell* sh, size_t argc, char** argv) {
  int16_t db10 = static_cast<int16_t>(kDefaultLevelDb * 10);
  uint32_t rate = 0;
  g_micBlockBytes = kMicBlockBytes;
  if ((argc > 1 && !parseLevel(argv[1], db10)) || (argc > 2 && !parseU32(argv[2], 8000, 96000, rate)) ||
      (argc > 3 && !parseBlockBytes(argv[3]))) {
    shell_error(sh, "usage: pocket audio selftest [-90..0 dBFS] [rate Hz] [rx block 256|512|1024 B]");
    return -EINVAL;
  }
  if (rate != 0 && !setRate(sh, rate)) return -EIO;
  if (!waitIdle(3000)) {
    shell_error(sh, "speaker busy");
    return -EBUSY;
  }

  // silence (amplifier on), amplifier off, polarity check, the test tones
  constexpr size_t kBuffers = 3 + ARRAY_SIZE(kTestFreqs);
  auto* mem = static_cast<float*>(
      shared_multi_heap_aligned_alloc(SMH_REG_ATTR_EXTERNAL, 64, kBuffers * kTakeSamples * sizeof(float)));
  if (mem == nullptr) {
    shell_error(sh, "selftest: no PSRAM for the recordings");
    return -ENOMEM;
  }
  float* silence = mem;
  float* ampOff = mem + kTakeSamples;
  float* check = mem + 2 * kTakeSamples;
  float* tones = mem + 3 * kTakeSamples;

  // 1. Which clock half carries the microphone's data: a 1 kHz tone with
  // either, judged against the silence recorded the same way.
  bool invert = false;
  float bestSnr = -1000.0f;
  for (int pass = 0; pass < 2; ++pass) {
    const bool inv = pass == 1;
    const Capture cs = recordTone(silence, 1000, BUZZER_I2S_LEVEL_MIN_DB10, inv);
    const Capture ct = recordTone(check, 1000, db10, inv);
    if (cs.error < 0 || ct.error < 0) {
      shell_error(sh, "selftest: microphone recording failed (%d)", cs.error < 0 ? cs.error : ct.error);
      shared_multi_heap_free(mem);
      return -EIO;
    }
    const ToneReport r = analyzeTone(check, kTakeSamples, silence, kTakeSamples, kPcmRate, 1000.0f);
    shell_print(sh, "selftest: mic clock %s: 1000 Hz at %s dBFS, snr %s dB, pdm density %u.%03u",
                inv ? "inverted" : "normal", db(r.levelDbfs).s, db(r.snrDb).s,
                static_cast<unsigned>(ct.density),
                static_cast<unsigned>(lroundf(ct.density * 1000.0f)) % 1000);
    if (r.snrDb > bestSnr) {
      bestSnr = r.snrDb;
      invert = inv;
    }
  }
  g_micInvert = invert;
  if (bestSnr < 20.0f) {
    shell_error(sh, "selftest: no test tone in the microphone recording (DIP switch S1/S0 at 00?)");
    shared_multi_heap_free(mem);
    waitIdle(3000);
    return -EIO;
  }

  // 2. The background: amplifier off (no stream), then on with silence.
  waitIdle(3000);
  const Capture co = record(ampOff, kTakeSamples, kSkipSamples, invert);
  const Capture cs = recordTone(silence, 1000, BUZZER_I2S_LEVEL_MIN_DB10, invert);
  if (co.error < 0 || cs.error < 0) {
    shell_error(sh, "selftest: microphone recording failed (%d)", co.error < 0 ? co.error : cs.error);
    shared_multi_heap_free(mem);
    return -EIO;
  }
  shell_print(sh, "selftest: background rms %s dBFS (amplifier off), %s dBFS (on, silent)",
              db(rmsDbfs(ampOff, kTakeSamples)).s, db(rmsDbfs(silence, kTakeSamples)).s);

  // 3. The test tones, in one stream; the statistics per tone.
  uint32_t underruns[ARRAY_SIZE(kTestFreqs)] = {};
  Capture caps[ARRAY_SIZE(kTestFreqs)];
  for (size_t i = 0; i < ARRAY_SIZE(kTestFreqs); ++i) {
    struct buzzer_i2s_stats before;
    struct buzzer_i2s_stats after;
    buzzer_i2s_get_stats(kSpeaker, &before);
    caps[i] = recordTone(tones + i * kTakeSamples, kTestFreqs[i], db10, invert);
    buzzer_i2s_get_stats(kSpeaker, &after);
    underruns[i] = after.underruns - before.underruns;
  }
  waitIdle(3000);

  // 4. Analysis, at the shell's own priority.
  int clean = 0;
  int unreliable = 0;
  int failed = 0;
  for (size_t i = 0; i < ARRAY_SIZE(kTestFreqs); ++i) {
    if (caps[i].error < 0) {
      shell_error(sh, "selftest: %u Hz: recording failed (%d)", kTestFreqs[i], caps[i].error);
      ++failed;
      continue;
    }
    // The background varies (a printer changes speed): judge against the
    // louder of the two silent recordings at this frequency, so its noise is
    // not underestimated and the click thresholds not drawn too tight.
    const float f = static_cast<float>(kTestFreqs[i]);
    const float* ref =
        toneAmplitude(ampOff, kTakeSamples, kPcmRate, f) > toneAmplitude(silence, kTakeSamples, kPcmRate, f)
            ? ampOff
            : silence;
    const ToneReport r = analyzeTone(tones + i * kTakeSamples, kTakeSamples, ref, kTakeSamples, kPcmRate, f);
    const char* verdict;
    if (r.clicks > 0 || underruns[i] > 0) {
      verdict = "CLICKS";
      ++failed;
    } else if (!r.reliable) {
      verdict = "unreliable (background too loud)";
      ++unreliable;
    } else {
      verdict = "clean";
      ++clean;
    }
    shell_print(sh,
                "selftest: %u Hz: level %s dBFS, snr %s dB, thd %s%s dB, clicks %d (%d/%d windows, "
                "%s dB each), underruns %u: %s",
                kTestFreqs[i], db(r.levelDbfs).s, db(r.snrDb).s, r.thdIsUpperBound ? "<" : "", db(r.thdDb).s,
                r.clicks, r.windowsChecked, r.windowsTotal, db(r.windowSnrDb).s, underruns[i], verdict);
    printClicks(sh, kTestFreqs[i], r);
    char what[32];
    snprintk(what, sizeof what, "selftest: %u Hz", kTestFreqs[i]);
    printRx(sh, what, caps[i]);
  }
  shared_multi_heap_free(mem);

  struct buzzer_i2s_stats st;
  buzzer_i2s_get_stats(kSpeaker, &st);
  shell_print(sh, "selftest: %s at %s dBFS (requested), %u Hz: %d clean, %d failed, %d unreliable",
              failed > 0 ? "FAIL" : (unreliable > 0 ? "UNRELIABLE" : "PASS"), db(db10 / 10.0f).s,
              st.sample_rate, clean, failed, unreliable);
  return failed > 0 ? -EIO : 0;
}

/*
 * One recording, printed for analysis on a PC (tools/audio_dump.py):
 *
 *   dump-begin hz=<hz> level=<dB10> pcm-rate=32000 samples=<n> skip=<n>
 *              rx-block=<bytes> clock=<normal|inverted> format=f32le base64
 *   <base64 lines>
 *   dump-end
 *
 * <hz> 0 records the background with the amplifier off. The clock half is
 * the one the last self-test chose (normal before any).
 */
int cmdDump(const struct shell* sh, size_t argc, char** argv) {
  uint32_t hz = 0;
  int16_t db10 = 0;
  uint32_t ms = 400;
  g_micBlockBytes = kMicBlockBytes;
  if (argc < 3 || !parseU32(argv[1], 0, 20000, hz) || !parseLevel(argv[2], db10) ||
      (argc > 3 && !parseU32(argv[3], 10, 1000, ms)) || (argc > 4 && !parseBlockBytes(argv[4]))) {
    shell_error(sh, "usage: pocket audio dump <0|20..20000 Hz> <-90..0 dBFS> [10..1000 ms] [rx block B]");
    return -EINVAL;
  }
  if (!waitIdle(3000)) {
    shell_error(sh, "speaker busy");
    return -EBUSY;
  }
  const size_t n = ms * static_cast<size_t>(kPcmRate) / 1000;
  auto* buf =
      static_cast<float*>(shared_multi_heap_aligned_alloc(SMH_REG_ATTR_EXTERNAL, 64, n * sizeof(float)));
  if (buf == nullptr) {
    shell_error(sh, "dump: no PSRAM for the recording");
    return -ENOMEM;
  }
  if (hz != 0) buzzer_i2s_tone_level(kSpeaker, hz, ms + 300, db10);
  const Capture c = record(buf, n, kSkipSamples, g_micInvert);
  if (c.error < 0) {
    shell_error(sh, "dump: recording failed (%d)", c.error);
    shared_multi_heap_free(buf);
    return -EIO;
  }
  printRx(sh, "dump", c);
  shell_print(
      sh, "dump-begin hz=%u level=%d pcm-rate=%u samples=%u skip=%u rx-block=%u clock=%s format=f32le", hz,
      db10, static_cast<unsigned>(kPcmRate), static_cast<unsigned>(n), static_cast<unsigned>(kSkipSamples),
      static_cast<unsigned>(g_micBlockBytes), g_micInvert ? "inverted" : "normal");
  // 57 bytes per line: 76 base64 characters
  const auto* bytes = reinterpret_cast<const uint8_t*>(buf);
  const size_t len = n * sizeof(float);
  for (size_t off = 0; off < len; off += 57) {
    char line[80];
    size_t olen = 0;
    if (base64_encode(reinterpret_cast<uint8_t*>(line), sizeof line, &olen, bytes + off,
                      MIN(57u, len - off)) != 0) {
      break;
    }
    line[olen] = '\0';
    shell_print(sh, "%s", line);
  }
  shell_print(sh, "dump-end");
  shared_multi_heap_free(buf);
  waitIdle(3000);
  return 0;
}

#else

int cmdSelftest(const struct shell* sh, size_t, char**) {
  shell_error(sh, "no microphone (alias mic0): build with audio-diag.overlay");
  return -ENODEV;
}

int cmdDump(const struct shell* sh, size_t, char**) { return cmdSelftest(sh, 0, nullptr); }

#endif  // POCKET_MIC

SHELL_STATIC_SUBCMD_SET_CREATE(subTone,
                               SHELL_CMD_ARG(sweep, NULL, "[dBFS] [rate]: 500..4000 Hz", cmdSweep, 1, 2),
                               SHELL_SUBCMD_SET_END);

SHELL_STATIC_SUBCMD_SET_CREATE(
    subAudio, SHELL_CMD_ARG(rate, NULL, "<hz>: speaker sample rate", cmdRate, 2, 0),
    SHELL_CMD_ARG(stats, NULL, "[reset]: speaker stream statistics", cmdStats, 1, 1),
    SHELL_CMD_ARG(selftest, NULL, "[dBFS] [rate] [rx B]: speaker -> microphone loopback", cmdSelftest, 1, 3),
    SHELL_CMD_ARG(dump, NULL, "<hz> <dBFS> [ms] [rx B]: one recording in base64", cmdDump, 3, 2),
    SHELL_SUBCMD_SET_END);

SHELL_STATIC_SUBCMD_SET_CREATE(
    subPocket,
    SHELL_CMD_ARG(tone, &subTone, "<hz> <ms> <dBFS> [rate]: one tone at an absolute level", cmdTone, 4, 1),
    SHELL_CMD(audio, &subAudio, "speaker diagnostics", NULL), SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(pocket, &subPocket, "Bambuddy Pocket diagnostics", NULL);

}  // namespace
