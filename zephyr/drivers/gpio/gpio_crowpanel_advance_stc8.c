/*
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT elecrow_crowpanel_advance_stc8_gpio

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/gpio/gpio_utils.h>
#include <zephyr/drivers/mfd/crowpanel_advance_stc8.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(gpio_crowpanel_advance_stc8, CONFIG_GPIO_LOG_LEVEL);

/* Output lines of the board controller */
#define STC8_GPIO_BUZZER      0U
#define STC8_GPIO_SPEAKER     1U
#define STC8_GPIO_TOUCH_RESET 2U
#define STC8_GPIO_NUM         3U

struct gpio_stc8_config {
	/* gpio_driver_config needs to be first */
	struct gpio_driver_config common;
	const struct device *mfd;
	uint16_t touch_reset_delay_ms;
};

struct gpio_stc8_data {
	/* gpio_driver_data needs to be first */
	struct gpio_driver_data common;
	struct k_mutex lock;
	/* The controller cannot be read: last value written to each line */
	gpio_port_value_t out;
};

static int gpio_stc8_send(const struct device *dev, gpio_pin_t pin, bool value, bool *settle)
{
	const struct gpio_stc8_config *config = dev->config;
	uint8_t cmd;
	int ret;

	switch (pin) {
	case STC8_GPIO_BUZZER:
		cmd = value ? CROWPANEL_ADVANCE_STC8_BUZZER_ON : CROWPANEL_ADVANCE_STC8_BUZZER_OFF;
		break;
	case STC8_GPIO_SPEAKER:
		cmd = value ? CROWPANEL_ADVANCE_STC8_SPEAKER_ON
			    : CROWPANEL_ADVANCE_STC8_SPEAKER_OFF;
		break;
	case STC8_GPIO_TOUCH_RESET:
		/*
		 * The controller only knows a complete reset pulse, it cannot
		 * hold the touch controller in reset. Asserting the line is a
		 * no-op; releasing it sends the pulse, so the reset ends while
		 * the consumer still holds its address-select pins (the GT911
		 * interrupt line). The caller then waits until the touch
		 * controller has started (gpio_stc8_settle()).
		 */
		if (value) {
			return 0;
		}
		ret = mfd_crowpanel_advance_stc8_send(config->mfd,
						      CROWPANEL_ADVANCE_STC8_TOUCH_RESET);
		if (ret == 0) {
			*settle = true;
		}
		return ret;
	default:
		return -EINVAL;
	}

	return mfd_crowpanel_advance_stc8_send(config->mfd, cmd);
}

/*
 * Writes the lines in mask whose value changes. Called with the lock held;
 * sets settle when the touch controller was reset.
 */
static int gpio_stc8_write(const struct device *dev, gpio_port_pins_t mask, gpio_port_value_t value,
			   bool *settle)
{
	struct gpio_stc8_data *data = dev->data;
	int ret;

	for (gpio_pin_t pin = 0; pin < STC8_GPIO_NUM; pin++) {
		bool new_value = (value & BIT(pin)) != 0U;

		if ((mask & BIT(pin)) == 0U || new_value == ((data->out & BIT(pin)) != 0U)) {
			continue;
		}

		ret = gpio_stc8_send(dev, pin, new_value, settle);
		if (ret < 0) {
			return ret;
		}

		WRITE_BIT(data->out, pin, new_value);
	}

	return 0;
}

/*
 * After a touch controller reset, wait for it to start before returning to
 * the consumer. Called without the lock, so the other lines stay usable.
 */
static void gpio_stc8_settle(const struct device *dev, bool settle)
{
	const struct gpio_stc8_config *config = dev->config;

	if (settle) {
		k_msleep(config->touch_reset_delay_ms);
	}
}

static int gpio_stc8_pin_configure(const struct device *dev, gpio_pin_t pin, gpio_flags_t flags)
{
	struct gpio_stc8_data *data = dev->data;
	bool settle = false;
	int ret = 0;

	if (pin >= STC8_GPIO_NUM) {
		return -EINVAL;
	}

	/* Output-only lines without any electrical configuration */
	if ((flags & GPIO_INPUT) != 0U || (flags & GPIO_OUTPUT) == 0U ||
	    (flags & (GPIO_SINGLE_ENDED | GPIO_PULL_UP | GPIO_PULL_DOWN)) != 0U) {
		return -ENOTSUP;
	}

	k_mutex_lock(&data->lock, K_FOREVER);

	/* An initial value is always sent, the controller state is unknown. */
	if ((flags & GPIO_OUTPUT_INIT_HIGH) != 0U) {
		WRITE_BIT(data->out, pin, 0);
		ret = gpio_stc8_write(dev, BIT(pin), BIT(pin), &settle);
	} else if ((flags & GPIO_OUTPUT_INIT_LOW) != 0U) {
		WRITE_BIT(data->out, pin, 1);
		ret = gpio_stc8_write(dev, BIT(pin), 0, &settle);
	}

	k_mutex_unlock(&data->lock);
	gpio_stc8_settle(dev, settle);

	return ret;
}

