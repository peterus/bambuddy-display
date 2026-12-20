/*
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * The i2s-buzzer driver against a fake I2S controller that plays in real
 * time (fake_i2s.c): tone frequency, volume, duration, the hold between the
 * tones of a pattern, the fades, the amplifier enable on a running stream
 * and the underrun recovery.
 */

#include <math.h>
#include <stdlib.h>

#include <zephyr/drivers/buzzer.h>
#include <zephyr/drivers/buzzer/i2s_buzzer.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/gpio/gpio_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#include "fake_i2s.h"

#define RATE  16000
/* max-amplitude in app.overlay: the peak at volume 100 % */
#define FULL  16384
/* The raised-cosine fade, 8 ms */
#define RAMP  (RATE / 125)
#define BLOCK CONFIG_BUZZER_I2S_BLOCK_FRAMES
/* enable-delay-ms in app.overlay, in samples */
#define DELAY (40 * RATE / 1000)

static const struct device *const speaker = DEVICE_DT_GET(DT_NODELABEL(speaker));
static const struct gpio_dt_spec amp_enable = GPIO_DT_SPEC_GET(DT_NODELABEL(speaker), enable_gpios);

static int amp_enabled(void)
{
	return gpio_emul_output_get(amp_enable.port, amp_enable.pin);
}

/* Waits until the stream has ended (hold time over) */
static void wait_idle(void)
{
	/* Lets a stream requested just before start (the test thread is cooperative) */
	k_msleep(20);
	for (int i = 0; i < 200 && (fake_i2s.running || amp_enabled() != 0); i++) {
		k_msleep(10);
	}
	zassert_false(fake_i2s.running, "stream still running");
	zassert_equal(amp_enabled(), 0, "amplifier still enabled");
}

static size_t first_sound(void)
{
	size_t i = 0;

	while (i < fake_i2s.captured && fake_i2s.capture[i] == 0) {
		i++;
	}
	return i;
}

/*
 * Samples in tones: the spans from the first to the last non-zero sample of
 * each tone. A tone starts at phase 0, so its zero crossings can be exact 0
 * samples; gaps of up to 4 samples are inside the tone.
 */
static size_t sounding_samples(void)
{
	size_t n = 0;
	size_t last = SIZE_MAX;

	for (size_t i = 0; i < fake_i2s.captured; i++) {
		if (fake_i2s.capture[i] == 0) {
			continue;
		}
		n += (last != SIZE_MAX && i - last <= 4U) ? i - last : 1U;
		last = i;
	}
	return n;
}

static int peak(size_t from, size_t count)
{
	int p = 0;

	for (size_t i = from; i < from + count && i < fake_i2s.captured; i++) {
		p = MAX(p, abs(fake_i2s.capture[i]));
	}
	return p;
}

static int rising_crossings(size_t from, size_t count)
{
	int n = 0;

	for (size_t i = from + 1; i < from + count && i < fake_i2s.captured; i++) {
		n += (fake_i2s.capture[i - 1] < 0 && fake_i2s.capture[i] >= 0) ? 1 : 0;
	}
	return n;
}

static void before(void *fixture)
{
	ARG_UNUSED(fixture);

	zassert_ok(buzzer_stop(speaker));
	wait_idle();
	zassert_ok(buzzer_set_volume(speaker, BUZZER_VOLUME_MAX));
	zassert_ok(buzzer_i2s_set_sample_rate(speaker, RATE));
	buzzer_i2s_reset_stats(speaker);
	fake_i2s_reset();
}

ZTEST(i2s_buzzer, test_ready)
{
	zassert_true(device_is_ready(speaker));
	zassert_equal(amp_enabled(), 0, "amplifier enabled while idle");
}

