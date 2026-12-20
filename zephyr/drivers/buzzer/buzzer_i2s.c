/*
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT i2s_buzzer

#include <zephyr/drivers/buzzer.h>
#include <zephyr/drivers/buzzer/i2s_buzzer.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2s.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(buzzer_i2s, CONFIG_BUZZER_LOG_LEVEL);

/* 16-bit stereo frames: the same sample on both channels */
#define BUZZER_I2S_CHANNELS 2
#define BUZZER_I2S_BLOCK_BYTES                                                                     \
	(CONFIG_BUZZER_I2S_BLOCK_FRAMES * BUZZER_I2S_CHANNELS * sizeof(int16_t))

/* Blocks written before the stream is started */
#define BUZZER_I2S_PREFILL MIN(2, CONFIG_BUZZER_I2S_BLOCK_COUNT)

/* Raised-cosine fade in and out over this time, so tone edges do not click */
#define BUZZER_I2S_RAMP_US 8000U

#define BUZZER_I2S_Q15_ONE 32767
#define BUZZER_I2S_FOREVER UINT32_MAX

/* Sample rates buzzer_i2s_set_sample_rate() takes */
#define BUZZER_I2S_RATE_MIN 8000U
#define BUZZER_I2S_RATE_MAX 96000U

/* req_amplitude of a tone at the volume */
#define BUZZER_I2S_AMPLITUDE_VOLUME (-1)

/* 10^(-k/20) in Q15 for k = 0..19 dB; each further 20 dB divide by 10 */
static const uint16_t buzzer_i2s_db_q15[20] = {
	32767, 29204, 26028, 23197, 20675, 18426, 16422, 14636, 13045, 11626,
	10362, 9235,  8231,  7336,  6538,  5827,  5193,  4628,  4125,  3677,
};

/* sin(i * pi / 128) * 32767 for i = 0..64: the first quarter of a period */
static const int16_t buzzer_i2s_quarter_sine[65] = {
	0,     804,   1608,  2410,  3212,  4011,  4808,  5602,  6393,  7179,  7962,  8739,  9512,
	10278, 11039, 11793, 12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530, 18204, 18868,
	19519, 20159, 20787, 21403, 22005, 22594, 23170, 23731, 24279, 24811, 25329, 25832, 26319,
	26790, 27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956, 30273, 30571, 30852, 31113,
	31356, 31580, 31785, 31971, 32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757, 32767,
};

struct buzzer_i2s_config {
	const struct device *i2s;
	struct gpio_dt_spec enable;
	struct k_mem_slab *slab;
	k_thread_stack_t *stack;
	size_t stack_size;
	uint32_t sample_rate;
	uint32_t beep_freq;
	uint16_t enable_delay_ms;
	uint16_t max_amplitude;
	uint8_t volume_range_db;
};

struct buzzer_i2s_data {
	struct k_spinlock lock;
	struct k_sem wake;
	struct k_thread thread;
	/* Held by the feeder thread while a stream runs, and by a rate change */
	struct k_mutex stream_mutex;

	/* Request of the API calls, under lock */
	uint32_t req_freq;
	uint32_t req_duration_ms;
	uint32_t req_seq;
	/* Peak of the requested tone, or BUZZER_I2S_AMPLITUDE_VOLUME */
	int32_t req_amplitude;
	uint8_t volume;

	/* Statistics, under lock */
	struct buzzer_i2s_stats stats;

	/* Stream format, changed under stream_mutex only */
	uint32_t sample_rate;

	/* Synthesizer, feeder thread only */
	uint32_t seen_seq;
	uint32_t phase;
	uint32_t phase_inc;
	uint32_t samples_left;
	uint32_t silent_samples;
	/* Tones wait while this many more samples are silent (amplifier start) */
	uint32_t mute_samples;
	uint32_t ramp_pos;
	uint32_t ramp_len;
	/* Level the tone plays at, following the volume within a fade time */
	int32_t level;
	uint32_t hold_samples;
	/* The queue was full once in this stream (see stats.min_queued) */
	bool primed;
};

