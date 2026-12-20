// Unit tests for src/core/audio_analysis: PDM decimation, narrow-band tone
// measurement and the loopback tone report (level, SNR, THD, clicks), with
// broadband noise standing in for a 3D printer next to the device.

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "core/audio_analysis.h"

using namespace pocket::audio;

void setUp() {}
void tearDown() {}

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr float kFs = 32000.0f;
constexpr size_t kTone = 16000;  // 0.5 s at 32 kHz

/// Deterministic PRNG (xorshift32) with Gaussian samples (Box-Muller).
class Rng {
 public:
  explicit Rng(uint32_t seed) : s_(seed ? seed : 1u) {}
  uint32_t next() {
    s_ ^= s_ << 13;
    s_ ^= s_ >> 17;
    s_ ^= s_ << 5;
    return s_;
  }
  double uniform() { return (static_cast<double>(next()) + 1.0) / 4294967297.0; }
  double gauss() { return sqrt(-2.0 * log(uniform())) * cos(2.0 * kPi * uniform()); }

 private:
  uint32_t s_;
};

/// Short-window length the analysis uses for 1 kHz-ish tones at 32 kHz
/// (3 ms).
constexpr double kClickWindow = 96.0;

/// White-noise sigma for which a sine of amplitude `amp`, demodulated over
/// `len` Hann-windowed samples, is `snrDb` above the noise (the noise
/// amplitude is sigma * sqrt(6 / len)).
double sigmaFor(double amp, double snrDb, double len) {
  return amp / (pow(10.0, snrDb / 20.0) * sqrt(6.0 / len));
}

struct ToneSpec {
  double freq = 1000.0;
  double amp = 0.3;
  double phase = 0.4;
  double h2Dbc = -200.0;  ///< 2nd harmonic
  double h3Dbc = -200.0;  ///< 3rd harmonic
  double fadeMs = 5.0;
};

/// Sine (+ harmonics) with fades of fadeMs at both ends.
void makeTone(float* x, size_t n, const ToneSpec& t) {
  const double a2 = t.amp * pow(10.0, t.h2Dbc / 20.0);
  const double a3 = t.amp * pow(10.0, t.h3Dbc / 20.0);
  const size_t fade = static_cast<size_t>(t.fadeMs * kFs / 1000.0);
  for (size_t i = 0; i < n; ++i) {
    const double ph = 2.0 * kPi * t.freq * static_cast<double>(i) / kFs + t.phase;
    double v = t.amp * sin(ph) + a2 * sin(2.0 * ph + 0.3) + a3 * sin(3.0 * ph + 1.1);
    if (fade > 0) {
      const size_t edge = i < n - 1 - i ? i : n - 1 - i;
      if (edge < fade) v *= static_cast<double>(edge) / static_cast<double>(fade);
    }
    x[i] = static_cast<float>(v);
  }
}

void addNoise(float* x, size_t n, double sigma, uint32_t seed) {
  Rng rng(seed);
  for (size_t i = 0; i < n; ++i) x[i] += static_cast<float>(sigma * rng.gauss());
}

void makeNoise(float* x, size_t n, double sigma, uint32_t seed) {
  memset(x, 0, n * sizeof(float));
  addNoise(x, n, sigma, seed);
}

float gTone[kTone + 512];
float gSilence[kTone];
float gWork[kTone + 512];

/// Overwrites gTone[at, at + len) with the samples `back` earlier (a replayed
/// DMA block).
void replayBlock(size_t at, size_t len, size_t back) {
  for (size_t i = 0; i < len; ++i) gTone[at + i] = gTone[at + i - back];
}

/// Drops `skip` samples at `at` (the rest moves up, the end is padded by
/// generating a longer tone first).
void skipSamples(size_t at, size_t skip) {
  memmove(gTone + at, gTone + at + skip, (kTone - at) * sizeof(float));
}

// --- PDM decimator ------------------------------------------------------------

constexpr double kPdmClock = 2048000.0;
constexpr size_t kPdmWords = 19200;  // 0.3 s
uint32_t gPdm[kPdmWords];
float gPcm[kPdmWords];