static int gpio_stc8_port_get_raw(const struct device *dev, gpio_port_value_t *value)
{
	struct gpio_stc8_data *data = dev->data;

	k_mutex_lock(&data->lock, K_FOREVER);
	*value = data->out;
	k_mutex_unlock(&data->lock);

	return 0;
}

static int gpio_stc8_port_set_masked_raw(const struct device *dev, gpio_port_pins_t mask,
					 gpio_port_value_t value)
{
	struct gpio_stc8_data *data = dev->data;
	bool settle = false;
	int ret;

	k_mutex_lock(&data->lock, K_FOREVER);
	ret = gpio_stc8_write(dev, mask, value, &settle);
	k_mutex_unlock(&data->lock);
	gpio_stc8_settle(dev, settle);

	return ret;
}

static int gpio_stc8_port_set_bits_raw(const struct device *dev, gpio_port_pins_t pins)
{
	return gpio_stc8_port_set_masked_raw(dev, pins, pins);
}

static int gpio_stc8_port_clear_bits_raw(const struct device *dev, gpio_port_pins_t pins)
{
	return gpio_stc8_port_set_masked_raw(dev, pins, 0);
}

static int gpio_stc8_port_toggle_bits(const struct device *dev, gpio_port_pins_t pins)
{
	struct gpio_stc8_data *data = dev->data;
	bool settle = false;
	int ret;

	k_mutex_lock(&data->lock, K_FOREVER);
	ret = gpio_stc8_write(dev, pins, data->out ^ pins, &settle);
	k_mutex_unlock(&data->lock);
	gpio_stc8_settle(dev, settle);

	return ret;
}

static DEVICE_API(gpio, gpio_stc8_api) = {
	.pin_configure = gpio_stc8_pin_configure,
	.port_get_raw = gpio_stc8_port_get_raw,
	.port_set_masked_raw = gpio_stc8_port_set_masked_raw,
	.port_set_bits_raw = gpio_stc8_port_set_bits_raw,
	.port_clear_bits_raw = gpio_stc8_port_clear_bits_raw,
	.port_toggle_bits = gpio_stc8_port_toggle_bits,
};

static int gpio_stc8_init(const struct device *dev)
{
	const struct gpio_stc8_config *config = dev->config;
	struct gpio_stc8_data *data = dev->data;

	if (!device_is_ready(config->mfd)) {
		LOG_ERR_DEVICE_NOT_READY(config->mfd);
		return -ENODEV;
	}

	k_mutex_init(&data->lock);

	return 0;
}

#define GPIO_STC8_DEFINE(inst)                                                                     \
	BUILD_ASSERT(DT_INST_PROP(inst, ngpios) <= STC8_GPIO_NUM,                                  \
		     "ngpios must be at most 3, the lines of the board controller");               \
                                                                                                   \
	static const struct gpio_stc8_config gpio_stc8_config_##inst = {                           \
		.common = GPIO_COMMON_CONFIG_FROM_DT_INST(inst),                                   \
		.mfd = DEVICE_DT_GET(DT_INST_PARENT(inst)),                                        \
		.touch_reset_delay_ms = DT_INST_PROP(inst, touch_reset_delay_ms),                  \
	};                                                                                         \
                                                                                                   \
	static struct gpio_stc8_data gpio_stc8_data_##inst;                                        \
                                                                                                   \
	DEVICE_DT_INST_DEFINE(inst, gpio_stc8_init, NULL, &gpio_stc8_data_##inst,                  \
			      &gpio_stc8_config_##inst, POST_KERNEL,                               \
			      CONFIG_GPIO_CROWPANEL_ADVANCE_STC8_INIT_PRIORITY, &gpio_stc8_api);

DT_INST_FOREACH_STATUS_OKAY(GPIO_STC8_DEFINE)