/* The full-scale sine at idx * 2 pi / 256, idx taken modulo 256 */
static int32_t buzzer_i2s_sine_step(uint32_t idx)
{
	uint32_t i = idx & 63U;

	switch ((idx >> 6) & 3U) {
	case 0:
		return buzzer_i2s_quarter_sine[i];
	case 1:
		return buzzer_i2s_quarter_sine[64U - i];
	case 2:
		return -buzzer_i2s_quarter_sine[i];
	default:
		return -buzzer_i2s_quarter_sine[64U - i];
	}
}

/*
 * One sample of the full-scale sine at the phase (a full period is 2^32),
 * interpolated between the 256 steps of the table. Truncated to the steps,
 * every frequency whose phase does not fall on them (1800 Hz at 16 kHz, but
 * not 3000 Hz) carries spurs at -48 dBc; interpolated they are below -90 dBc.
 */
static int16_t buzzer_i2s_sine(uint32_t phase)
{
	uint32_t idx = phase >> 24;
	int32_t frac = (int32_t)((phase >> 8) & 0xFFFFU);
	int32_t a = buzzer_i2s_sine_step(idx);
	int32_t b = buzzer_i2s_sine_step(idx + 1U);

	/* |b - a| <= 804, so the product fits */
	return (int16_t)(a + (((b - a) * frac) >> 16));
}

/* 10^(-tenths/200) in Q15: the gain of an attenuation in tenths of a dB */
static uint32_t buzzer_i2s_attenuation(uint32_t tenths)
{
	uint32_t db = tenths / 10U;
	uint32_t frac = tenths % 10U;
	uint32_t g[2];

	for (int i = 0; i < 2; i++) {
		uint32_t d = db + (uint32_t)i;

		g[i] = buzzer_i2s_db_q15[d % 20U];
		for (uint32_t k = d / 20U; k > 0U; k--) {
			g[i] /= 10U;
		}
	}

	return g[0] - (g[0] - g[1]) * frac / 10U;
}

/*
 * Volume on a dB scale: 100 % is max-amplitude, every percent below takes
 * volume-range-db / 100 dB off, so 1 % is volume-range-db quieter.
 */
static int32_t buzzer_i2s_amplitude(const struct buzzer_i2s_config *cfg, uint8_t percent)
{
	if (percent == 0U) {
		return 0;
	}

	uint32_t tenths = (uint32_t)(BUZZER_VOLUME_MAX - percent) * cfg->volume_range_db * 10U /
			  BUZZER_VOLUME_MAX;

	return (int32_t)(cfg->max_amplitude * buzzer_i2s_attenuation(tenths) / BUZZER_I2S_Q15_ONE);
}

/* The fade gain at a ramp position in Q15: sin^2(pi/2 * pos / len) */
static int32_t buzzer_i2s_fade(uint32_t pos, uint32_t len)
{
	if (pos >= len) {
		return BUZZER_I2S_Q15_ONE;
	}

	/* Position in the quarter sine table in 1/256 steps (pos < len <= 2^16) */
	uint32_t x = pos * 64U * 256U / len;
	uint32_t i = MIN(x >> 8, 63U);
	uint32_t f = x - (i << 8);
	int32_t a = buzzer_i2s_quarter_sine[i];
	int32_t s = a + (int32_t)(((buzzer_i2s_quarter_sine[i + 1U] - a) * (int32_t)f) >> 8);

	return (s * s) >> 15;
}

static uint32_t buzzer_i2s_phase_inc(uint32_t freq_hz, uint32_t sample_rate)
{
	/* Clear of the Nyquist frequency, where the samples would hit the zeros */
	freq_hz = MIN(freq_hz, sample_rate * 2U / 5U);

	return (uint32_t)(((uint64_t)freq_hz << 32) / sample_rate);
}