/// 2nd-order sigma-delta modulator (Boser-Wooley, 0.5 gains) of a sine
/// (or a constant if freq == 0) into gPdm, bit 31 first.
void makePdm(double freq, double amp, double offset = 0.0) {
  double i1 = 0.0, i2 = 0.0, y = 1.0;
  for (size_t w = 0; w < kPdmWords; ++w) {
    uint32_t word = 0;
    for (int b = 31; b >= 0; --b) {
      const double t = static_cast<double>(w * 32 + (31 - b)) / kPdmClock;
      const double x = offset + amp * sin(2.0 * kPi * freq * t);
      i1 += 0.5 * (x - y);
      i2 += 0.5 * (i1 - y);
      y = i2 >= 0.0 ? 1.0 : -1.0;
      if (y > 0) word |= 1u << b;
    }
    gPdm[w] = word;
  }
}

void checkPdmTone(double freq) {
  makePdm(freq, 0.5);
  PdmDecimator d;
  const size_t n = d.process(gPdm, kPdmWords, gPcm, kPdmWords);
  TEST_ASSERT_EQUAL_UINT32(kPdmWords * 32 / 64, n);
  const size_t settle = 1600;  // 50 ms
  const float* x = gPcm + settle;
  const size_t len = n - settle;
  const float a = toneAmplitude(x, len, kFs, static_cast<float>(freq));
  TEST_ASSERT_FLOAT_WITHIN(1.0f, -6.02f, dbfs(a));
  // The peak is at freq: 20 Hz either side (> 6 bins) is far down.
  TEST_ASSERT_LESS_THAN_FLOAT(a * 0.01f, toneAmplitude(x, len, kFs, static_cast<float>(freq) - 20.0f));
  TEST_ASSERT_LESS_THAN_FLOAT(a * 0.01f, toneAmplitude(x, len, kFs, static_cast<float>(freq) + 20.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.5f, d.onesDensity());
}

void test_pdm_tone_1k() { checkPdmTone(1000.0); }
void test_pdm_tone_2k4() { checkPdmTone(2400.0); }

void test_pdm_chunks_are_bit_identical() {
  makePdm(1000.0, 0.5);
  PdmDecimator whole;
  const size_t n = whole.process(gPdm, kPdmWords, gPcm, kPdmWords);

  static float chunked[kPdmWords];
  PdmDecimator d;
  const size_t sizes[] = {1, 3, 7, 2, 13, 5, 31, 11};
  size_t pos = 0, got = 0, i = 0;
  while (pos < kPdmWords) {
    size_t c = sizes[i++ % 8];
    if (c > kPdmWords - pos) c = kPdmWords - pos;
    const size_t expect = d.maxSamplesFor(c);
    const size_t m = d.process(gPdm + pos, c, chunked + got, kPdmWords - got);
    TEST_ASSERT_EQUAL_UINT32(expect, m);
    got += m;
    pos += c;
  }
  TEST_ASSERT_EQUAL_UINT32(n, got);
  TEST_ASSERT_EQUAL_MEMORY(gPcm, chunked, n * sizeof(float));
}

void test_pdm_full_scale_and_dc_blocker() {
  for (size_t w = 0; w < kPdmWords; ++w) gPdm[w] = 0xFFFFFFFFu;
  PdmDecimator raw;
  raw.reset(64, 2048000.0f, 0.0f);  // no DC blocker
  size_t n = raw.process(gPdm, 1000, gPcm, kPdmWords);
  TEST_ASSERT_EQUAL_FLOAT(1.0f, gPcm[n - 1]);
  TEST_ASSERT_EQUAL_FLOAT(1.0f, raw.onesDensity());

  PdmDecimator blocked;  // DC is removed, the density shows the broken capture
  n = blocked.process(gPdm, kPdmWords, gPcm, kPdmWords);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, gPcm[n - 1]);
  TEST_ASSERT_EQUAL_FLOAT(1.0f, blocked.onesDensity());

  for (size_t w = 0; w < kPdmWords; ++w) gPdm[w] = 0;
  raw.reset(128, 2048000.0f, 0.0f);
  n = raw.process(gPdm, 1000, gPcm, kPdmWords);
  TEST_ASSERT_EQUAL_FLOAT(-1.0f, gPcm[n - 1]);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, raw.onesDensity());
}

