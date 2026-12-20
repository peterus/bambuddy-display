#include "core/audio_analysis.h"

#include <math.h>

#include <algorithm>

namespace pocket {
namespace audio {

namespace {

constexpr float kTwoPi = 6.28318530718f;
constexpr float kPi = 3.14159265359f;
constexpr float kMinDb = -140.0f;

constexpr float kEdgeMs = 10.0f;        ///< ignored at both ends of the tone (fades)
constexpr float kClickWindowMs = 3.0f;  ///< nominal click window
constexpr float kClickMergeMs = 10.0f;  ///< flagged windows closer than this are one click
constexpr size_t kMinClickWindows = 8;  ///< fewer: too short for a median
/// Silence capture: the noise floor is the RMS over the bin at f and three
/// bins (spaced kNoiseBinStep bins) on either side - one measurement of a
/// noise bin scatters by +-10 dB, seven are within ~+-3 dB.
constexpr int kNoiseNeighbours = 3;
constexpr float kNoiseBinStep = 2.0f;

float dbToRatio(float db) { return powf(10.0f, db / 20.0f); }

/// Wraps to [-pi, pi).
float wrapPi(float a) { return a - kTwoPi * floorf((a + kPi) / kTwoPi); }

/// Fractional part of `cycles`, as an angle in [-pi, pi).
float cyclesToAngle(float cycles) { return wrapPi(kTwoPi * (cycles - floorf(cycles))); }

size_t edgeSamples(float fs) { return static_cast<size_t>(fs * kEdgeMs / 1000.0f + 0.5f); }

/// Middle part of a capture without its edges (empty if too short).
struct Span {
  const float* x;
  size_t n;
};

Span interior(const float* x, size_t n, float fs) {
  const size_t e = edgeSamples(fs);
  if (x == nullptr || n <= 2 * e) return {x, 0};
  return {x + e, n - 2 * e};
}

/// Narrow-band noise amplitude at `freqHz` in `s`: the larger of the bin at
/// freqHz itself (a hum right there) and the RMS over it and its neighbours.
float noiseFloor(Span s, float fs, float freqHz) {
  if (s.n < 4) return 0.0f;
  const float center = toneAmplitude(s.x, s.n, fs, freqHz);
  float power = center * center;
  int count = 1;
  const float step = kNoiseBinStep * fs / static_cast<float>(s.n);
  for (int k = 1; k <= kNoiseNeighbours; ++k) {
    for (int sign = -1; sign <= 1; sign += 2) {
      const float f = freqHz + static_cast<float>(sign * k) * step;
      if (f <= 0.0f || f >= fs / 2) continue;
      const float a = toneAmplitude(s.x, s.n, fs, f);
      power += a * a;
      ++count;
    }
  }
  return std::max(center, sqrtf(power / static_cast<float>(count)));
}

/// Short-window demodulator: a table of Hann(i) * e^(-j w i).
/// No member initializers: the static instance below must be constant-
/// initialized, or its dynamic initializer keeps it (2 KB of RAM) in every
/// firmware, also those that never analyse anything.
struct WindowDemod {
  size_t len;
  float re[kMaxClickWindowLen];
  float im[kMaxClickWindowLen];

  void init(size_t l, float fs, float freqHz) {
    len = l;
    const float cyclesPerSample = freqHz / fs;
    for (size_t i = 0; i < l; ++i) {
      const float w = 0.5f - 0.5f * cosf(kTwoPi * static_cast<float>(i) / static_cast<float>(l));
      const float a = cyclesToAngle(cyclesPerSample * static_cast<float>(i));
      re[i] = w * cosf(a);
      im[i] = -w * sinf(a);
    }
  }