/* Takes over a new request; returns the amplitude the tone should have now */
static int32_t buzzer_i2s_take_request(const struct device *dev)
{
	const struct buzzer_i2s_config *cfg = dev->config;
	struct buzzer_i2s_data *data = dev->data;
	k_spinlock_key_t key = k_spin_lock(&data->lock);
	int32_t level = (data->req_amplitude != BUZZER_I2S_AMPLITUDE_VOLUME)
				? data->req_amplitude
				: buzzer_i2s_amplitude(cfg, data->volume);

	if (data->req_seq != data->seen_seq) {
		data->seen_seq = data->req_seq;
		if (data->req_freq == BUZZER_FREQ_REST) {
			data->samples_left = 0U;
		} else {
			data->phase_inc = buzzer_i2s_phase_inc(data->req_freq, data->sample_rate);
			data->samples_left =
				(data->req_duration_ms == BUZZER_DURATION_FOREVER)
					? BUZZER_I2S_FOREVER
					: (uint32_t)MAX(1ULL, (uint64_t)data->req_duration_ms *
								      data->sample_rate / 1000U);
		}
	}
	k_spin_unlock(&data->lock, key);

	return level;
}

/*
 * Fills one block with the current tone (or silence). Returns true once the
 * output has been silent for the hold time, i.e. the stream can end.
 */
static bool buzzer_i2s_fill(const struct device *dev, int16_t *buf)
{
	const struct buzzer_i2s_config *cfg = dev->config;
	struct buzzer_i2s_data *data = dev->data;
	int32_t level = buzzer_i2s_take_request(dev);

	for (size_t n = 0; n < CONFIG_BUZZER_I2S_BLOCK_FRAMES; n++) {
		bool on;
		int16_t sample;

		if (data->mute_samples > 0U) {
			/* The amplifier starts up on silence; the tone waits */
			if (data->mute_samples != BUZZER_I2S_FOREVER) {
				data->mute_samples--;
			}
			on = false;
		} else {
			on = data->samples_left > 0U && level > 0;
			if (data->samples_left > 0U && data->samples_left != BUZZER_I2S_FOREVER) {
				data->samples_left--;
			}
		}

		if (on && data->ramp_pos < data->ramp_len) {
			data->ramp_pos++;
		} else if (!on && data->ramp_pos > 0U) {
			data->ramp_pos--;
		}

		if (data->ramp_pos == 0U) {
			/* A tone starts at phase 0 and its level, its first sample is 0 */
			data->phase = 0U;
			data->level = level;
			sample = 0;
			if (data->silent_samples < data->hold_samples && data->mute_samples == 0U) {
				data->silent_samples++;
			}
		} else {
			/*
			 * A volume change slews over the fade time; volume 0
			 * cancels the tone, which then fades out at its level.
			 */
			int32_t target = (level > 0) ? level : data->level;
			int32_t step = MAX(1, MAX((int32_t)cfg->max_amplitude, target) /
						      (int32_t)data->ramp_len);

			if (data->level < target) {
				data->level = MIN(data->level + step, target);
			} else if (data->level > target) {
				data->level = MAX(data->level - step, target);
			}

			int32_t amp =
				(data->level * buzzer_i2s_fade(data->ramp_pos, data->ramp_len)) >>
				15;

			sample = (int16_t)((buzzer_i2s_sine(data->phase) * amp) >> 15);
			data->phase += data->phase_inc;
			data->silent_samples = 0U;
		}

		buf[2 * n] = sample;
		buf[2 * n + 1] = sample;
	}

	return data->silent_samples >= data->hold_samples;
}

static int buzzer_i2s_set_enable(const struct device *dev, int value)
{
	const struct buzzer_i2s_config *cfg = dev->config;
	int ret;

	if (cfg->enable.port == NULL) {
		return 0;
	}

	ret = gpio_pin_set_dt(&cfg->enable, value);
	if (ret < 0) {
		LOG_ERR("Failed to %s the amplifier (%d)", value ? "enable" : "disable", ret);
	}

	return ret;
}

/*
 * Takes the blocks queued ahead of the one just allocated into the
 * statistics, once the queue was full in this stream: fewer then means the
 * feeder was late.
 */