void test_pdm_dc_offset_removed() {
  makePdm(1000.0, 0.3, 0.2);
  PdmDecimator d;
  const size_t n = d.process(gPdm, kPdmWords, gPcm, kPdmWords);
  double mean = 0.0;
  for (size_t i = n / 2; i < n; ++i) mean += gPcm[i];
  mean /= static_cast<double>(n - n / 2);
  TEST_ASSERT_FLOAT_WITHIN(0.005f, 0.0f, static_cast<float>(mean));
  TEST_ASSERT_FLOAT_WITHIN(0.02f, 0.6f, d.onesDensity());  // (1 + 0.2) / 2
}

void test_pdm_other_decimation_same_scale() {
  makePdm(1000.0, 0.5);
  PdmDecimator d;
  d.reset(32);
  const size_t n = d.process(gPdm, kPdmWords, gPcm, kPdmWords);
  TEST_ASSERT_EQUAL_UINT32(kPdmWords, n);
  const float a = toneAmplitude(gPcm + 3200, n - 3200, 64000.0f, 1000.0f);
  TEST_ASSERT_FLOAT_WITHIN(1.0f, -6.02f, dbfs(a));
}

void test_pdm_decimation_clamped() {
  PdmDecimator d;
  d.reset(100);
  TEST_ASSERT_EQUAL_UINT32(64, d.decimation());
  d.reset(8);
  TEST_ASSERT_EQUAL_UINT32(16, d.decimation());
  d.reset(4096);
  TEST_ASSERT_EQUAL_UINT32(128, d.decimation());
  TEST_ASSERT_EQUAL_FLOAT(0.5f, d.onesDensity());
  TEST_ASSERT_EQUAL_UINT32(0, d.process(nullptr, 4, gPcm, kPdmWords));
}

// --- toneAmplitude --------------------------------------------------------------

void test_tone_amplitude_accuracy() {
  const double freqs[] = {300.0, 1000.0, 1234.5, 3000.7, 7000.0, 12345.6};
  const size_t lens[] = {1000, 4801, 16000};
  for (double f : freqs) {
    for (size_t n : lens) {
      ToneSpec t;
      t.freq = f;
      t.amp = 0.8;
      t.phase = f / 1000.0;
      t.fadeMs = 0.0;
      makeTone(gTone, n, t);
      const float a = toneAmplitude(gTone, n, kFs, static_cast<float>(f));
      TEST_ASSERT_FLOAT_WITHIN(0.008f, 0.8f, a);
    }
  }
}

void test_tone_amplitude_full_scale_is_one() {
  ToneSpec t;
  t.amp = 1.0;
  t.fadeMs = 0.0;
  makeTone(gTone, kTone, t);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, toneAmplitude(gTone, kTone, kFs, 1000.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, dbfs(toneAmplitude(gTone, kTone, kFs, 1000.0f)));
}

void test_tone_amplitude_rejects_neighbour() {
  const size_t n = 4800;  // 150 ms, bin 6.7 Hz
  ToneSpec a;
  a.amp = 0.5;
  a.fadeMs = 0.0;
  ToneSpec b = a;
  b.freq = 1300.0;
  b.amp = 1.0;
  makeTone(gTone, n, a);
  makeTone(gWork, n, b);
  for (size_t i = 0; i < n; ++i) gTone[i] += gWork[i];
  TEST_ASSERT_FLOAT_WITHIN(0.005f, 0.5f, toneAmplitude(gTone, n, kFs, 1000.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1.0f, toneAmplitude(gTone, n, kFs, 1300.0f));
  // The 1300 Hz tone alone measured at 1000 Hz: far below -60 dB.
  TEST_ASSERT_LESS_THAN_FLOAT(-80.0f, dbfs(toneAmplitude(gWork, n, kFs, 1000.0f)));
}

void test_tone_amplitude_invalid_and_dbfs() {
  TEST_ASSERT_EQUAL_FLOAT(0.0f, toneAmplitude(nullptr, 100, kFs, 1000.0f));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, toneAmplitude(gTone, 3, kFs, 1000.0f));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, toneAmplitude(gTone, 100, 0.0f, 1000.0f));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, dbfs(1.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.01f, -6.02f, dbfs(0.5f));
  TEST_ASSERT_EQUAL_FLOAT(-140.0f, dbfs(0.0f));
  TEST_ASSERT_EQUAL_FLOAT(-140.0f, dbfs(-1.0f));
  TEST_ASSERT_EQUAL_FLOAT(-140.0f, dbfs(1e-12f));
}

