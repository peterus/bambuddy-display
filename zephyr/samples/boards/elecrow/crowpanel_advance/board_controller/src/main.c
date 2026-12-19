/*
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/device.h>
#include <zephyr/drivers/buzzer.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/led.h>
#include <zephyr/init.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(main, LOG_LEVEL_INF);

#define FADE_STEP_MS 20
#define BEEP_MS      80
#define SPEAKER_LINE 1

static const struct led_dt_spec backlight = LED_DT_SPEC_GET(DT_NODELABEL(backlight));
static const struct device *const buzzer = DEVICE_DT_GET(DT_ALIAS(buzzer0));
static const struct device *const board_gpio = DEVICE_DT_GET(DT_NODELABEL(board_ctrl_gpio));
static const struct device *const touch = DEVICE_DT_GET(DT_CHOSEN(zephyr_touch));

static void touch_cb(struct input_event *evt, void *user_data)
{
	static uint16_t x;
	static uint16_t y;
	static bool pressed;
	static bool logged_pressed;

	ARG_UNUSED(user_data);

	switch (evt->code) {
	case INPUT_ABS_X:
		x = evt->value;
		break;
	case INPUT_ABS_Y:
		y = evt->value;
		break;
	case INPUT_BTN_TOUCH:
		pressed = evt->value != 0;
		break;
	default:
		break;
	}

	if (!evt->sync) {
		return;
	}

	/* The controller reports every ~10 ms while touched: log changes only */
	if (pressed != logged_pressed) {
		logged_pressed = pressed;
		LOG_INF("Touch %s at %u, %u", pressed ? "down" : "up", x, y);
	}
}

INPUT_CALLBACK_DEFINE(DEVICE_DT_GET(DT_CHOSEN(zephyr_touch)), touch_cb, NULL);

#ifdef CONFIG_SAMPLE_I2C_SCAN
/* Every address that acknowledges an empty write, as "i2c scan" does */
static void i2c_scan(const char *when)
{
	const struct device *const bus = DEVICE_DT_GET(DT_ALIAS(i2c_0));
	char found[16 * 5 + 1] = "";
	size_t len = 0;

	if (!device_is_ready(bus)) {
		LOG_ERR("I2C scan %s: bus not ready", when);
		return;
	}

	for (uint16_t addr = 0x08; addr <= 0x77; addr++) {
		struct i2c_msg msg = {
			.buf = NULL,
			.len = 0,
			.flags = I2C_MSG_WRITE | I2C_MSG_STOP,
		};

		if (i2c_transfer(bus, &msg, 1, addr) == 0 && len + 6 <= sizeof(found)) {
			len += snprintk(&found[len], sizeof(found) - len, " 0x%02x", addr);
		}
	}

	LOG_INF("I2C scan %s (%lld ms):%s", when, k_uptime_get(), len > 0 ? found : " none");
}

static int i2c_scan_early(void)
{
	i2c_scan("before the drivers");
	return 0;
}

SYS_INIT(i2c_scan_early, POST_KERNEL, CONFIG_SAMPLE_I2C_SCAN_INIT_PRIORITY);
#endif /* CONFIG_SAMPLE_I2C_SCAN */

static bool check_device(const struct device *dev, const char *what)
{
	if (device_is_ready(dev)) {
		return true;
	}

	LOG_ERR("%s (%s) failed to initialize", what, dev->name);
	return false;
}

static int fade(uint8_t from, uint8_t to)
{
	int step = from < to ? 1 : -1;
	int ret;

	for (int value = from; value != to + step; value += step) {
		ret = led_set_brightness_dt(&backlight, value);
		if (ret < 0) {
			return ret;
		}
		k_msleep(FADE_STEP_MS);
	}

	return 0;
}

int main(void)
{
	int ret;
	bool ok;

#ifdef CONFIG_SAMPLE_I2C_SCAN
	i2c_scan("in main");
#endif

	/* Each device on its own, so a log names the one that failed */
	ok = check_device(backlight.dev, "Backlight");
	ok = check_device(buzzer, "Buzzer") && ok;
	ok = check_device(board_gpio, "Board controller GPIO") && ok;
	ok = check_device(touch, "Touch controller") && ok;
	if (!ok) {
		return 0;
	}

	/* The speaker amplifier stays muted, the buzzer has its own driver. */
	ret = gpio_pin_configure(board_gpio, SPEAKER_LINE, GPIO_OUTPUT_INACTIVE);
	if (ret < 0) {
		LOG_ERR("Could not mute the speaker: %d", ret);
	}

	/*
	 * Fade down to the dimmest level and back. Going through 0 (off) would
	 * flash: the controller takes a dimmed level only once it is fully on.
	 */
	ret = fade(LED_BRIGHTNESS_MAX, 1);
	if (ret == 0) {
		ret = fade(1, LED_BRIGHTNESS_MAX);
	}
	if (ret < 0) {
		LOG_ERR("Could not set the backlight: %d", ret);
		return 0;
	}
	LOG_INF("Backlight fade done");

	ret = buzzer_beep(buzzer, BEEP_MS);
	if (ret < 0) {
		LOG_ERR("Could not beep: %d", ret);
	}

	LOG_INF("Touch the screen");

	return 0;
}