static void buzzer_i2s_note_queue(const struct device *dev)
{
	const struct buzzer_i2s_config *cfg = dev->config;
	struct buzzer_i2s_data *data = dev->data;
	uint32_t queued = CONFIG_BUZZER_I2S_BLOCK_COUNT - 1U - k_mem_slab_num_free_get(cfg->slab);
	k_spinlock_key_t key;

	if (queued >= CONFIG_BUZZER_I2S_BLOCK_COUNT - 1U) {
		data->primed = true;
	}
	if (!data->primed) {
		return;
	}

	key = k_spin_lock(&data->lock);
	data->stats.min_queued = MIN(data->stats.min_queued, queued);
	k_spin_unlock(&data->lock, key);
}

/* Allocates, fills and queues one block; *done as buzzer_i2s_fill() */
static int buzzer_i2s_write_block(const struct device *dev, k_timeout_t timeout, bool *done)
{
	const struct buzzer_i2s_config *cfg = dev->config;
	struct buzzer_i2s_data *data = dev->data;
	k_spinlock_key_t key;
	uint32_t start;
	uint32_t fill_us;
	void *block;
	int ret;

	ret = k_mem_slab_alloc(cfg->slab, &block, timeout);
	if (ret < 0) {
		return ret;
	}

	buzzer_i2s_note_queue(dev);

	start = k_cycle_get_32();
	*done = buzzer_i2s_fill(dev, block);
	fill_us = k_cyc_to_us_ceil32(k_cycle_get_32() - start);

	ret = i2s_write(cfg->i2s, block, BUZZER_I2S_BLOCK_BYTES);
	if (ret < 0) {
		k_mem_slab_free(cfg->slab, block);
	}

	key = k_spin_lock(&data->lock);
	data->stats.max_fill_us = MAX(data->stats.max_fill_us, fill_us);
	if (ret == 0) {
		data->stats.blocks++;
	} else if (ret == -EIO) {
		data->stats.underruns++;
	}
	k_spin_unlock(&data->lock, key);

	return ret;
}

/* Prefills the queue and starts the stream */
static int buzzer_i2s_start(const struct device *dev, bool *done)
{
	const struct buzzer_i2s_config *cfg = dev->config;
	int ret;

	for (int i = 0; i < BUZZER_I2S_PREFILL; i++) {
		ret = buzzer_i2s_write_block(dev, K_NO_WAIT, done);
		if (ret < 0) {
			return ret;
		}
	}

	return i2s_trigger(cfg->i2s, I2S_DIR_TX, I2S_TRIGGER_START);
}

/*
 * Silent samples still to write after the amplifier is enabled, so the tone
 * plays enable-delay-ms after the enable. The queue already holds at least
 * BLOCK_COUNT - 1 blocks of silence then (the enable follows a write that
 * waited for a free block), which count towards the delay.
 */
static uint32_t buzzer_i2s_settle_samples(const struct device *dev)
{
	const struct buzzer_i2s_config *cfg = dev->config;
	const struct buzzer_i2s_data *data = dev->data;
	uint32_t delay = (uint32_t)cfg->enable_delay_ms * data->sample_rate / 1000U;
	uint32_t queued = (CONFIG_BUZZER_I2S_BLOCK_COUNT - 1U) * CONFIG_BUZZER_I2S_BLOCK_FRAMES;

	return (delay > queued) ? delay - queued : 0U;
}

/* Increments a statistics counter */
static void buzzer_i2s_count(const struct device *dev, uint32_t *counter)
{
	struct buzzer_i2s_data *data = dev->data;
	k_spinlock_key_t key = k_spin_lock(&data->lock);

	(*counter)++;
	k_spin_unlock(&data->lock, key);
}

/* Whether a stream runs, for the statistics */
static void buzzer_i2s_set_streaming(const struct device *dev, bool streaming)
{
	struct buzzer_i2s_data *data = dev->data;
	k_spinlock_key_t key = k_spin_lock(&data->lock);

	data->stats.streaming = streaming;
	if (streaming) {
		data->stats.streams++;
	}
	k_spin_unlock(&data->lock, key);
}