ZTEST(i2s_buzzer, test_tone_frequency_and_level)
{
	size_t start;

	zassert_ok(buzzer_tone(speaker, 1000, BUZZER_DURATION_FOREVER));
	k_msleep(200);
	zassert_true(fake_i2s.running);
	zassert_equal(amp_enabled(), 1);
	zassert_ok(buzzer_stop(speaker));
	wait_idle();

	/* 100 ms after the fade-in: 100 periods at max-amplitude */
	start = first_sound() + RAMP;
	zassert_true(fake_i2s.captured >= start + RATE / 10, "only %zu samples", fake_i2s.captured);
	zassert_within(rising_crossings(start, RATE / 10), 100, 1);
	zassert_within(peak(start, RATE / 10), FULL, 150);

	zassert_equal(fake_i2s.starts, 1);
	zassert_equal(fake_i2s.drops, 1);
	zassert_equal(fake_i2s.underruns, 0);
	zassert_equal(fake_i2s.unmuted_violations, 0);
}

ZTEST(i2s_buzzer, test_volume_scales_amplitude)
{
	zassert_ok(buzzer_set_volume(speaker, 50));
	zassert_ok(buzzer_tone(speaker, 1000, BUZZER_DURATION_FOREVER));
	k_msleep(100);
	zassert_ok(buzzer_stop(speaker));
	wait_idle();

	/* dB scale, volume-range-db = 40: 50 % is -20 dB */
	zassert_within(peak(first_sound() + RAMP, RATE / 20), FULL / 10, 30);

	fake_i2s_reset();
	zassert_ok(buzzer_set_volume(speaker, 75));
	zassert_ok(buzzer_tone(speaker, 1000, BUZZER_DURATION_FOREVER));
	k_msleep(100);
	zassert_ok(buzzer_stop(speaker));
	wait_idle();
	/* 75 %: -10 dB */
	zassert_within(peak(first_sound() + RAMP, RATE / 20), FULL * 10362 / 32767, 30);

	fake_i2s_reset();
	zassert_ok(buzzer_set_volume(speaker, 1));
	zassert_ok(buzzer_tone(speaker, 1000, BUZZER_DURATION_FOREVER));
	k_msleep(100);
	zassert_ok(buzzer_stop(speaker));
	wait_idle();
	/* 1 %: -39.6 dB, still audible */
	zassert_within(peak(first_sound() + RAMP, RATE / 20), 171, 4);
}

ZTEST(i2s_buzzer, test_amplifier_enabled_on_running_silence)
{
	zassert_ok(buzzer_tone(speaker, 1000, 100));
	wait_idle();

	/* The stream starts silent, the amplifier is enabled at least
	 * CONFIG_BUZZER_I2S_LEAD_MS into it and the tone follows
	 * enable-delay-ms (40, longer than the 3 blocks of silence queued at
	 * the enable, so the driver adds the rest) later.
	 */
	zassert_true(fake_i2s.amp_seen);
	zassert_true(fake_i2s.amp_on_index >= CONFIG_BUZZER_I2S_LEAD_MS * RATE / 1000, "%zu",
		     fake_i2s.amp_on_index);
	zassert_true(first_sound() >= fake_i2s.amp_on_index + DELAY, "%zu / %zu", first_sound(),
		     fake_i2s.amp_on_index);
	/* Not much later: the amplifier comes on within a block after the
	 * lead; the queued silence counts towards enable-delay-ms, so the tone
	 * follows after the queue plus what the delay exceeds BLOCK_COUNT - 1
	 * blocks by (not the queue plus the whole delay).
	 */
	zassert_true(fake_i2s.amp_on_index <=
			     (DIV_ROUND_UP(CONFIG_BUZZER_I2S_LEAD_MS * RATE / 1000, BLOCK) + 1) *
				     BLOCK,
		     "%zu", fake_i2s.amp_on_index);
	zassert_true(first_sound() <=
			     fake_i2s.amp_on_index + CONFIG_BUZZER_I2S_BLOCK_COUNT * BLOCK +
				     (DELAY - (CONFIG_BUZZER_I2S_BLOCK_COUNT - 1) * BLOCK) +
				     BLOCK / 4,
		     "%zu / %zu", first_sound(), fake_i2s.amp_on_index);
	zassert_equal(fake_i2s.unmuted_violations, 0);
	zassert_equal(fake_i2s.underruns, 0);
}

