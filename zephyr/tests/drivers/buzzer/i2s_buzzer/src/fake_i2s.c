/*
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * A TX-only I2S controller that plays the queued blocks in real time (one per
 * block duration, from a timer) and records their left channel. An empty
 * queue while running is an underrun: the state goes to ERROR, as on the
 * real controllers.
 */

#define DT_DRV_COMPAT vnd_fake_i2s

#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/gpio/gpio_emul.h>
#include <zephyr/drivers/i2s.h>
#include <zephyr/kernel.h>

#include "fake_i2s.h"

#define QUEUE_LEN 8

struct fake_i2s_stats fake_i2s;

static const struct gpio_dt_spec amp_enable = GPIO_DT_SPEC_GET(DT_NODELABEL(speaker), enable_gpios);

static struct i2s_config fake_cfg;
static enum i2s_state fake_state = I2S_STATE_NOT_READY;
static bool fail_next_write;
static bool last_amp;
static void *queue[QUEUE_LEN];
static size_t queue_head;
static size_t queue_len;
static struct k_timer play_timer;

static void free_queue(void)
{
	while (queue_len > 0) {
		k_mem_slab_free(fake_cfg.mem_slab, queue[queue_head]);
		queue_head = (queue_head + 1) % QUEUE_LEN;
		queue_len--;
	}
}

static void play_block(struct k_timer *timer)
{
	const int16_t *frames;
	size_t count;

	ARG_UNUSED(timer);

	if (queue_len == 0) {
		fake_i2s.underruns++;
		fake_state = I2S_STATE_ERROR;
		fake_i2s.running = false;
		k_timer_stop(&play_timer);
		return;
	}

	frames = queue[queue_head];
	count = fake_cfg.block_size / (2 * sizeof(int16_t));
	for (size_t n = 0; n < count; n++) {
		bool amp = gpio_emul_output_get(amp_enable.port, amp_enable.pin) == 1;

		if (frames[2 * n] != 0 && !amp) {
			fake_i2s.unmuted_violations++;
		}
		if (!amp && fake_i2s.amp_seen && last_amp) {
			fake_i2s.amp_drops++;
		}
		last_amp = amp;
		if (amp && !fake_i2s.amp_seen) {
			fake_i2s.amp_seen = true;
			fake_i2s.amp_on_index = fake_i2s.captured;
		}
		if (fake_i2s.captured < FAKE_I2S_CAPTURE_SAMPLES) {
			fake_i2s.capture[fake_i2s.captured++] = frames[2 * n];
		}
	}

	k_mem_slab_free(fake_cfg.mem_slab, queue[queue_head]);
	queue_head = (queue_head + 1) % QUEUE_LEN;
	queue_len--;
}

void fake_i2s_reset(void)
{
	unsigned int key = irq_lock();

	memset(&fake_i2s, 0, sizeof(fake_i2s));
	last_amp = false;
	fail_next_write = false;
	irq_unlock(key);
}

void fake_i2s_fail_next_write(void)
{
	fail_next_write = true;
}

static int fake_i2s_configure(const struct device *dev, enum i2s_dir dir,
			      const struct i2s_config *cfg)
{
	ARG_UNUSED(dev);

	if (dir != I2S_DIR_TX || cfg->word_size != 16U || cfg->channels != 2U) {
		return -EINVAL;
	}

	fake_cfg = *cfg;
	fake_state = I2S_STATE_READY;
	return 0;
}

static const struct i2s_config *fake_i2s_config_get(const struct device *dev, enum i2s_dir dir)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(dir);

	return &fake_cfg;
}

static int fake_i2s_read(const struct device *dev, void **mem_block, size_t *size)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(mem_block);
	ARG_UNUSED(size);

	return -ENOSYS;
}

static int fake_i2s_write(const struct device *dev, void *mem_block, size_t size)
{
	unsigned int key;
	int ret = 0;

	ARG_UNUSED(dev);

	key = irq_lock();
	if (fail_next_write) {
		fail_next_write = false;
		fake_state = I2S_STATE_ERROR;
		fake_i2s.running = false;
		k_timer_stop(&play_timer);
	}

	if (fake_state != I2S_STATE_READY && fake_state != I2S_STATE_RUNNING) {
		ret = -EIO;
	} else if (size != fake_cfg.block_size || queue_len == QUEUE_LEN) {
		ret = -EINVAL;
	} else {
		queue[(queue_head + queue_len) % QUEUE_LEN] = mem_block;
		queue_len++;
	}
	irq_unlock(key);

	return ret;
}

static int fake_i2s_trigger(const struct device *dev, enum i2s_dir dir, enum i2s_trigger_cmd cmd)
{
	k_timeout_t period = K_USEC(fake_cfg.block_size / (2 * sizeof(int16_t)) * 1000000ULL /
				    fake_cfg.frame_clk_freq);
	unsigned int key;
	int ret = 0;

	ARG_UNUSED(dev);

	if (dir != I2S_DIR_TX) {
		return -ENOSYS;
	}

	key = irq_lock();
	switch (cmd) {
	case I2S_TRIGGER_START:
		if (fake_state != I2S_STATE_READY || queue_len == 0) {
			ret = -EIO;
			break;
		}
		fake_state = I2S_STATE_RUNNING;
		fake_i2s.starts++;
		fake_i2s.running = true;
		k_timer_start(&play_timer, period, period);
		break;
	case I2S_TRIGGER_DROP:
		if (fake_state == I2S_STATE_NOT_READY) {
			ret = -EIO;
			break;
		}
		k_timer_stop(&play_timer);
		free_queue();
		fake_state = I2S_STATE_READY;
		fake_i2s.drops++;
		fake_i2s.running = false;
		break;
	case I2S_TRIGGER_PREPARE:
		if (fake_state != I2S_STATE_ERROR) {
			ret = -EIO;
			break;
		}
		free_queue();
		fake_state = I2S_STATE_READY;
		fake_i2s.prepares++;
		break;
	default:
		ret = -ENOSYS;
		break;
	}
	irq_unlock(key);

	return ret;
}

static DEVICE_API(i2s, fake_i2s_api) = {
	.configure = fake_i2s_configure,
	.config_get = fake_i2s_config_get,
	.read = fake_i2s_read,
	.write = fake_i2s_write,
	.trigger = fake_i2s_trigger,
};

static int fake_i2s_init(const struct device *dev)
{
	ARG_UNUSED(dev);

	k_timer_init(&play_timer, play_block, NULL);
	return 0;
}

/* Before the buzzer (CONFIG_BUZZER_INIT_PRIORITY), which configures it */
DEVICE_DT_INST_DEFINE(0, fake_i2s_init, NULL, NULL, NULL, POST_KERNEL, 50, &fake_i2s_api);