/*
 * Streams until the output has been silent for the hold time.
 *
 * The stream starts on silence with the amplifier still disabled. Once
 * CONFIG_BUZZER_I2S_LEAD_MS of it has played (the clocks run, the data is
 * 0), the amplifier is enabled, and the tone follows at least
 * enable-delay-ms later (buzzer_i2s_settle_samples()):
 * an amplifier that powers up on stopped clocks or on a tone pops.
 */
static int buzzer_i2s_stream(const struct device *dev)
{
	const struct buzzer_i2s_config *cfg = dev->config;
	struct buzzer_i2s_data *data = dev->data;
	/* Longer than the whole queue takes to play */
	k_timeout_t timeout =
		K_MSEC(100U + 2U * CONFIG_BUZZER_I2S_BLOCK_COUNT * CONFIG_BUZZER_I2S_BLOCK_FRAMES *
				      1000U / data->sample_rate);
	/*
	 * A block has played once the queue is full behind it: after writing
	 * block n, at least n - BLOCK_COUNT blocks have played.
	 */
	uint32_t enable_after = CONFIG_BUZZER_I2S_BLOCK_COUNT +
				DIV_ROUND_UP(CONFIG_BUZZER_I2S_LEAD_MS * data->sample_rate / 1000U,
					     CONFIG_BUZZER_I2S_BLOCK_FRAMES);
	uint32_t written = 0U;
	bool amp_on = false;
	bool restarted = false;
	bool done = false;
	int ret;

	data->silent_samples = 0U;
	data->ramp_pos = 0U;
	data->mute_samples = BUZZER_I2S_FOREVER;
	data->primed = false;

	ret = buzzer_i2s_start(dev, &done);
	written = BUZZER_I2S_PREFILL;
	while (ret == 0 && !done) {
		if (!amp_on && written >= enable_after) {
			ret = buzzer_i2s_set_enable(dev, 1);
			if (ret < 0) {
				break;
			}
			amp_on = true;
			data->mute_samples = buzzer_i2s_settle_samples(dev);
		}
		ret = buzzer_i2s_write_block(dev, timeout, &done);
		written++;
		if (ret == -EIO && !restarted) {
			/*
			 * Underrun (the feeder was late): restart the stream once,
			 * like a new one: amplifier off across the stopped clocks,
			 * then lead, enable and a fade-in again.
			 */
			LOG_WRN("Stream underrun, restarting");
			restarted = true;
			buzzer_i2s_count(dev, &data->stats.restarts);
			ret = buzzer_i2s_set_enable(dev, 0);
			if (ret < 0) {
				break;
			}
			amp_on = false;
			data->ramp_pos = 0U;
			data->mute_samples = BUZZER_I2S_FOREVER;
			data->primed = false;
			(void)i2s_trigger(cfg->i2s, I2S_DIR_TX, I2S_TRIGGER_PREPARE);
			ret = buzzer_i2s_start(dev, &done);
			written = BUZZER_I2S_PREFILL;
		} else if (ret == 0) {
			restarted = false;
		}
	}

	if (ret < 0) {
		LOG_ERR("Stream failed (%d)", ret);
		buzzer_i2s_count(dev, &data->stats.errors);
	}

	/* Mute first, so stopping the clocks cannot be heard */
	(void)buzzer_i2s_set_enable(dev, 0);
	if (i2s_trigger(cfg->i2s, I2S_DIR_TX, I2S_TRIGGER_DROP) < 0) {
		(void)i2s_trigger(cfg->i2s, I2S_DIR_TX, I2S_TRIGGER_PREPARE);
	}

	return ret;
}

/* Whether a tone is requested that has not been taken over yet */
static bool buzzer_i2s_tone_pending(const struct device *dev)
{
	struct buzzer_i2s_data *data = dev->data;
	k_spinlock_key_t key = k_spin_lock(&data->lock);
	bool pending = (data->req_seq != data->seen_seq) && (data->req_freq != BUZZER_FREQ_REST);

	if (!pending) {
		data->seen_seq = data->req_seq;
	}
	k_spin_unlock(&data->lock, key);

	return pending;
}

