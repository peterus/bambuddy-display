/*
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT elecrow_crowpanel_advance_stc8

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/mfd/crowpanel_advance_stc8.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(mfd_crowpanel_advance_stc8, CONFIG_MFD_LOG_LEVEL);

/* Recovery sequence of the vendor firmware */
#define STC8_RECOVERY_ASSERT_MS  120
#define STC8_RECOVERY_RELEASE_MS 100
#define STC8_PROBE_ATTEMPTS      3
/* Probe interval while the controller may still be starting */
#define STC8_STARTUP_POLL_MS     10

struct mfd_stc8_config {
	struct i2c_dt_spec i2c;
	struct gpio_dt_spec recovery_gpio;
	uint16_t startup_timeout_ms;
};

int mfd_crowpanel_advance_stc8_send(const struct device *dev, uint8_t cmd)
{
	const struct mfd_stc8_config *config = dev->config;

	return i2c_write_dt(&config->i2c, &cmd, sizeof(cmd));
}

/*
 * The controller does not answer while the touch controller holds the bus or
 * before it has started. The vendor firmware then asks it to reset the touch
 * controller and pulls the touch interrupt line low for a while.
 */
static int mfd_stc8_recover(const struct device *dev)
{
	const struct mfd_stc8_config *config = dev->config;
	int ret;

	(void)mfd_crowpanel_advance_stc8_send(dev, CROWPANEL_ADVANCE_STC8_TOUCH_RESET);

	if (config->recovery_gpio.port != NULL) {
		ret = gpio_pin_configure_dt(&config->recovery_gpio, GPIO_OUTPUT_ACTIVE);
		if (ret < 0) {
			return ret;
		}

		k_msleep(STC8_RECOVERY_ASSERT_MS);

		ret = gpio_pin_configure_dt(&config->recovery_gpio, GPIO_INPUT);
		if (ret < 0) {
			return ret;
		}
	}

	k_msleep(STC8_RECOVERY_RELEASE_MS);

	return 0;
}

static int mfd_stc8_init(const struct device *dev)
{
	const struct mfd_stc8_config *config = dev->config;
	int ret;

	if (!i2c_is_ready_dt(&config->i2c)) {
		LOG_ERR_DEVICE_NOT_READY(config->i2c.bus);
		return -ENODEV;
	}

	if (config->recovery_gpio.port != NULL && !gpio_is_ready_dt(&config->recovery_gpio)) {
		LOG_ERR_DEVICE_NOT_READY(config->recovery_gpio.port);
		return -ENODEV;
	}

	/*
	 * The controller cannot be read, so it is probed with a command that
	 * is harmless at boot: buzzer off. It starts later than the ESP32-S3
	 * after power-up, so it gets startup-timeout-ms (counted from boot)
	 * before a missing answer is treated as a fault.
	 */
	ret = mfd_crowpanel_advance_stc8_send(dev, CROWPANEL_ADVANCE_STC8_BUZZER_OFF);
	while (ret != 0 && k_uptime_get() < config->startup_timeout_ms) {
		LOG_DBG("No answer yet (%d)", ret);
		k_msleep(STC8_STARTUP_POLL_MS);
		ret = mfd_crowpanel_advance_stc8_send(dev, CROWPANEL_ADVANCE_STC8_BUZZER_OFF);
	}

	/* Still silent: the vendor's recovery before each further attempt */
	for (int attempt = 1; ret != 0 && attempt < STC8_PROBE_ATTEMPTS; attempt++) {
		LOG_WRN("No answer (%d), recovering", ret);

		ret = mfd_stc8_recover(dev);
		if (ret < 0) {
			LOG_ERR("Recovery failed: %d", ret);
			return ret;
		}

		ret = mfd_crowpanel_advance_stc8_send(dev, CROWPANEL_ADVANCE_STC8_BUZZER_OFF);
	}

	if (ret == 0) {
		return 0;
	}

	LOG_ERR("Board controller does not answer: %d", ret);

	return ret;
}

/* The recovery line is only driven with GPIO support */
#define MFD_STC8_RECOVERY_GPIO(inst)                                                               \
	COND_CODE_1(CONFIG_GPIO, (GPIO_DT_SPEC_INST_GET_OR(inst, recovery_gpios, {0})), ({0}))

#define MFD_STC8_DEFINE(inst)                                                                      \
	static const struct mfd_stc8_config mfd_stc8_config_##inst = {                             \
		.i2c = I2C_DT_SPEC_INST_GET(inst),                                                 \
		.recovery_gpio = MFD_STC8_RECOVERY_GPIO(inst),                                     \
		.startup_timeout_ms = DT_INST_PROP(inst, startup_timeout_ms),                      \
	};                                                                                         \
                                                                                                   \
	DEVICE_DT_INST_DEFINE(inst, mfd_stc8_init, NULL, NULL, &mfd_stc8_config_##inst,            \
			      POST_KERNEL, CONFIG_MFD_INIT_PRIORITY, NULL);

DT_INST_FOREACH_STATUS_OKAY(MFD_STC8_DEFINE)