// --- analyzeTone ----------------------------------------------------------------

/// Tone + silence with white noise at a short-window SNR of `windowSnrDb`
/// (narrow-band over the 0.5 s tone ~22 dB more).
void makeCapture(const ToneSpec& t, double windowSnrDb, uint32_t seed) {
  const double sigma = sigmaFor(t.amp, windowSnrDb, kClickWindow);
  makeTone(gTone, kTone, t);
  addNoise(gTone, kTone, sigma, seed);
  makeNoise(gSilence, kTone, sigma, seed * 7919u + 1u);
}

ToneReport analyze(const ToneSpec& t) {
  return analyzeTone(gTone, kTone, gSilence, kTone, kFs, static_cast<float>(t.freq));
}

void test_analyze_clean_tone() {
  ToneSpec t;
  makeCapture(t, 30.0, 1);
  const ToneReport r = analyze(t);
  TEST_ASSERT_TRUE(r.reliable);
  TEST_ASSERT_TRUE(r.levelReliable);
  TEST_ASSERT_EQUAL_INT(0, r.clicks);
  TEST_ASSERT_FLOAT_WITHIN(0.2f, dbfs(0.3f), r.levelDbfs);
  TEST_ASSERT_FLOAT_WITHIN(3.0f, 52.0f, r.snrDb);
  TEST_ASSERT_FLOAT_WITHIN(1.5f, 30.0f, r.windowSnrDb);
  TEST_ASSERT_TRUE(r.thdIsUpperBound);
  TEST_ASSERT_LESS_THAN_FLOAT(-30.0f, r.thdDb);  // a bound: 4 x (noise + 10 dB margin)
  TEST_ASSERT_EQUAL_INT(4, r.harmonicsUsed);
  TEST_ASSERT_GREATER_THAN_INT(300, r.windowsTotal);
  TEST_ASSERT_EQUAL_INT(r.windowsTotal, r.windowsChecked);
}

void test_analyze_narrow_band_30db_level_only() {
  // 30 dB narrow-band SNR over 0.5 s is ~7 dB per 3 ms window: the level
  // is trustworthy, clicks cannot be judged.
  ToneSpec t;
  makeCapture(t, 30.0 - 10.0 * log10(15360.0 / kClickWindow), 2);
  const ToneReport r = analyze(t);
  TEST_ASSERT_FLOAT_WITHIN(3.0f, 30.0f, r.snrDb);
  TEST_ASSERT_TRUE(r.levelReliable);
  TEST_ASSERT_FLOAT_WITHIN(0.5f, dbfs(0.3f), r.levelDbfs);
  TEST_ASSERT_FALSE(r.reliable);
  TEST_ASSERT_EQUAL_INT(-1, r.clicks);
  TEST_ASSERT_EQUAL_INT(0, r.windowsChecked);
}

void test_analyze_thd() {
  ToneSpec t;
  t.h2Dbc = -30.0;
  t.h3Dbc = -40.0;
  makeCapture(t, 40.0, 3);
  const ToneReport r = analyze(t);
  TEST_ASSERT_TRUE(r.reliable);
  TEST_ASSERT_EQUAL_INT(0, r.clicks);
  TEST_ASSERT_TRUE(r.harmonicMeasured[0]);
  TEST_ASSERT_TRUE(r.harmonicMeasured[1]);
  TEST_ASSERT_FALSE(r.harmonicMeasured[2]);
  TEST_ASSERT_FLOAT_WITHIN(0.5f, -30.0f, r.harmonicDbc[0]);
  TEST_ASSERT_FLOAT_WITHIN(0.5f, -40.0f, r.harmonicDbc[1]);
  TEST_ASSERT_FLOAT_WITHIN(1.0f, -29.59f, r.thdDb);
  TEST_ASSERT_FLOAT_WITHIN(0.4f, 3.32f, r.thdPercent);
  TEST_ASSERT_TRUE(r.thdIsUpperBound);  // harmonics 4 and 5 are at the noise floor
}