static void buzzer_i2s_thread(void *p1, void *p2, void *p3)
{
	const struct device *dev = p1;
	struct buzzer_i2s_data *data = dev->data;

	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	for (;;) {
		k_sem_take(&data->wake, K_FOREVER);
		(void)k_mutex_lock(&data->stream_mutex, K_FOREVER);
		if (buzzer_i2s_tone_pending(dev)) {
			buzzer_i2s_set_streaming(dev, true);
			(void)buzzer_i2s_stream(dev);
			buzzer_i2s_set_streaming(dev, false);
		}
		(void)k_mutex_unlock(&data->stream_mutex);
	}
}

/* A tone request; amplitude BUZZER_I2S_AMPLITUDE_VOLUME plays at the volume */
static int buzzer_i2s_request(const struct device *dev, uint32_t freq_hz, uint32_t duration_ms,
			      int32_t amplitude)
{
	struct buzzer_i2s_data *data = dev->data;
	k_spinlock_key_t key = k_spin_lock(&data->lock);
	bool audible =
		(amplitude == BUZZER_I2S_AMPLITUDE_VOLUME) ? (data->volume != 0U) : (amplitude > 0);
	bool active = (freq_hz != BUZZER_FREQ_REST) && (duration_ms != 0U) && audible;

	data->req_freq = active ? freq_hz : BUZZER_FREQ_REST;
	data->req_duration_ms = duration_ms;
	/* A stop keeps the amplitude: the tone fades out at its own level */
	if (active) {
		data->req_amplitude = amplitude;
	}
	data->req_seq++;
	k_spin_unlock(&data->lock, key);

	if (active) {
		k_sem_give(&data->wake);
	}

	return 0;
}

static int buzzer_i2s_tone(const struct device *dev, uint32_t freq_hz, uint32_t duration_ms)
{
	return buzzer_i2s_request(dev, freq_hz, duration_ms, BUZZER_I2S_AMPLITUDE_VOLUME);
}

int buzzer_i2s_tone_level(const struct device *dev, uint32_t freq_hz, uint32_t duration_ms,
			  int16_t level_db10)
{
	const struct buzzer_i2s_config *cfg = dev->config;
	uint32_t amplitude;

	if (level_db10 > 0 || level_db10 < BUZZER_I2S_LEVEL_MIN_DB10) {
		return -EINVAL;
	}

	/* Never above max-amplitude, the limit of the amplifier and speaker */
	amplitude = MIN(buzzer_i2s_attenuation((uint32_t)-level_db10), cfg->max_amplitude);

	return buzzer_i2s_request(dev, freq_hz, duration_ms, (int32_t)amplitude);
}

/* Applies a sample rate to the I2S controller and the timing derived from it */
static int buzzer_i2s_apply_rate(const struct device *dev, uint32_t rate)
{
	const struct buzzer_i2s_config *cfg = dev->config;
	struct buzzer_i2s_data *data = dev->data;
	struct i2s_config i2s_cfg = {
		.word_size = 16U,
		.channels = BUZZER_I2S_CHANNELS,
		.format = I2S_FMT_DATA_FORMAT_I2S,
		.options = I2S_OPT_BIT_CLK_CONTROLLER | I2S_OPT_FRAME_CLK_CONTROLLER,
		.frame_clk_freq = rate,
		.mem_slab = cfg->slab,
		.block_size = BUZZER_I2S_BLOCK_BYTES,
		.timeout = 100,
	};
	k_spinlock_key_t key;
	int ret;

	ret = i2s_configure(cfg->i2s, I2S_DIR_TX, &i2s_cfg);
	if (ret < 0) {
		LOG_ERR("Failed to configure I2S at %u Hz (%d)", rate, ret);
		return ret;
	}

	key = k_spin_lock(&data->lock);
	data->sample_rate = rate;
	data->stats.sample_rate = rate;
	data->ramp_len = MAX(1U, (uint32_t)((uint64_t)rate * BUZZER_I2S_RAMP_US / 1000000U));
	data->hold_samples = (uint32_t)((uint64_t)CONFIG_BUZZER_I2S_HOLD_MS * rate / 1000U);
	k_spin_unlock(&data->lock, key);

	return 0;
}