  /// Peak amplitude (Hann coherent gain L/2 corrected) and phase of the
  /// window starting at x.
  void run(const float* x, float& amp, float& phase) const {
    float sr = 0.0f;
    float si = 0.0f;
    for (size_t i = 0; i < len; ++i) {
      sr += x[i] * re[i];
      si += x[i] * im[i];
    }
    amp = 4.0f * sqrtf(sr * sr + si * si) / static_cast<float>(len);
    phase = atan2f(si, sr);
  }
};

// Static scratch of the click detector (too big for a small thread stack).
WindowDemod gDemod;
float gAmp[kMaxClickWindows];
float gPhase[kMaxClickWindows];
float gScratch[kMaxClickWindows];

float median(float* v, size_t n) {
  std::nth_element(v, v + n / 2, v + n);
  return v[n / 2];
}

/// Phase step from window k - lag to k beyond the nominal `expected`.
float phaseStep(size_t k, size_t lag, float expected) {
  return wrapPi(gPhase[k] - gPhase[k - lag] - expected);
}

struct ClickResult {
  int clicks = -1;
  int checked = 0;
  int total = 0;
  float windowSnrDb = 0.0f;
  ClickEvent events[kMaxClickEvents];
  int eventsStored = 0;
};

/// `offset`: index of tone.x in the caller's buffer, for ClickEvent::sample.
ClickResult detectClicks(Span tone, Span silence, float fs, float freqHz, const AnalysisLimits& lim,
                         size_t offset) {
  ClickResult r;
  // At least 1.5 periods, so the negative-frequency image of the tone lies
  // >= 3 bins away in the Hann sidelobes (< -31 dB of ripple).
  size_t len = static_cast<size_t>(std::max(fs * kClickWindowMs / 1000.0f, 1.5f * fs / freqHz) + 0.5f);
  len = std::min(std::max(len, static_cast<size_t>(16)), kMaxClickWindowLen) & ~static_cast<size_t>(1);
  const size_t hop = len / 2;
  if (tone.n < len) return r;
  const size_t total = (tone.n - len) / hop + 1;
  const size_t windows = std::min(total, kMaxClickWindows);
  r.total = static_cast<int>(total);

  gDemod.init(len, fs, freqHz);
  for (size_t k = 0; k < windows; ++k) gDemod.run(tone.x + k * hop, gAmp[k], gPhase[k]);

  // Per-window noise: RMS amplitude of the same demodulation on silence.
  float noisePower = 0.0f;
  size_t noiseWindows = 0;
  for (size_t s = 0; silence.n >= len && s <= silence.n - len; s += hop) {
    float a, p;
    gDemod.run(silence.x + s, a, p);
    noisePower += a * a;
    ++noiseWindows;
  }
  if (noiseWindows == 0 || windows < kMinClickWindows) return r;
  const float noise = sqrtf(noisePower / static_cast<float>(noiseWindows));

  std::copy(gAmp, gAmp + windows, gScratch);
  const float med = median(gScratch, windows);
  r.windowSnrDb = dbfs(med) - dbfs(noise);
  if (r.windowSnrDb < lim.minWindowSnrDb) return r;

  // Thresholds, widened to clickSigmas of the noise: complex noise of RMS
  // `noise` moves the amplitude by noise / sqrt(2) and the phase of either
  // window by noise / (sqrt(2) * A), so a phase step by up to noise / A.
  const float sigma = noise / med;
  const float k = lim.clickSigmas;
  const float ampHi = med * std::max(dbToRatio(lim.clickAmpDb), 1.0f + k * sigma * 0.70710678f);
  const float ampLo =
      med * std::max(0.0f, std::min(dbToRatio(-lim.clickAmpDb), 1.0f - k * sigma * 0.70710678f));
  const float phaseLimit = std::max(lim.clickPhaseRad, k * sigma);
  const float phaseGate = noise * dbToRatio(lim.minWindowSnrDb);

  // Median phase step over 1 and 3 hops: the tone may be slightly off
  // freqHz, which shows as a constant drift. Lag 3 compares two windows
  // that do not overlap, so a step anywhere between them shows in full.
  constexpr size_t kLags[] = {1, 3};
  float expected[2];
  float drift[2] = {0.0f, 0.0f};
  for (int l = 0; l < 2; ++l) {
    const size_t lag = kLags[l];
    expected[l] = cyclesToAngle(freqHz / fs * static_cast<float>(lag * hop));
    size_t m = 0;
    for (size_t i = lag; i < windows; ++i) {
      if (gAmp[i] >= phaseGate && gAmp[i - lag] >= phaseGate) gScratch[m++] = phaseStep(i, lag, expected[l]);
    }
    if (m > 0) drift[l] = median(gScratch, m);
  }

  const size_t mergeWindows = static_cast<size_t>(fs * kClickMergeMs / 1000.0f / static_cast<float>(hop)) + 1;
  size_t lastFlagged = 0;
  r.clicks = 0;
  for (size_t i = 0; i < windows; ++i) {
    bool flagged = gAmp[i] > ampHi || gAmp[i] < ampLo;
    float phaseDev = 0.0f;
    for (int l = 0; l < 2; ++l) {
      const size_t lag = kLags[l];
      if (i < lag || gAmp[i] < phaseGate || gAmp[i - lag] < phaseGate) continue;
      const float dev = fabsf(wrapPi(phaseStep(i, lag, expected[l]) - drift[l]));
      phaseDev = std::max(phaseDev, dev);
      flagged = flagged || dev > phaseLimit;
    }
    if (!flagged) continue;
    const float ampDb = dbfs(gAmp[i]) - dbfs(med);
    if (r.clicks == 0 || i - lastFlagged > mergeWindows) {
      ++r.clicks;
      if (r.eventsStored < kMaxClickEvents) {
        ClickEvent& e = r.events[r.eventsStored++];
        e.sample = static_cast<uint32_t>(offset + i * hop + len / 2);
        e.windows = 0;
      }
    }
    // Details of the event in progress (if it was stored)
    if (r.eventsStored > 0 && r.clicks == r.eventsStored) {
      ClickEvent& e = r.events[r.eventsStored - 1];
      ++e.windows;
      if (fabsf(ampDb) > fabsf(e.ampDb)) e.ampDb = ampDb;
      e.phaseRad = std::max(e.phaseRad, phaseDev);
    }
    lastFlagged = i;
  }
  r.checked = static_cast<int>(windows);
  return r;
}

}  // namespace

// --- PDM decimator ---------------------------------------------------------

void PdmDecimator::reset(uint32_t decimation, float pdmClockHz, float dcCutoffHz) {
  uint32_t r = 16;
  while (r < 128 && r * 2 <= decimation) r *= 2;
  decimation_ = r;
  const float r2 = static_cast<float>(r) * static_cast<float>(r);
  scale_ = 1.0f / (r2 * r2);
  phase_ = 0;
  for (int i = 0; i < 4; ++i) integ_[i] = comb_[i] = 0;
  dcEnabled_ = dcCutoffHz > 0.0f && pdmClockHz > 0.0f;
  dcPole_ = dcEnabled_ ? expf(-kTwoPi * dcCutoffHz * static_cast<float>(r) / pdmClockHz) : 0.0f;
  dcPrevIn_ = dcPrevOut_ = 0.0f;
  ones_ = bits_ = 0;
}

size_t PdmDecimator::process(const uint32_t* words, size_t count, float* out, size_t maxOut) {
  if (words == nullptr) return 0;
  size_t written = 0;
  uint32_t i0 = integ_[0], i1 = integ_[1], i2 = integ_[2], i3 = integ_[3];
  for (size_t w = 0; w < count; ++w) {
    const uint32_t word = words[w];
    ones_ += static_cast<uint32_t>(__builtin_popcount(word));
    for (int b = 31; b >= 0; --b) {
      // +1 / -1 as two's complement: 1 -> 1, 0 -> 0xFFFFFFFF.
      i0 += ((word >> b) & 1u) * 2u - 1u;
      i1 += i0;
      i2 += i1;
      i3 += i2;
      if (++phase_ < decimation_) continue;
      phase_ = 0;
      uint32_t v = i3;
      for (int c = 0; c < 4; ++c) {
        const uint32_t d = v - comb_[c];
        comb_[c] = v;
        v = d;
      }
      // |CIC output| <= decimation^4 <= 2^28, so the wrapped difference is
      // the exact value.
      float y = static_cast<float>(static_cast<int32_t>(v)) * scale_;
      if (dcEnabled_) {
        const float hp = y - dcPrevIn_ + dcPole_ * dcPrevOut_;
        dcPrevIn_ = y;
        dcPrevOut_ = hp;
        y = hp;
      }
      if (out != nullptr && written < maxOut) out[written++] = y;
    }
  }
  integ_[0] = i0;
  integ_[1] = i1;
  integ_[2] = i2;
  integ_[3] = i3;
  bits_ += static_cast<uint64_t>(count) * 32u;
  return written;
}

float PdmDecimator::onesDensity() const {
  return bits_ == 0 ? 0.5f : static_cast<float>(ones_) / static_cast<float>(bits_);
}

// --- narrow-band measurement -----------------------------------------------

float toneAmplitude(const float* x, size_t n, float fs, float freqHz) {
  if (x == nullptr || n < 4 || !(fs > 0.0f) || !(freqHz >= 0.0f)) return 0.0f;
  // e^(-j w i) and the Hann phase e^(j 2 pi i / n) as rotating phasors,
  // renormalised every block; partial sums per block keep float rounding
  // small over long buffers.
  const float w = cyclesToAngle(freqHz / fs);
  const float rotRe = cosf(w), rotIm = -sinf(w);
  const float hannRe = cosf(kTwoPi / static_cast<float>(n)), hannIm = sinf(kTwoPi / static_cast<float>(n));
  float zRe = 1.0f, zIm = 0.0f;
  float hRe = 1.0f, hIm = 0.0f;
  float sumRe = 0.0f, sumIm = 0.0f;
  constexpr size_t kBlock = 128;
  for (size_t start = 0; start < n; start += kBlock) {
    const size_t end = std::min(n, start + kBlock);
    float blockRe = 0.0f, blockIm = 0.0f;
    for (size_t i = start; i < end; ++i) {
      const float v = x[i] * (0.5f - 0.5f * hRe);
      blockRe += v * zRe;
      blockIm += v * zIm;
      const float zr = zRe * rotRe - zIm * rotIm;
      zIm = zRe * rotIm + zIm * rotRe;
      zRe = zr;
      const float hr = hRe * hannRe - hIm * hannIm;
      hIm = hRe * hannIm + hIm * hannRe;
      hRe = hr;
    }
    sumRe += blockRe;
    sumIm += blockIm;
    const float zn = 1.0f / sqrtf(zRe * zRe + zIm * zIm);
    zRe *= zn;
    zIm *= zn;
    const float hn = 1.0f / sqrtf(hRe * hRe + hIm * hIm);
    hRe *= hn;
    hIm *= hn;
  }
  // Coherent gain of the periodic Hann window: sum w = n / 2.
  return 4.0f * sqrtf(sumRe * sumRe + sumIm * sumIm) / static_cast<float>(n);
}

float dbfs(float amplitude) {
  if (!(amplitude > 1e-7f)) return kMinDb;
  return std::max(kMinDb, 20.0f * log10f(amplitude));
}

// --- tone report -----------------------------------------------------------

ToneReport analyzeTone(const float* tone, size_t n, const float* silence, size_t ns, float fs, float freqHz,
                       const AnalysisLimits& limits) {
  ToneReport r;
  if (tone == nullptr || !(fs > 0.0f) || !(freqHz > 0.0f) || freqHz >= fs / 2) return r;
  const Span t = interior(tone, n, fs);
  const Span s = interior(silence, ns, fs);
  if (t.n < 4) return r;

  // Noise amplitude scales with 1 / sqrt(length): refer the silence
  // measurement to the tone's length. Without silence assume full scale.
  const float noiseScale = s.n >= 4 ? sqrtf(static_cast<float>(s.n) / static_cast<float>(t.n)) : 0.0f;
  auto noiseAt = [&](float f) { return s.n >= 4 ? noiseFloor(s, fs, f) * noiseScale : 1.0f; };

  const float fundamental = toneAmplitude(t.x, t.n, fs, freqHz);
  const float noise = noiseAt(freqHz);
  r.levelDbfs = dbfs(fundamental);
  r.noiseDbfs = dbfs(noise);
  r.snrDb = r.levelDbfs - r.noiseDbfs;
  r.levelReliable = s.n >= 4 && r.snrDb >= limits.minSnrDb;

  // THD: measured harmonics noise-corrected, buried ones at their threshold.
  const float margin = dbToRatio(limits.harmonicMarginDb);
  float harmonicPower = 0.0f;
  for (int h = 2; h <= kMaxHarmonic; ++h) {
    const float f = freqHz * static_cast<float>(h);
    if (f >= fs / 2) break;
    ++r.harmonicsUsed;
    const float a = toneAmplitude(t.x, t.n, fs, f);
    const float floorAmp = noiseAt(f);
    float p;
    if (a >= floorAmp * margin) {
      p = std::max(0.0f, a * a - floorAmp * floorAmp);
      r.harmonicMeasured[h - 2] = true;
    } else {
      p = floorAmp * margin * floorAmp * margin;
      r.thdIsUpperBound = true;
    }
    harmonicPower += p;
    r.harmonicDbc[h - 2] = dbfs(sqrtf(p)) - r.levelDbfs;
  }
  if (r.harmonicsUsed > 0 && fundamental > 0.0f) {
    const float thd = sqrtf(harmonicPower) / fundamental;
    r.thdDb = dbfs(thd);
    r.thdPercent = 100.0f * thd;
  }

  const ClickResult c = detectClicks(t, s, fs, freqHz, limits, static_cast<size_t>(t.x - tone));
  r.windowsChecked = c.checked;
  r.windowsTotal = c.total;
  r.windowSnrDb = c.windowSnrDb;
  r.reliable = r.levelReliable && c.clicks >= 0 && c.checked > 0 &&
               static_cast<float>(c.checked) >= limits.minCoverage * static_cast<float>(c.total);
  r.clicks = r.reliable ? c.clicks : -1;
  if (r.reliable) {
    r.clickEventsStored = c.eventsStored;
    for (int i = 0; i < c.eventsStored; ++i) r.clickEvents[i] = c.events[i];
  }
  return r;
}

}  // namespace audio
}  // namespace pocket