ZTEST(i2s_buzzer, test_volume_zero_fades_out)
{
	size_t end;

	zassert_ok(buzzer_tone(speaker, 1000, BUZZER_DURATION_FOREVER));
	k_msleep(150);
	zassert_ok(buzzer_set_volume(speaker, 0));
	wait_idle();

	/* Cancelled at its level and faded out, not cut mid-waveform */
	end = fake_i2s.captured;
	while (end > 0 && fake_i2s.capture[end - 1] == 0) {
		end--;
	}
	zassert_true(end > RAMP);
	zassert_true(peak(end - RAMP / 8, RAMP / 8) < FULL / 20, "%d",
		     peak(end - RAMP / 8, RAMP / 8));
	zassert_within(peak(end - RAMP / 2 - RATE / 2000, RATE / 1000), FULL / 2, FULL / 8);
}

ZTEST(i2s_buzzer, test_volume_change_slews)
{
	int max_step = 0;
	size_t start;
	size_t end;

	zassert_ok(buzzer_tone(speaker, 1000, BUZZER_DURATION_FOREVER));
	k_msleep(150);
	zassert_ok(buzzer_set_volume(speaker, 50));
	k_msleep(100);
	zassert_ok(buzzer_stop(speaker));
	wait_idle();

	/* No period jumps by much more than its neighbour: the level slews */
	start = first_sound() + RAMP;
	for (size_t i = start + RATE / 1000; i + RATE / 1000 < fake_i2s.captured;
	     i += RATE / 1000) {
		max_step = MAX(max_step,
			       abs(peak(i, RATE / 1000) - peak(i - RATE / 1000, RATE / 1000)));
	}
	/* 16 samples of a full-range slew over 128 samples is 1/8 */
	zassert_true(max_step <= FULL / 6, "%d", max_step);
	/* Settled at 50 % (-20 dB) before the fade-out */
	end = fake_i2s.captured;
	while (end > 0 && fake_i2s.capture[end - 1] == 0) {
		end--;
	}
	zassert_within(peak(end - RAMP - RATE / 50, RATE / 100), FULL / 10, 30);
}

ZTEST(i2s_buzzer, test_fade_is_raised_cosine)
{
	size_t start;

	zassert_ok(buzzer_tone(speaker, 1000, 100));
	wait_idle();

	/* Starts at phase 0: the sample before the first sound is 0 */
	start = first_sound();
	zassert_true(start > 0 && fake_i2s.capture[start - 1] == 0);
	/* Quiet in the first eighth of the fade, full after it */
	zassert_true(peak(start, RAMP / 8) < FULL / 20, "%d", peak(start, RAMP / 8));
	zassert_within(peak(start + RAMP / 2 - RATE / 2000, RATE / 1000), FULL / 2, FULL / 8);
	zassert_within(peak(start + RAMP, RATE / 100), FULL, 150);
	/* And fades out over the same time after the 100 ms */
	zassert_within(peak(start + RATE / 10 + RAMP / 2 - RATE / 2000, RATE / 1000), FULL / 2,
		       FULL / 8);
	zassert_true(peak(start + RATE / 10 + RAMP * 7 / 8, RAMP / 8) < FULL / 20);
}

ZTEST(i2s_buzzer, test_duration)
{
	zassert_ok(buzzer_tone(speaker, 1000, 50));
	wait_idle();

	/* 50 ms plus the fade-out */
	zassert_within(sounding_samples(), RATE / 20 + RAMP, 24, "%zu", sounding_samples());
	zassert_equal(fake_i2s.starts, 1);
	zassert_equal(fake_i2s.drops, 1);
}

ZTEST(i2s_buzzer, test_pattern_gap_keeps_stream)
{
	zassert_ok(buzzer_tone(speaker, 1000, 50));
	/* The first tone starts after the amplifier start-up (about 75 ms here) */
	k_msleep(150);
	zassert_true(fake_i2s.running, "stream ended within the hold time");
	zassert_ok(buzzer_tone(speaker, 1500, 50));
	wait_idle();

	zassert_equal(fake_i2s.starts, 1, "the gap restarted the stream");
	zassert_equal(fake_i2s.drops, 1);
	zassert_within(sounding_samples(), 2 * (RATE / 20 + RAMP), 48, "%zu", sounding_samples());
}