void test_analyze_harmonics_above_nyquist_skipped() {
  ToneSpec t;
  t.freq = 5000.0;
  makeCapture(t, 30.0, 4);
  const ToneReport r = analyze(t);
  TEST_ASSERT_EQUAL_INT(2, r.harmonicsUsed);  // 10 and 15 kHz; 20 and 25 kHz are above fs/2
  TEST_ASSERT_EQUAL_FLOAT(-140.0f, r.harmonicDbc[2]);
  TEST_ASSERT_TRUE(r.reliable);
  TEST_ASSERT_EQUAL_INT(0, r.clicks);
}

/// Discontinuity kinds, each placed at several positions.
enum class Glitch { Skip37, Replay128, Dropout2ms, Replay256At1800 };

ToneReport glitchReport(Glitch g, size_t at, double windowSnrDb, uint32_t seed) {
  ToneSpec t;
  if (g == Glitch::Replay128) t.freq = 1100.0;        // 128 samples = 4.4 periods
  if (g == Glitch::Replay256At1800) t.freq = 1800.0;  // 256 samples = 14.4 periods
  const double sigma = sigmaFor(t.amp, windowSnrDb, kClickWindow);
  makeTone(gTone, kTone + 64, t);
  switch (g) {
    case Glitch::Skip37:
      skipSamples(at, 37);
      break;
    case Glitch::Replay128:
      replayBlock(at, 128, 128);
      break;
    case Glitch::Dropout2ms:
      memset(gTone + at, 0, 64 * sizeof(float));
      break;
    case Glitch::Replay256At1800:
      replayBlock(at, 256, 256);
      break;
  }
  addNoise(gTone, kTone, sigma, seed);
  makeNoise(gSilence, kTone, sigma, seed + 1000u);
  return analyze(t);
}

void checkGlitch(Glitch g) {
  const size_t positions[] = {4000, 5013, 8021, 9999, 12347};
  const double snrs[] = {60.0, 30.0, 24.0};
  uint32_t seed = 10;
  for (double snr : snrs) {
    for (size_t at : positions) {
      const ToneReport r = glitchReport(g, at, snr, seed++);
      char msg[64];
      snprintf(msg, sizeof msg, "at %u, %.0f dB", static_cast<unsigned>(at), snr);
      TEST_ASSERT_TRUE_MESSAGE(r.reliable, msg);
      TEST_ASSERT_EQUAL_INT_MESSAGE(1, r.clicks, msg);
      // The event is reported where the glitch is (within a window or so)
      TEST_ASSERT_EQUAL_INT_MESSAGE(1, r.clickEventsStored, msg);
      TEST_ASSERT_INT_WITHIN_MESSAGE(300, static_cast<int>(at), static_cast<int>(r.clickEvents[0].sample), msg);
      TEST_ASSERT_TRUE_MESSAGE(r.clickEvents[0].windows >= 1, msg);
    }
  }
}

void test_click_phase_skip() { checkGlitch(Glitch::Skip37); }
void test_click_replayed_block() { checkGlitch(Glitch::Replay128); }
void test_click_dropout() { checkGlitch(Glitch::Dropout2ms); }
void test_click_replay_not_phase_aligned_1800() { checkGlitch(Glitch::Replay256At1800); }

