/*
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT elecrow_crowpanel_advance_stc8_led

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/drivers/led.h>
#include <zephyr/drivers/mfd/crowpanel_advance_stc8.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(led_crowpanel_advance_stc8, CONFIG_LED_LOG_LEVEL);

struct led_stc8_config {
	const struct device *mfd;
	uint8_t default_brightness;
};

struct led_stc8_data {
	struct k_mutex lock;
	bool on;
};

/*
 * Brightness 1..100 % maps linearly onto the controller's levels 244..0,
 * where 0 is the brightest.
 */
static uint8_t led_stc8_level(uint8_t value)
{
	return DIV_ROUND_CLOSEST((LED_BRIGHTNESS_MAX - value) *
					 CROWPANEL_ADVANCE_STC8_BACKLIGHT_DIMMEST,
				 LED_BRIGHTNESS_MAX - 1U);
}

static int led_stc8_set_brightness(const struct device *dev, uint32_t led, uint8_t value)
{
	const struct led_stc8_config *config = dev->config;
	struct led_stc8_data *data = dev->data;
	uint8_t level;
	int ret;

	if (led != 0U) {
		return -EINVAL;
	}

	k_mutex_lock(&data->lock, K_FOREVER);

	if (value == 0U) {
		ret = mfd_crowpanel_advance_stc8_send(config->mfd,
						      CROWPANEL_ADVANCE_STC8_BACKLIGHT_OFF);
		if (ret == 0) {
			data->on = false;
		}
		goto unlock;
	}

	level = led_stc8_level(value);

	/* The controller takes a dimmed level only once the backlight is on. */
	if (!data->on && level != CROWPANEL_ADVANCE_STC8_BACKLIGHT_BRIGHTEST) {
		ret = mfd_crowpanel_advance_stc8_send(config->mfd,
						      CROWPANEL_ADVANCE_STC8_BACKLIGHT_BRIGHTEST);
		if (ret < 0) {
			goto unlock;
		}
	}

	ret = mfd_crowpanel_advance_stc8_send(config->mfd, level);
	if (ret == 0) {
		data->on = true;
	}

unlock:
	k_mutex_unlock(&data->lock);

	return ret;
}

static DEVICE_API(led, led_stc8_api) = {
	.set_brightness = led_stc8_set_brightness,
};

static int led_stc8_init(const struct device *dev)
{
	const struct led_stc8_config *config = dev->config;
	struct led_stc8_data *data = dev->data;

	if (!device_is_ready(config->mfd)) {
		LOG_ERR_DEVICE_NOT_READY(config->mfd);
		return -ENODEV;
	}

	k_mutex_init(&data->lock);

	return led_stc8_set_brightness(dev, 0, config->default_brightness);
}

#define LED_STC8_DEFINE(inst)                                                                      \
	BUILD_ASSERT(DT_INST_CHILD_NUM(inst) <= 1, "The controller drives a single LED");          \
	BUILD_ASSERT(DT_INST_PROP(inst, default_brightness) <= LED_BRIGHTNESS_MAX,                  \
		     "default-brightness must be 0..100");                                          \
                                                                                                   \
	static const struct led_stc8_config led_stc8_config_##inst = {                             \
		.mfd = DEVICE_DT_GET(DT_INST_PARENT(inst)),                                        \
		.default_brightness = DT_INST_PROP(inst, default_brightness),                      \
	};                                                                                         \
                                                                                                   \
	static struct led_stc8_data led_stc8_data_##inst;                                          \
                                                                                                   \
	DEVICE_DT_INST_DEFINE(inst, led_stc8_init, NULL, &led_stc8_data_##inst,                    \
			      &led_stc8_config_##inst, POST_KERNEL, CONFIG_LED_INIT_PRIORITY,      \
			      &led_stc8_api);

DT_INST_FOREACH_STATUS_OKAY(LED_STC8_DEFINE)