int buzzer_i2s_set_sample_rate(const struct device *dev, uint32_t rate)
{
	struct buzzer_i2s_data *data = dev->data;
	uint32_t old;
	int ret;

	if (rate < BUZZER_I2S_RATE_MIN || rate > BUZZER_I2S_RATE_MAX ||
	    (uint64_t)rate * CONFIG_BUZZER_I2S_HOLD_MS / 1000U <=
		    CONFIG_BUZZER_I2S_BLOCK_COUNT * CONFIG_BUZZER_I2S_BLOCK_FRAMES) {
		return -EINVAL;
	}

	if (k_mutex_lock(&data->stream_mutex, K_NO_WAIT) < 0) {
		return -EBUSY;
	}

	old = data->sample_rate;
	ret = buzzer_i2s_apply_rate(dev, rate);
	if (ret < 0) {
		(void)buzzer_i2s_apply_rate(dev, old);
	}
	(void)k_mutex_unlock(&data->stream_mutex);

	return ret;
}

void buzzer_i2s_get_stats(const struct device *dev, struct buzzer_i2s_stats *stats)
{
	struct buzzer_i2s_data *data = dev->data;
	k_spinlock_key_t key = k_spin_lock(&data->lock);

	*stats = data->stats;
	k_spin_unlock(&data->lock, key);
}

void buzzer_i2s_reset_stats(const struct device *dev)
{
	struct buzzer_i2s_data *data = dev->data;
	k_spinlock_key_t key = k_spin_lock(&data->lock);
	bool streaming = data->stats.streaming;
	uint32_t rate = data->stats.sample_rate;

	data->stats = (struct buzzer_i2s_stats){
		.min_queued = UINT32_MAX,
		.sample_rate = rate,
		.streaming = streaming,
	};
	k_spin_unlock(&data->lock, key);
}

static int buzzer_i2s_set_volume(const struct device *dev, uint8_t percent)
{
	struct buzzer_i2s_data *data = dev->data;
	k_spinlock_key_t key;

	if (percent > BUZZER_VOLUME_MAX) {
		return -EINVAL;
	}

	key = k_spin_lock(&data->lock);
	data->volume = percent;
	if (percent == 0U) {
		data->req_freq = BUZZER_FREQ_REST;
		data->req_seq++;
	}
	k_spin_unlock(&data->lock, key);

	return 0;
}

static int buzzer_i2s_beep(const struct device *dev, uint32_t duration_ms)
{
	const struct buzzer_i2s_config *cfg = dev->config;

	return buzzer_i2s_tone(dev, cfg->beep_freq, duration_ms);
}

static int buzzer_i2s_stop(const struct device *dev)
{
	return buzzer_i2s_tone(dev, BUZZER_FREQ_REST, 0U);
}

static int buzzer_i2s_init(const struct device *dev)
{
	const struct buzzer_i2s_config *cfg = dev->config;
	struct buzzer_i2s_data *data = dev->data;
	k_tid_t tid;
	int ret;

	if (!device_is_ready(cfg->i2s)) {
		LOG_ERR_DEVICE_NOT_READY(cfg->i2s);
		return -ENODEV;
	}

	if (cfg->enable.port != NULL) {
		if (!gpio_is_ready_dt(&cfg->enable)) {
			LOG_ERR_DEVICE_NOT_READY(cfg->enable.port);
			return -ENODEV;
		}

		ret = gpio_pin_configure_dt(&cfg->enable, GPIO_OUTPUT_INACTIVE);
		if (ret < 0) {
			return ret;
		}
	}

	ret = buzzer_i2s_apply_rate(dev, cfg->sample_rate);
	if (ret < 0) {
		return ret;
	}

	data->volume = BUZZER_VOLUME_MAX;
	data->req_amplitude = BUZZER_I2S_AMPLITUDE_VOLUME;
	data->stats.min_queued = UINT32_MAX;
	k_sem_init(&data->wake, 0, 1);
	k_mutex_init(&data->stream_mutex);

	tid = k_thread_create(&data->thread, cfg->stack, cfg->stack_size, buzzer_i2s_thread,
			      (void *)dev, NULL, NULL, CONFIG_BUZZER_I2S_THREAD_PRIORITY, 0,
			      K_NO_WAIT);
	k_thread_name_set(tid, dev->name);

	return 0;
}