void test_click_two_events_counted_separately() {
  ToneSpec t;
  makeTone(gTone, kTone, t);
  memset(gTone + 4000, 0, 64 * sizeof(float));
  memset(gTone + 11000, 0, 64 * sizeof(float));
  addNoise(gTone, kTone, sigmaFor(t.amp, 30.0, kClickWindow), 77);
  makeNoise(gSilence, kTone, sigmaFor(t.amp, 30.0, kClickWindow), 78);
  const ToneReport r = analyze(t);
  TEST_ASSERT_TRUE(r.reliable);
  TEST_ASSERT_EQUAL_INT(2, r.clicks);
  TEST_ASSERT_EQUAL_INT(2, r.clickEventsStored);
  TEST_ASSERT_INT_WITHIN(300, 4000, static_cast<int>(r.clickEvents[0].sample));
  TEST_ASSERT_INT_WITHIN(300, 11000, static_cast<int>(r.clickEvents[1].sample));
  // Dropouts: amplitude dips
  TEST_ASSERT_TRUE(r.clickEvents[0].ampDb < -3.0f);
  TEST_ASSERT_TRUE(r.clickEvents[1].ampDb < -3.0f);
}

void test_detuned_tone_no_click_but_glitch_found() {
  // The tone runs 1.5 Hz above the nominal frequency (clock mismatch):
  // a steady phase drift, not a click.
  ToneSpec t;
  t.freq = 1001.5;
  makeCapture(t, 30.0, 5);
  ToneReport r = analyzeTone(gTone, kTone, gSilence, kTone, kFs, 1000.0f);
  TEST_ASSERT_TRUE(r.reliable);
  TEST_ASSERT_EQUAL_INT(0, r.clicks);

  skipSamples(7000, 37);
  r = analyzeTone(gTone, kTone, gSilence, kTone, kFs, 1000.0f);
  TEST_ASSERT_TRUE(r.reliable);
  TEST_ASSERT_EQUAL_INT(1, r.clicks);
}

void test_analyze_low_snr_unreliable() {
  ToneSpec t;
  makeCapture(t, 15.0 - 10.0 * log10(15360.0 / kClickWindow), 6);  // 15 dB narrow-band
  const ToneReport r = analyze(t);
  TEST_ASSERT_LESS_THAN_FLOAT(20.0f, r.snrDb);
  TEST_ASSERT_FALSE(r.levelReliable);
  TEST_ASSERT_FALSE(r.reliable);
  TEST_ASSERT_EQUAL_INT(-1, r.clicks);
}

void test_analyze_no_tone_unreliable() {
  makeNoise(gTone, kTone, 0.05, 8);
  makeNoise(gSilence, kTone, 0.05, 9);
  const ToneReport r = analyzeTone(gTone, kTone, gSilence, kTone, kFs, 1000.0f);
  TEST_ASSERT_FALSE(r.reliable);
  TEST_ASSERT_EQUAL_INT(-1, r.clicks);
}

void test_analyze_without_silence_unreliable() {
  ToneSpec t;
  makeCapture(t, 40.0, 10);
  const ToneReport r = analyzeTone(gTone, kTone, nullptr, 0, kFs, 1000.0f);
  TEST_ASSERT_FALSE(r.levelReliable);
  TEST_ASSERT_FALSE(r.reliable);
  TEST_ASSERT_EQUAL_INT(-1, r.clicks);
  TEST_ASSERT_FLOAT_WITHIN(0.2f, dbfs(0.3f), r.levelDbfs);
}

void test_analyze_invalid_arguments() {
  TEST_ASSERT_EQUAL_INT(-1, analyzeTone(nullptr, kTone, gSilence, kTone, kFs, 1000.0f).clicks);
  TEST_ASSERT_FALSE(analyzeTone(gTone, 100, gSilence, kTone, kFs, 1000.0f).reliable);
  TEST_ASSERT_FALSE(analyzeTone(gTone, kTone, gSilence, kTone, kFs, 16000.0f).reliable);
  TEST_ASSERT_FALSE(analyzeTone(gTone, kTone, gSilence, kTone, kFs, 0.0f).reliable);
}

