#pragma once
// Audio analysis for the speaker -> microphone loopback self-test.
//
// The device plays a test tone on its speaker and records it with its PDM
// microphone; a second recording without the tone ("silence") measures the
// background. A 3D printer runs next to the device, so the background is
// loud broadband motor and fan noise. Every measurement is therefore
// narrow-band (Hann-windowed complex demodulation at the frequency of
// interest), and every result says whether the signal was strong enough to
// trust it instead of reporting noise as a defect.
//
// Levels are in dBFS of a sine's PEAK amplitude: a full-scale sine
// (amplitude 1.0) is 0 dBFS.
//
// Everything here is allocation-free, float-only (the ESP32-S3 FPU is
// single precision) and uses no exceptions.

#include <stddef.h>
#include <stdint.h>

namespace pocket {
namespace audio {

/// 1-bit PDM bitstream -> float PCM: 4th-order CIC decimator followed by a
/// one-pole DC-blocking high-pass.
///
/// Input: 32-bit words in time order, bit 31 the earliest bit, 1 = +1 and
/// 0 = -1 (an I2S RX in standard mode with 32-bit slots, sampling the PDM
/// data on its BCLK, delivers exactly this). A full-scale PDM stream (all
/// ones) maps to 1.0 before the DC blocker. The CIC needs 4 output samples
/// and the DC blocker a few time constants (8 ms at 20 Hz) to settle, so
/// discard the first ~50 ms of a capture.
class PdmDecimator {
 public:
  PdmDecimator() { reset(); }

  /// Clears all state. `decimation` is clamped to 16..128 and rounded down
  /// to a power of two (64: 2.048 MHz -> 32 kHz). `pdmClockHz` only sets
  /// the DC blocker's coefficient; `dcCutoffHz` <= 0 disables it.
  void reset(uint32_t decimation = 64, float pdmClockHz = 2048000.0f, float dcCutoffHz = 20.0f);

  /// Decimates `count` words and writes the finished samples to `out`.
  /// Returns the number written. Streamable: splitting the input over
  /// several calls gives bit-identical output to one call. `out` should
  /// hold maxSamplesFor(count) samples; samples beyond `maxOut` are
  /// dropped (the stream then has a gap, which analyzeTone reports as a
  /// click).
  size_t process(const uint32_t* words, size_t count, float* out, size_t maxOut);

  /// Exact number of samples the next process() call with `count` words
  /// produces.
  size_t maxSamplesFor(size_t count) const { return (phase_ + count * 32u) / decimation_; }

  /// Fraction of one bits in everything processed since reset(), 0.5 if
  /// nothing yet. Audio keeps it near 0.5; near 0 or 1 means a broken
  /// capture (no microphone, stuck data line).
  float onesDensity() const;

  uint32_t decimation() const { return decimation_; }

 private:
  uint32_t decimation_ = 64;
  uint32_t phase_ = 0;  ///< input bits since the last output sample
  float scale_ = 0.0f;  ///< 1 / decimation^4
  // CIC state: unsigned so the intended wrap-around is defined behaviour.
  uint32_t integ_[4] = {};
  uint32_t comb_[4] = {};
  // DC blocker y[n] = x[n] - x[n-1] + dcPole_ * y[n-1].
  bool dcEnabled_ = true;
  float dcPole_ = 0.0f;
  float dcPrevIn_ = 0.0f;
  float dcPrevOut_ = 0.0f;
  uint64_t ones_ = 0;
  uint64_t bits_ = 0;
};

/// Peak amplitude of the sine at `freqHz` in `x` (n samples at `fs`),
/// measured with a Hann-windowed complex demodulation over the whole
/// buffer and corrected for the window's coherent gain: a sine of
/// amplitude 1.0 returns ~1.0 whatever n and whether n holds whole
/// periods. Noise contributes ~sigma * sqrt(6 / n) (sigma = noise RMS per
/// sample). Returns 0 for n < 4 or invalid arguments.
float toneAmplitude(const float* x, size_t n, float fs, float freqHz);

/// 20 * log10(amplitude), clamped to -140 dB (also for 0 or negative).
float dbfs(float amplitude);

/// Thresholds of analyzeTone(). The click detector works on short (~3 ms)
/// windows, whose noise bandwidth is ~170x wider than that of a 0.5 s
/// measurement: a tone 20 dB above the noise per window is ~43 dB above it
/// narrow-band over 0.5 s.
struct AnalysisLimits {
  /// Narrow-band SNR of the fundamental for levelReliable. Below 20 dB the
  /// level is off by up to ~1 dB and harmonics are buried.
  float minSnrDb = 20.0f;
  /// Median short-window SNR needed to look for clicks at all. At 20 dB the
  /// per-window noise moves the amplitude by ~0.6 dB and the phase by
  /// ~0.07 rad (1 sigma).
  float minWindowSnrDb = 20.0f;
  /// A window whose amplitude deviates from the median by more than this
  /// is a click (3 dB: a dropout over a third of a window, or two
  /// half-windows ~1.6 rad out of phase).
  float clickAmpDb = 3.0f;
  /// A phase step (beyond the median drift) larger than this is a click:
  /// 0.35 rad = 20 degrees, e.g. 1.8 samples skipped at 1 kHz / 32 kHz.
  float clickPhaseRad = 0.35f;
  /// The click thresholds are widened to at least this many standard
  /// deviations of the per-window noise (estimated from the window SNR),
  /// so a tone just above minWindowSnrDb does not produce false clicks:
  /// at 6 sigma ~400 windows give a false click in < 1e-6 of the runs.
  float clickSigmas = 6.0f;
  /// A harmonic only counts as measured if it is this far above its own
  /// narrow-band noise floor; at 10 dB, noise alone exceeds it in 5e-5 of
  /// the cases (Rayleigh).
  float harmonicMarginDb = 10.0f;
  /// Share of the tone's click windows that must have been checked for
  /// `reliable`.
  float minCoverage = 0.9f;
};

/// Harmonics 2..kMaxHarmonic are used for THD.
constexpr int kMaxHarmonic = 5;
/// Click windows per analysis: ~0.75 s of tone at 3 ms / 50 % hop. Longer
/// tones are only checked in their first part (and fail minCoverage).
constexpr size_t kMaxClickWindows = 512;
/// Longest click window in samples (3 ms is 96 at 32 kHz, 144 at 48 kHz).
constexpr size_t kMaxClickWindowLen = 256;
/// Click events ToneReport keeps the details of.
constexpr int kMaxClickEvents = 8;

/// One click: where it is and how large, for telling a defect of the
/// signal from one of the recording (block boundaries, see audio_diag.cpp).
struct ClickEvent {
  uint32_t sample = 0;     ///< index in the tone buffer of the first flagged window's centre
  uint32_t windows = 0;    ///< flagged windows merged into this event
  float ampDb = 0.0f;      ///< largest amplitude deviation from the median, dB
  float phaseRad = 0.0f;   ///< largest phase step beyond the expected one, rad
};

struct ToneReport {
  float levelDbfs = -140.0f;  ///< fundamental
  /// Narrow-band noise at the fundamental from the silence capture,
  /// referred to the tone capture's length (what it adds to levelDbfs).
  float noiseDbfs = 0.0f;
  float snrDb = 0.0f;  ///< levelDbfs - noiseDbfs

