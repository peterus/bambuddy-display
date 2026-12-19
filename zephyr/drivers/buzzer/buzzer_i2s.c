/*
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT i2s_buzzer

#include <zephyr/drivers/buzzer.h>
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

/* Fade in and out over this time, so tone edges do not click */
#define BUZZER_I2S_RAMP_US 2000U

#define BUZZER_I2S_AMP_MAX 32767
#define BUZZER_I2S_FOREVER UINT32_MAX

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
};

struct buzzer_i2s_data {
	struct k_spinlock lock;
	struct k_sem wake;
	struct k_thread thread;

	/* Request of the API calls, under lock */
	uint32_t req_freq;
	uint32_t req_duration_ms;
	uint32_t req_seq;
	uint8_t volume;

	/* Synthesizer, feeder thread only */
	uint32_t seen_seq;
	uint32_t phase;
	uint32_t phase_inc;
	uint32_t samples_left;
	uint32_t silent_samples;
	int32_t amp;
	int32_t ramp_step;
	uint32_t hold_samples;
};

/* One sample of the full-scale sine at the phase (a full period is 2^32) */
static int16_t buzzer_i2s_sine(uint32_t phase)
{
	uint32_t idx = phase >> 24;
	uint32_t i = idx & 63U;

	switch (idx >> 6) {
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

/* Perceptual volume: the amplitude grows with the square of the percentage */
static int32_t buzzer_i2s_amplitude(uint8_t percent)
{
	return (int32_t)((uint32_t)BUZZER_I2S_AMP_MAX * percent * percent /
			 (BUZZER_VOLUME_MAX * BUZZER_VOLUME_MAX));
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
	int32_t level = buzzer_i2s_amplitude(data->volume);

	if (data->req_seq != data->seen_seq) {
		data->seen_seq = data->req_seq;
		if (data->req_freq == BUZZER_FREQ_REST) {
			data->samples_left = 0U;
		} else {
			data->phase_inc = buzzer_i2s_phase_inc(data->req_freq, cfg->sample_rate);
			data->samples_left =
				(data->req_duration_ms == BUZZER_DURATION_FOREVER)
					? BUZZER_I2S_FOREVER
					: (uint32_t)MAX(1ULL, (uint64_t)data->req_duration_ms *
								      cfg->sample_rate / 1000U);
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
	struct buzzer_i2s_data *data = dev->data;
	int32_t level = buzzer_i2s_take_request(dev);

	for (size_t n = 0; n < CONFIG_BUZZER_I2S_BLOCK_FRAMES; n++) {
		int32_t target = (data->samples_left > 0U) ? level : 0;
		int16_t sample;

		if (data->samples_left > 0U && data->samples_left != BUZZER_I2S_FOREVER) {
			data->samples_left--;
		}

		if (data->amp < target) {
			data->amp = MIN(data->amp + data->ramp_step, target);
		} else if (data->amp > target) {
			data->amp = MAX(data->amp - data->ramp_step, target);
		}

		if (data->amp == 0) {
			sample = 0;
			if (data->silent_samples < data->hold_samples) {
				data->silent_samples++;
			}
		} else {
			sample = (int16_t)((buzzer_i2s_sine(data->phase) * data->amp) >> 15);
			data->silent_samples = 0U;
		}
		data->phase += data->phase_inc;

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

/* Allocates, fills and queues one block; *done as buzzer_i2s_fill() */
static int buzzer_i2s_write_block(const struct device *dev, k_timeout_t timeout, bool *done)
{
	const struct buzzer_i2s_config *cfg = dev->config;
	void *block;
	int ret;

	ret = k_mem_slab_alloc(cfg->slab, &block, timeout);
	if (ret < 0) {
		return ret;
	}

	*done = buzzer_i2s_fill(dev, block);

	ret = i2s_write(cfg->i2s, block, BUZZER_I2S_BLOCK_BYTES);
	if (ret < 0) {
		k_mem_slab_free(cfg->slab, block);
	}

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

/* Streams until the output has been silent for the hold time */
static int buzzer_i2s_stream(const struct device *dev)
{
	const struct buzzer_i2s_config *cfg = dev->config;
	struct buzzer_i2s_data *data = dev->data;
	/* Longer than the whole queue takes to play */
	k_timeout_t timeout =
		K_MSEC(100U + 2U * CONFIG_BUZZER_I2S_BLOCK_COUNT * CONFIG_BUZZER_I2S_BLOCK_FRAMES *
				      1000U / cfg->sample_rate);
	bool restarted = false;
	bool done = false;
	int ret;

	data->silent_samples = 0U;
	data->amp = 0;

	if (cfg->enable.port != NULL) {
		ret = buzzer_i2s_set_enable(dev, 1);
		if (ret < 0) {
			return ret;
		}
		k_msleep(cfg->enable_delay_ms);
	}

	ret = buzzer_i2s_start(dev, &done);
	while (ret == 0 && !done) {
		ret = buzzer_i2s_write_block(dev, timeout, &done);
		if (ret == -EIO && !restarted) {
			/* Underrun (the feeder was late): restart the stream once */
			LOG_WRN("Stream underrun, restarting");
			restarted = true;
			(void)i2s_trigger(cfg->i2s, I2S_DIR_TX, I2S_TRIGGER_PREPARE);
			ret = buzzer_i2s_start(dev, &done);
		} else if (ret == 0) {
			restarted = false;
		}
	}

	if (ret < 0) {
		LOG_ERR("Stream failed (%d)", ret);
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
		if (buzzer_i2s_tone_pending(dev)) {
			(void)buzzer_i2s_stream(dev);
		}
	}
}

static int buzzer_i2s_tone(const struct device *dev, uint32_t freq_hz, uint32_t duration_ms)
{
	struct buzzer_i2s_data *data = dev->data;
	k_spinlock_key_t key = k_spin_lock(&data->lock);
	bool active = (freq_hz != BUZZER_FREQ_REST) && (duration_ms != 0U) && (data->volume != 0U);

	data->req_freq = active ? freq_hz : BUZZER_FREQ_REST;
	data->req_duration_ms = duration_ms;
	data->req_seq++;
	k_spin_unlock(&data->lock, key);

	if (active) {
		k_sem_give(&data->wake);
	}

	return 0;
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
	struct i2s_config i2s_cfg = {
		.word_size = 16U,
		.channels = BUZZER_I2S_CHANNELS,
		.format = I2S_FMT_DATA_FORMAT_I2S,
		.options = I2S_OPT_BIT_CLK_CONTROLLER | I2S_OPT_FRAME_CLK_CONTROLLER,
		.frame_clk_freq = cfg->sample_rate,
		.mem_slab = cfg->slab,
		.block_size = BUZZER_I2S_BLOCK_BYTES,
		.timeout = 100,
	};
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

	ret = i2s_configure(cfg->i2s, I2S_DIR_TX, &i2s_cfg);
	if (ret < 0) {
		LOG_ERR("Failed to configure I2S (%d)", ret);
		return ret;
	}

	data->volume = BUZZER_VOLUME_MAX;
	data->ramp_step = MAX(1, (int32_t)((uint64_t)BUZZER_I2S_AMP_MAX * 1000000U /
					   ((uint64_t)cfg->sample_rate * BUZZER_I2S_RAMP_US)));
	data->hold_samples =
		(uint32_t)((uint64_t)CONFIG_BUZZER_I2S_HOLD_MS * cfg->sample_rate / 1000U);
	k_sem_init(&data->wake, 0, 1);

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
	};                                                                                         \
	static struct buzzer_i2s_data buzzer_i2s_data_##inst;                                      \
	DEVICE_DT_INST_DEFINE(inst, buzzer_i2s_init, NULL, &buzzer_i2s_data_##inst,                \
			      &buzzer_i2s_cfg_##inst, POST_KERNEL, CONFIG_BUZZER_INIT_PRIORITY,    \
			      &buzzer_i2s_api);

DT_INST_FOREACH_STATUS_OKAY(BUZZER_I2S_INIT)