/// Printer-noise robustness: clean tones in strong broadband noise, many
/// seeds, at SNRs around the decision thresholds. A click count, when
/// given, is always 0; too much noise gives -1, never a guess.
void test_no_false_clicks_in_broadband_noise() {
  // Short-window SNRs around minWindowSnrDb, and 25 dB narrow-band.
  const double windowSnrs[] = {18.0, 20.5, 22.0, 26.0, 25.0 - 10.0 * log10(15360.0 / kClickWindow)};
  int reliableRuns = 0;
  for (double snr : windowSnrs) {
    for (uint32_t seed = 1; seed <= 50; ++seed) {
      ToneSpec t;
      t.freq = 900.0 + 7.0 * seed;
      t.phase = 0.1 * seed;
      makeCapture(t, snr, 1000u + seed);
      const ToneReport r = analyze(t);
      char msg[64];
      snprintf(msg, sizeof msg, "seed %u, %.1f dB", static_cast<unsigned>(seed), snr);
      if (r.reliable) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, r.clicks, msg);
        ++reliableRuns;
      } else {
        TEST_ASSERT_EQUAL_INT_MESSAGE(-1, r.clicks, msg);
      }
    }
  }
  // Above the gate the tone is judged (not just declared unreliable).
  TEST_ASSERT_GREATER_OR_EQUAL_INT(100, reliableRuns);
}

/// Rumble: white noise through two one-pole low-passes (~100 Hz), scaled to
/// an RMS of `rms`.
void makeRumble(float* x, size_t n, double rms, Rng& rng, bool add) {
  constexpr double kA = 0.02;
  constexpr double kRms = 0.0711;  // RMS of the filter output for unit input
  double s1 = 0.0, s2 = 0.0;
  for (size_t i = 0; i < n; ++i) {
    s1 += kA * (rng.gauss() - s1);
    s2 += kA * (s1 - s2);
    const float v = static_cast<float>(rms / kRms * s2);
    x[i] = add ? x[i] + v : v;
  }
}

/// Coloured (printer-like rumble) noise ~19 dB louder than the tone
/// broadband, but ~25 dB below it in the 3 ms window around 2 kHz.
void test_no_false_clicks_in_loud_coloured_noise() {
  for (uint32_t seed = 1; seed <= 20; ++seed) {
    ToneSpec t;
    t.amp = 0.05;
    t.freq = 2000.0;
    makeTone(gTone, kTone, t);
    Rng rng(seed);
    makeRumble(gTone, kTone, 0.3, rng, true);
    makeRumble(gSilence, kTone, 0.3, rng, false);
    const ToneReport r = analyze(t);
    char msg[64];
    snprintf(msg, sizeof msg, "seed %u, window SNR %.1f dB", static_cast<unsigned>(seed), r.windowSnrDb);
    TEST_ASSERT_TRUE_MESSAGE(r.reliable, msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, r.clicks, msg);
  }
}

}  // namespace

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_pdm_tone_1k);
  RUN_TEST(test_pdm_tone_2k4);
  RUN_TEST(test_pdm_chunks_are_bit_identical);
  RUN_TEST(test_pdm_full_scale_and_dc_blocker);
  RUN_TEST(test_pdm_dc_offset_removed);
  RUN_TEST(test_pdm_other_decimation_same_scale);
  RUN_TEST(test_pdm_decimation_clamped);
  RUN_TEST(test_tone_amplitude_accuracy);
  RUN_TEST(test_tone_amplitude_full_scale_is_one);
  RUN_TEST(test_tone_amplitude_rejects_neighbour);
  RUN_TEST(test_tone_amplitude_invalid_and_dbfs);
  RUN_TEST(test_analyze_clean_tone);
  RUN_TEST(test_analyze_narrow_band_30db_level_only);
  RUN_TEST(test_analyze_thd);
  RUN_TEST(test_analyze_harmonics_above_nyquist_skipped);
  RUN_TEST(test_click_phase_skip);
  RUN_TEST(test_click_replayed_block);
  RUN_TEST(test_click_dropout);
  RUN_TEST(test_click_replay_not_phase_aligned_1800);
  RUN_TEST(test_click_two_events_counted_separately);
  RUN_TEST(test_detuned_tone_no_click_but_glitch_found);
  RUN_TEST(test_analyze_low_snr_unreliable);
  RUN_TEST(test_analyze_no_tone_unreliable);
  RUN_TEST(test_analyze_without_silence_unreliable);
  RUN_TEST(test_analyze_invalid_arguments);
  RUN_TEST(test_no_false_clicks_in_broadband_noise);
  RUN_TEST(test_no_false_clicks_in_loud_coloured_noise);
  return UNITY_END();
}