  /// THD over harmonics 2..5 below fs/2: 20*log10(sqrt(sum h^2) / A1). A
  /// harmonic within harmonicMarginDb of its own noise floor enters with
  /// that threshold instead, and the THD is then an upper bound.
  float thdDb = -140.0f;
  float thdPercent = 0.0f;
  bool thdIsUpperBound = false;
  int harmonicsUsed = 0;  ///< harmonics below fs/2
  /// Harmonic 2 + i relative to the fundamental (dBc): measured, or the
  /// bound if !harmonicMeasured[i]; -140 if at or above fs/2.
  float harmonicDbc[kMaxHarmonic - 1] = {-140.0f, -140.0f, -140.0f, -140.0f};
  bool harmonicMeasured[kMaxHarmonic - 1] = {};

  /// Discontinuity events (phase steps, dropouts, replayed or skipped
  /// samples) in the tone, flagged windows within 10 ms merged into one.
  /// -1 = unknown (not reliable), never a guess.
  int clicks = -1;
  int windowsChecked = 0;
  int windowsTotal = 0;      ///< click windows the tone has (10 ms edges excluded)
  float windowSnrDb = 0.0f;  ///< median short-window SNR
  /// The first kMaxClickEvents click events (clicks may count more).
  ClickEvent clickEvents[kMaxClickEvents];
  int clickEventsStored = 0;

  bool levelReliable = false;  ///< snrDb >= minSnrDb: level and THD are trustworthy
  /// levelReliable and the click check covered the tone (clicks >= 0).
  bool reliable = false;
};

/// Analyses a recorded test tone at `freqHz` against a recording of the
/// background without it (`silence`, same fs and gain; ideally about as
/// long as the tone). The first and last 10 ms of the tone are ignored
/// (fades). Without a silence capture nothing is reliable.
///
/// Click detection: Hann windows of max(3 ms, 1.5 periods) with 50 % hop
/// are demodulated at freqHz. A window is a click if its amplitude leaves
/// the median by more than clickAmpDb, or if the phase step to the window 1
/// or 3 hops earlier differs from the median step (so a slightly detuned
/// tone is fine) by more than clickPhaseRad; both thresholds are widened
/// to clickSigmas of the noise. Phase is only judged where both windows
/// are minWindowSnrDb above the noise (the RMS of the same demodulation
/// over the silence windows); amplitude everywhere once the median window
/// is - a dropout to zero is a click, not "too quiet to tell".
///
/// Cost: up to 5 demodulation passes over the tone and 35 over the silence
/// (7 noise bins at each frequency) plus every sample twice for the click
/// windows - roughly 0.6 M complex multiply-adds for 0.5 s at 32 kHz.
/// Uses ~8 KB of static scratch: not reentrant.
ToneReport analyzeTone(const float* tone, size_t n, const float* silence, size_t ns, float fs, float freqHz,
                       const AnalysisLimits& limits = AnalysisLimits{});

}  // namespace audio
}  // namespace pocket