ZTEST(i2s_buzzer, test_stop_holds_then_ends)
{
	zassert_ok(buzzer_tone(speaker, 1000, BUZZER_DURATION_FOREVER));
	k_msleep(50);
	zassert_ok(buzzer_stop(speaker));
	k_msleep(30);
	zassert_true(fake_i2s.running, "no hold after stop");
	zassert_equal(amp_enabled(), 1);
	wait_idle();
	zassert_equal(fake_i2s.drops, 1);
	zassert_equal(fake_i2s.unmuted_violations, 0);
}

ZTEST(i2s_buzzer, test_volume_zero_silences)
{
	zassert_equal(buzzer_set_volume(speaker, BUZZER_VOLUME_MAX + 1), -EINVAL);

	zassert_ok(buzzer_tone(speaker, 1000, BUZZER_DURATION_FOREVER));
	k_msleep(50);
	zassert_ok(buzzer_set_volume(speaker, 0));
	wait_idle();

	/* The tone was cancelled: raising the volume does not bring it back */
	zassert_ok(buzzer_set_volume(speaker, BUZZER_VOLUME_MAX));
	k_msleep(50);
	zassert_false(fake_i2s.running);

	/* At volume 0 a tone does not start the stream */
	zassert_ok(buzzer_set_volume(speaker, 0));
	zassert_ok(buzzer_tone(speaker, 1000, 50));
	k_msleep(50);
	zassert_false(fake_i2s.running);
	zassert_equal(fake_i2s.starts, 1);
}

ZTEST(i2s_buzzer, test_beep_and_clamp)
{
	zassert_ok(buzzer_beep(speaker, 100));
	wait_idle();
	/* beep-frequency = 1000 in app.overlay */
	zassert_within(rising_crossings(first_sound(), RATE / 10), 100, 2);

	fake_i2s_reset();
	zassert_ok(buzzer_tone(speaker, 20000, 100));
	wait_idle();
	/* Clamped to 40 % of the sample rate */
	zassert_within(rising_crossings(first_sound(), RATE / 10), 640, 4);
}

ZTEST(i2s_buzzer, test_rest_is_silence)
{
	zassert_ok(buzzer_tone(speaker, BUZZER_FREQ_REST, 100));
	k_msleep(50);
	zassert_false(fake_i2s.running);
	zassert_equal(fake_i2s.starts, 0);
}

ZTEST(i2s_buzzer, test_underrun_restarts)
{
	size_t before;

	zassert_ok(buzzer_tone(speaker, 1000, BUZZER_DURATION_FOREVER));
	/* While the tone plays, with the amplifier on */
	k_msleep(150);
	zassert_equal(amp_enabled(), 1);
	before = fake_i2s.captured;
	fake_i2s_fail_next_write();
	k_msleep(150);
	zassert_true(fake_i2s.running, "not restarted");
	{
		struct buzzer_i2s_stats st;

		buzzer_i2s_get_stats(speaker, &st);
		zassert_equal(st.underruns, 1);
		zassert_equal(st.restarts, 1);
		zassert_equal(st.errors, 0);
		zassert_true(st.streaming);
	}
	zassert_equal(fake_i2s.prepares, 1);
	zassert_equal(fake_i2s.starts, 2);
	/* The amplifier was off across the restart and on again */
	zassert_equal(fake_i2s.amp_drops, 1);
	zassert_equal(amp_enabled(), 1);
	zassert_ok(buzzer_stop(speaker));
	wait_idle();

	/* Restarted like a new stream: silence with the amplifier off, then a
	 * fade-in, never a jump back to full level.
	 */
	zassert_equal(fake_i2s.unmuted_violations, 0);
	for (size_t i = before; i < fake_i2s.captured; i++) {
		if (fake_i2s.capture[i] == 0 && fake_i2s.capture[i + 1] == 0 &&
		    fake_i2s.capture[i + 2] == 0 && fake_i2s.capture[i + 3] == 0) {
			while (i < fake_i2s.captured && fake_i2s.capture[i] == 0) {
				i++;
			}
			zassert_true(peak(i, RAMP / 8) < FULL / 20, "jump at %zu: %d", i,
				     peak(i, RAMP / 8));
			break;
		}
	}
}