static DEVICE_API(buzzer, buzzer_i2s_api) = {
	.tone = buzzer_i2s_tone,
	.set_volume = buzzer_i2s_set_volume,
	.beep = buzzer_i2s_beep,
	.stop = buzzer_i2s_stop,
};

#define BUZZER_I2S_INIT(inst)                                                                      \
	BUILD_ASSERT(DT_INST_PROP(inst, sample_rate) > 0, "sample-rate must not be 0");            \
	BUILD_ASSERT(DT_INST_PROP(inst, max_amplitude) > 0 &&                                      \
			     DT_INST_PROP(inst, max_amplitude) <= 32767,                           \
		     "max-amplitude must be 1..32767");                                            \
	BUILD_ASSERT(DT_INST_PROP(inst, volume_range_db) >= 0 &&                                   \
			     DT_INST_PROP(inst, volume_range_db) <= 90,                            \
		     "volume-range-db must be 0..90");                                             \
	BUILD_ASSERT(DT_INST_PROP(inst, sample_rate) * CONFIG_BUZZER_I2S_HOLD_MS / 1000 >          \
			     CONFIG_BUZZER_I2S_BLOCK_COUNT * CONFIG_BUZZER_I2S_BLOCK_FRAMES,       \
		     "the hold must outlast the queue, or dropping the stream cuts the tone");     \
	K_MEM_SLAB_DEFINE_STATIC(buzzer_i2s_slab_##inst, BUZZER_I2S_BLOCK_BYTES,                   \
				 CONFIG_BUZZER_I2S_BLOCK_COUNT, 4);                                \
	K_KERNEL_STACK_DEFINE(buzzer_i2s_stack_##inst, CONFIG_BUZZER_I2S_THREAD_STACK_SIZE);       \
	static const struct buzzer_i2s_config buzzer_i2s_cfg_##inst = {                            \
		.i2s = DEVICE_DT_GET(DT_INST_PHANDLE(inst, i2s)),                                  \
		.enable = GPIO_DT_SPEC_INST_GET_OR(inst, enable_gpios, {0}),                       \
		.slab = &buzzer_i2s_slab_##inst,                                                   \
		.stack = buzzer_i2s_stack_##inst,                                                  \
		.stack_size = K_KERNEL_STACK_SIZEOF(buzzer_i2s_stack_##inst),                      \
		.sample_rate = DT_INST_PROP(inst, sample_rate),                                    \
		.beep_freq = DT_INST_PROP(inst, beep_frequency),                                   \
		.enable_delay_ms = DT_INST_PROP(inst, enable_delay_ms),                            \
		.max_amplitude = DT_INST_PROP(inst, max_amplitude),                                \
		.volume_range_db = DT_INST_PROP(inst, volume_range_db),                            \
	};                                                                                         \
	static struct buzzer_i2s_data buzzer_i2s_data_##inst;                                      \
	DEVICE_DT_INST_DEFINE(inst, buzzer_i2s_init, NULL, &buzzer_i2s_data_##inst,                \
			      &buzzer_i2s_cfg_##inst, POST_KERNEL, CONFIG_BUZZER_INIT_PRIORITY,    \
			      &buzzer_i2s_api);

DT_INST_FOREACH_STATUS_OKAY(BUZZER_I2S_INIT)