/*
 * Largest deviation of the steady part of a tone from a pure sine, as the
 * residual of the sine recurrence x[n+1] - 2 cos(w) x[n] + x[n-1] (0 for a
 * sine of any phase and amplitude). A phase jump, a dropped or a repeated
 * sample at a block boundary shows up as a residual near the amplitude.
 */
static int sine_residual(size_t from, size_t count, uint32_t freq, uint32_t rate)
{
	double c = 2.0 * cos(2.0 * 3.14159265358979323846 * freq / rate);
	double worst = 0.0;

	for (size_t i = from + 1; i + 1 < from + count && i + 1 < fake_i2s.captured; i++) {
		double r =
			fake_i2s.capture[i + 1] - c * fake_i2s.capture[i] + fake_i2s.capture[i - 1];

		worst = MAX(worst, fabs(r));
	}
	return (int)worst;
}

/*
 * Across many DMA blocks, at frequencies that do not divide the block
 * (1800 and 2400 Hz at 16 kHz with 128-frame blocks) and one that does
 * (3000 Hz, 24 periods a block): the stream is one continuous sine, block
 * boundaries included, and its samples follow the sine closely (the table
 * is interpolated, not truncated to 256 phase steps).
 */
ZTEST(i2s_buzzer, test_phase_continuous_across_blocks)
{
	static const uint32_t freqs[] = {1800, 2400, 3000, 2700};

	for (size_t f = 0; f < ARRAY_SIZE(freqs); f++) {
		size_t start;
		int res;

		fake_i2s_reset();
		zassert_ok(buzzer_tone(speaker, freqs[f], 500));
		wait_idle();

		start = first_sound() + RAMP;
		/* 400 ms: 50 blocks */
		zassert_true(fake_i2s.captured >= start + 2 * RATE / 5, "only %zu samples",
			     fake_i2s.captured);
		res = sine_residual(start, 2 * RATE / 5, freqs[f], RATE);
		/* Truncating the phase to 256 steps gives up to ~FULL / 10 */
		zassert_true(res <= FULL / 500, "%u Hz: residual %d", freqs[f], res);
		zassert_within(peak(start, 2 * RATE / 5), FULL, FULL / 100);
		zassert_equal(fake_i2s.underruns, 0);
	}
}

ZTEST(i2s_buzzer, test_stats)
{
	struct buzzer_i2s_stats st;

	buzzer_i2s_get_stats(speaker, &st);
	zassert_equal(st.streams, 0);
	zassert_equal(st.min_queued, UINT32_MAX);
	zassert_equal(st.sample_rate, RATE);

	zassert_ok(buzzer_tone(speaker, 1000, 200));
	k_msleep(100);
	buzzer_i2s_get_stats(speaker, &st);
	zassert_true(st.streaming);
	wait_idle();

	buzzer_i2s_get_stats(speaker, &st);
	zassert_false(st.streaming);
	zassert_equal(st.streams, 1);
	zassert_equal(st.underruns, 0);
	zassert_equal(st.restarts, 0);
	zassert_equal(st.errors, 0);
	/* The fake played the blocks written, but the queue dropped at the end */
	zassert_true(fake_i2s.captured <= st.blocks * BLOCK &&
			     fake_i2s.captured >=
				     (st.blocks - CONFIG_BUZZER_I2S_BLOCK_COUNT) * BLOCK,
		     "%u blocks, %zu samples", st.blocks, fake_i2s.captured);
	/* The feeder kept the queue full (the fake plays on a timer) */
	zassert_true(st.min_queued >= 1 && st.min_queued < CONFIG_BUZZER_I2S_BLOCK_COUNT, "%u",
		     st.min_queued);

	buzzer_i2s_reset_stats(speaker);
	buzzer_i2s_get_stats(speaker, &st);
	zassert_equal(st.streams, 0);
	zassert_equal(st.blocks, 0);
	zassert_equal(st.min_queued, UINT32_MAX);
	zassert_equal(st.sample_rate, RATE);
}

ZTEST(i2s_buzzer, test_tone_level_is_absolute)
{
	size_t start;

	/* At volume 1 %, -12 dBFS (below max-amplitude) still plays at 1/4 full scale */
	zassert_ok(buzzer_set_volume(speaker, 1));
	zassert_ok(buzzer_i2s_tone_level(speaker, 1000, 100, -120));
	wait_idle();
	start = first_sound() + RAMP;
	zassert_within(peak(start, RATE / 20), 8231, 100, "%d", peak(start, RATE / 20));

	/* 0 dBFS is above max-amplitude (16384 here): capped at it */
	fake_i2s_reset();
	zassert_ok(buzzer_i2s_tone_level(speaker, 1000, 100, 0));
	wait_idle();
	start = first_sound() + RAMP;
	zassert_within(peak(start, RATE / 20), FULL, 30);
	zassert_true(sine_residual(start, RATE / 20, 1000, RATE) <= FULL / 500);

	/* The next plain tone is at the volume again (1 %: -39.6 dB) */
	fake_i2s_reset();
	zassert_ok(buzzer_tone(speaker, 1000, 100));
	wait_idle();
	zassert_within(peak(first_sound() + RAMP, RATE / 20), 171, 4);

	/* Plays at volume 0 */
	fake_i2s_reset();
	zassert_ok(buzzer_set_volume(speaker, 0));
	zassert_ok(buzzer_i2s_tone_level(speaker, 1000, 50, -200));
	wait_idle();
	zassert_within(peak(first_sound() + RAMP, RATE / 40), 3277, 40);

	zassert_equal(buzzer_i2s_tone_level(speaker, 1000, 50, 1), -EINVAL);
	zassert_equal(buzzer_i2s_tone_level(speaker, 1000, 50, BUZZER_I2S_LEVEL_MIN_DB10 - 1),
		      -EINVAL);
}

/* Stopping a quiet absolute-level tone fades it out at its own level, not
 * towards the (louder) volume.
 */
ZTEST(i2s_buzzer, test_tone_level_stop_fades_at_its_level)
{
	size_t start;
	int tone_peak;

	zassert_ok(buzzer_i2s_tone_level(speaker, 1000, BUZZER_DURATION_FOREVER, -400));
	k_msleep(150);
	zassert_ok(buzzer_stop(speaker));
	wait_idle();

	start = first_sound() + RAMP;
	tone_peak = peak(start, RATE / 20);
	zassert_within(tone_peak, 328, 6, "%d", tone_peak);
	zassert_true(peak(start, fake_i2s.captured - start) <= tone_peak + 2, "%d > %d",
		     peak(start, fake_i2s.captured - start), tone_peak);
}

ZTEST(i2s_buzzer, test_sample_rate)
{
	struct buzzer_i2s_stats st;
	size_t start;

	zassert_equal(buzzer_i2s_set_sample_rate(speaker, 7999), -EINVAL);
	zassert_equal(buzzer_i2s_set_sample_rate(speaker, 96001), -EINVAL);

	zassert_ok(buzzer_i2s_set_sample_rate(speaker, 48000));
	buzzer_i2s_get_stats(speaker, &st);
	zassert_equal(st.sample_rate, 48000);

	zassert_ok(buzzer_tone(speaker, 1800, 300));
	k_msleep(100);
	/* Not while a stream runs */
	zassert_equal(buzzer_i2s_set_sample_rate(speaker, 32000), -EBUSY);
	wait_idle();

	/* 1800 Hz at 48 kHz: 180 periods in 100 ms, continuous */
	start = first_sound() + 48000 / 125;
	zassert_true(fake_i2s.captured >= start + 48000 / 5);
	zassert_within(rising_crossings(start, 48000 / 10), 180, 1);
	zassert_true(sine_residual(start, 48000 / 5, 1800, 48000) <= FULL / 500, "%d",
		     sine_residual(start, 48000 / 5, 1800, 48000));
	/* 300 ms plus the fade-out at 48 kHz */
	zassert_within(sounding_samples(), 3 * 48000 / 10 + 48000 / 125, 72, "%zu",
		       sounding_samples());
	zassert_equal(fake_i2s.underruns, 0);
}

ZTEST_SUITE(i2s_buzzer, NULL, NULL, before, NULL, NULL);
