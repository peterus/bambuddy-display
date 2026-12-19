/*
 * Tests of the Elecrow CrowPanel Advance board controller drivers (MFD,
 * GPIO and LED children) against an I2C emulator that records every
 * command byte.
 *
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/drivers/emul.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/gpio/gpio_emul.h>
#include <zephyr/drivers/led.h>
#include <zephyr/drivers/mfd/crowpanel_advance_stc8.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include <zephyr/ztest.h>

#include "emul_crowpanel_advance_stc8.h"

#define BRIGHTEST CROWPANEL_ADVANCE_STC8_BACKLIGHT_BRIGHTEST
#define DIMMEST   CROWPANEL_ADVANCE_STC8_BACKLIGHT_DIMMEST
#define BL_OFF    CROWPANEL_ADVANCE_STC8_BACKLIGHT_OFF
#define BUZ_ON    CROWPANEL_ADVANCE_STC8_BUZZER_ON
#define BUZ_OFF   CROWPANEL_ADVANCE_STC8_BUZZER_OFF
#define SPK_ON    CROWPANEL_ADVANCE_STC8_SPEAKER_ON
#define SPK_OFF   CROWPANEL_ADVANCE_STC8_SPEAKER_OFF
#define TOUCH_RST CROWPANEL_ADVANCE_STC8_TOUCH_RESET

/* Lines of the GPIO child */
#define PIN_BUZZER  0
#define PIN_SPEAKER 1
#define PIN_TOUCH   2

/* Timing of the recovery sequence (vendor firmware) */
#define RECOVERY_ASSERT_MS  120
#define RECOVERY_RELEASE_MS 100

static const struct device *const mfd = DEVICE_DT_GET(DT_NODELABEL(stc8));
static const struct device *const gpio = DEVICE_DT_GET(DT_NODELABEL(stc8_gpio));
static const struct device *const leds = DEVICE_DT_GET(DT_NODELABEL(stc8_leds));
static const struct device *const mfd_recovery = DEVICE_DT_GET(DT_NODELABEL(stc8_recovery));
static const struct device *const mfd_no_line = DEVICE_DT_GET(DT_NODELABEL(stc8_no_line));
static const struct device *const mfd_startup = DEVICE_DT_GET(DT_NODELABEL(stc8_startup));
static const struct device *const mfd_window = DEVICE_DT_GET(DT_NODELABEL(stc8_window));

static const struct emul *const emul = EMUL_DT_GET(DT_NODELABEL(stc8));
static const struct emul *const emul_recovery = EMUL_DT_GET(DT_NODELABEL(stc8_recovery));
static const struct emul *const emul_no_line = EMUL_DT_GET(DT_NODELABEL(stc8_no_line));
static const struct emul *const emul_startup = EMUL_DT_GET(DT_NODELABEL(stc8_startup));
static const struct emul *const emul_window = EMUL_DT_GET(DT_NODELABEL(stc8_window));

static const struct gpio_dt_spec recovery_line =
	GPIO_DT_SPEC_GET(DT_NODELABEL(stc8_recovery), recovery_gpios);

/* An expected command and whether the emulator acknowledged it */
struct cmd {
	uint8_t cmd;
	bool acked;
};

#define ACK(c) {.cmd = (c), .acked = true}
#define NAK(c) {.cmd = (c), .acked = false}

static void check_log(const struct emul *target, const struct cmd *expected, size_t n, int line)
{
	size_t count = stc8_emul_count(target);

	for (size_t i = 0; i < MIN(count, n); i++) {
		const struct stc8_emul_entry *e = stc8_emul_entry(target, i);

		zassert_equal(e->cmd, expected[i].cmd, "line %d: command %zu is %u, expected %u",
			      line, i, e->cmd, expected[i].cmd);
		zassert_equal(e->acked, expected[i].acked, "line %d: command %zu (%u) acked %d",
			      line, i, e->cmd, e->acked);
	}
	zassert_equal(count, n, "line %d: %zu commands sent, expected %zu", line, count, n);
}

/* Asserts the commands sent since the last check, then forgets them. */
#define EXPECT(target, ...)                                                                        \
	do {                                                                                       \
		static const struct cmd exp_[] = {__VA_ARGS__};                                    \
		check_log(target, exp_, ARRAY_SIZE(exp_), __LINE__);                               \
		stc8_emul_clear(target);                                                           \
	} while (0)

#define EXPECT_NOTHING(target)                                                                     \
	do {                                                                                       \
		check_log(target, NULL, 0, __LINE__);                                              \
		stc8_emul_clear(target);                                                           \
	} while (0)

/* --- Boot -------------------------------------------------------------------- */

/* What the drivers sent at boot, saved before any test clears the log */
static struct stc8_emul_entry boot_log[8];
static size_t boot_count;
static gpio_flags_t boot_recovery_flags;

static int save_boot_log(void)
{
	boot_count = MIN(stc8_emul_count(emul), ARRAY_SIZE(boot_log));
	for (size_t i = 0; i < boot_count; i++) {
		boot_log[i] = *stc8_emul_entry(emul, i);
	}
	(void)gpio_emul_flags_get(DEVICE_DT_GET(DT_NODELABEL(gpio0)), 1, &boot_recovery_flags);

	return 0;
}

SYS_INIT(save_boot_log, APPLICATION, 0);

/* --- Recovery line sampler ----------------------------------------------------- */

enum line_state {
	LINE_RELEASED, /* not an output */
	LINE_LOW,      /* driven low (asserted, the line is active low) */
	LINE_HIGH,     /* driven high */
};

struct line_sample {
	int64_t uptime_ms;
	enum line_state state;
};

static struct line_sample samples[1024];
static size_t sample_count;

static enum line_state line_state(void)
{
	gpio_flags_t flags = 0;

	(void)gpio_emul_flags_get(recovery_line.port, recovery_line.pin, &flags);
	if ((flags & GPIO_OUTPUT) == 0U) {
		return LINE_RELEASED;
	}

	return gpio_emul_output_get(recovery_line.port, recovery_line.pin) ? LINE_HIGH : LINE_LOW;
}

static void sample_line(struct k_timer *timer)
{
	ARG_UNUSED(timer);

	if (sample_count < ARRAY_SIZE(samples)) {
		samples[sample_count++] = (struct line_sample){
			.uptime_ms = k_uptime_get(),
			.state = line_state(),
		};
	}
}

K_TIMER_DEFINE(sampler, sample_line, NULL);

static void sampler_start(void)
{
	sample_count = 0;
	k_timer_start(&sampler, K_TICKS(1), K_TICKS(1));
}

static void sampler_stop(void)
{
	k_timer_stop(&sampler);
}

/*
 * Checks one recovery between the failed probe at fail_ms (and the touch
 * reset sent with it) and the next probe at retry_ms: the line is asserted
 * right away for RECOVERY_ASSERT_MS and released RECOVERY_RELEASE_MS before
 * the next probe.
 */
static void check_recovery_pulse(int64_t fail_ms, int64_t retry_ms)
{
	const int64_t tick_ms = MAX(1, k_ticks_to_ms_ceil64(1));
	int64_t first_low = -1;
	int64_t last_low = -1;

	zassert_true(retry_ms - fail_ms >= RECOVERY_ASSERT_MS + RECOVERY_RELEASE_MS,
		     "next probe after %lld ms", retry_ms - fail_ms);
	zassert_true(retry_ms - fail_ms <= RECOVERY_ASSERT_MS + RECOVERY_RELEASE_MS + 4 * tick_ms,
		     "next probe after %lld ms", retry_ms - fail_ms);

	for (size_t i = 0; i < sample_count; i++) {
		const struct line_sample *s = &samples[i];

		if (s->uptime_ms <= fail_ms || s->uptime_ms >= retry_ms) {
			continue;
		}
		zassert_not_equal(s->state, LINE_HIGH, "line driven inactive at %lld ms",
				  s->uptime_ms - fail_ms);
		if (s->state == LINE_LOW) {
			if (first_low < 0) {
				first_low = s->uptime_ms;
			} else {
				zassert_equal(s->uptime_ms - last_low, tick_ms,
					      "line released in between at %lld ms",
					      last_low - fail_ms);
			}
			last_low = s->uptime_ms;
		}
	}

	zassert_true(first_low >= 0, "line never asserted");
	/* The first sample may come a tick late */
	zassert_true(first_low - fail_ms <= 2 * tick_ms, "line asserted %lld ms after the failure",
		     first_low - fail_ms);
	/* Asserted from fail_ms to last_low + less than a tick */
	zassert_true(last_low + tick_ms - fail_ms >= RECOVERY_ASSERT_MS, "asserted for %lld ms",
		     last_low + tick_ms - fail_ms);
	zassert_true(last_low - fail_ms <= RECOVERY_ASSERT_MS + 2 * tick_ms, "asserted for %lld ms",
		     last_low - fail_ms);
	zassert_true(retry_ms - last_low >= RECOVERY_RELEASE_MS, "released %lld ms before probe",
		     retry_ms - last_low);
}

static int64_t log_ms(const struct emul *target, size_t idx)
{
	return stc8_emul_entry(target, idx)->uptime_ms;
}

/* --- MFD ---------------------------------------------------------------------- */

static void mfd_before(void *fixture)
{
	ARG_UNUSED(fixture);

	stc8_emul_clear(emul);
	stc8_emul_clear(emul_recovery);
	stc8_emul_clear(emul_no_line);
	stc8_emul_clear(emul_startup);
	stc8_emul_clear(emul_window);
}

static void common_after(void *fixture)
{
	ARG_UNUSED(fixture);

	zassert_equal(stc8_emul_malformed(emul), 0, "a transfer was not a single-byte write");
	zassert_equal(stc8_emul_malformed(emul_recovery), 0);
	zassert_equal(stc8_emul_malformed(emul_no_line), 0);
	zassert_equal(stc8_emul_malformed(emul_startup), 0);
	zassert_equal(stc8_emul_malformed(emul_window), 0);
	stc8_emul_nak(emul, 0, 0);
}

ZTEST(crowpanel_advance_stc8_mfd, test_boot)
{
	/* Probe with "buzzer off", then the LED child's default brightness (100) */
	static const struct cmd expected[] = {ACK(BUZ_OFF), ACK(BRIGHTEST)};

	zassert_true(device_is_ready(mfd));
	zassert_true(device_is_ready(gpio));
	zassert_true(device_is_ready(leds));
	zassert_false(device_is_ready(mfd_recovery), "deferred");
	zassert_false(device_is_ready(mfd_no_line), "deferred");
	zassert_false(device_is_ready(mfd_startup), "deferred");
	zassert_false(device_is_ready(mfd_window), "deferred");

	zassert_equal(boot_count, ARRAY_SIZE(expected), "%zu commands at boot", boot_count);
	for (size_t i = 0; i < boot_count; i++) {
		zassert_equal(boot_log[i].cmd, expected[i].cmd, "boot command %zu: %u", i,
			      boot_log[i].cmd);
		zassert_true(boot_log[i].acked);
	}

	/* The recovery line is left alone when the controller answers */
	zassert_equal(boot_recovery_flags & GPIO_OUTPUT, 0, "flags 0x%x", boot_recovery_flags);
}

ZTEST(crowpanel_advance_stc8_mfd, test_send)
{
	zassert_ok(mfd_crowpanel_advance_stc8_send(mfd, 0x42));
	EXPECT(emul, ACK(0x42));

	stc8_emul_nak(emul, 0, 1);
	zassert_equal(mfd_crowpanel_advance_stc8_send(mfd, BUZ_ON), -EIO);
	EXPECT(emul, NAK(BUZ_ON));
}

ZTEST(crowpanel_advance_stc8_mfd, test_probe_recovery_with_line)
{
	gpio_flags_t flags;
	int ret;

	/* Every attempt fails: three probes with two recoveries in between */
	stc8_emul_nak(emul_recovery, 0, 5);
	sampler_start();
	ret = device_init(mfd_recovery);
	sampler_stop();

	zassert_equal(ret, -EIO, "init returned %d", ret);
	zassert_false(device_is_ready(mfd_recovery));
	zassert_equal(stc8_emul_count(emul_recovery), 5);
	zassert_equal(log_ms(emul_recovery, 1), log_ms(emul_recovery, 0),
		      "touch reset right after the failed probe");
	check_recovery_pulse(log_ms(emul_recovery, 1), log_ms(emul_recovery, 2));
	check_recovery_pulse(log_ms(emul_recovery, 3), log_ms(emul_recovery, 4));
	EXPECT(emul_recovery, NAK(BUZ_OFF), NAK(TOUCH_RST), NAK(BUZ_OFF), NAK(TOUCH_RST),
	       NAK(BUZ_OFF));
	zassert_equal(line_state(), LINE_RELEASED);

	/* A failed init can be retried; one failed probe is recovered */
	stc8_emul_nak(emul_recovery, 0, 1);
	sampler_start();
	ret = device_init(mfd_recovery);
	sampler_stop();

	zassert_ok(ret);
	zassert_true(device_is_ready(mfd_recovery));
	check_recovery_pulse(log_ms(emul_recovery, 1), log_ms(emul_recovery, 2));
	EXPECT(emul_recovery, NAK(BUZ_OFF), ACK(TOUCH_RST), ACK(BUZ_OFF));

	/* Released to an input, as configured: flags of the line */
	zassert_ok(gpio_emul_flags_get(recovery_line.port, recovery_line.pin, &flags));
	zassert_equal(flags & (GPIO_INPUT | GPIO_OUTPUT), GPIO_INPUT, "flags 0x%x", flags);

	zassert_equal(device_init(mfd_recovery), -EALREADY);
	EXPECT_NOTHING(emul_recovery);
}

ZTEST(crowpanel_advance_stc8_mfd, test_probe_recovery_without_line)
{
	int ret;

	stc8_emul_nak(emul_no_line, 0, 5);
	ret = device_init(mfd_no_line);

	zassert_equal(ret, -EIO, "init returned %d", ret);
	zassert_false(device_is_ready(mfd_no_line));
	/* Without a line only the release wait is left */
	for (size_t i = 1; i < 5; i += 2) {
		int64_t wait = log_ms(emul_no_line, i + 1) - log_ms(emul_no_line, i);

		zassert_true(wait >= RECOVERY_RELEASE_MS && wait < RECOVERY_ASSERT_MS,
			     "waited %lld ms", wait);
	}
	EXPECT(emul_no_line, NAK(BUZ_OFF), NAK(TOUCH_RST), NAK(BUZ_OFF), NAK(TOUCH_RST),
	       NAK(BUZ_OFF));

	/* Answering at once: a single probe */
	zassert_ok(device_init(mfd_no_line));
	zassert_true(device_is_ready(mfd_no_line));
	EXPECT(emul_no_line, ACK(BUZ_OFF));
}

ZTEST(crowpanel_advance_stc8_mfd, test_probe_waits_for_startup)
{
	gpio_flags_t flags;
	int64_t t0;

	/*
	 * A controller that is still starting: within startup-timeout-ms the
	 * probe is repeated every 10 ms, without the recovery sequence.
	 */
	stc8_emul_nak(emul_startup, 0, 5);
	t0 = k_uptime_get();
	zassert_ok(device_init(mfd_startup));
	zassert_true(k_uptime_get() - t0 >= 5 * 10, "returned after %lld ms", k_uptime_get() - t0);
	zassert_true(k_uptime_get() - t0 < 5 * 10 + 50, "returned after %lld ms",
		     k_uptime_get() - t0);
	zassert_equal(stc8_emul_count(emul_startup), 6);
	for (size_t i = 1; i < 6; i++) {
		zassert_true(log_ms(emul_startup, i) - log_ms(emul_startup, i - 1) >= 10,
			     "probe %zu after %lld ms", i,
			     log_ms(emul_startup, i) - log_ms(emul_startup, i - 1));
	}
	EXPECT(emul_startup, NAK(BUZ_OFF), NAK(BUZ_OFF), NAK(BUZ_OFF), NAK(BUZ_OFF), NAK(BUZ_OFF),
	       ACK(BUZ_OFF));

	/* The recovery line was never driven */
	zassert_ok(gpio_emul_flags_get(DEVICE_DT_GET(DT_NODELABEL(gpio0)), 4, &flags));
	zassert_equal(flags & GPIO_OUTPUT, 0, "flags 0x%x", flags);
}

ZTEST(crowpanel_advance_stc8_mfd, test_probe_window_then_recovery)
{
	const int64_t window_ms = DT_PROP(DT_NODELABEL(stc8_window), startup_timeout_ms);
	const struct stc8_emul_entry *e;
	size_t n;

	/*
	 * Silent past the end of the start-up window: the probe that fails at
	 * or after the end counts as the first attempt, then two recoveries
	 * with a probe each, and the init fails.
	 */
	zassume_true(k_uptime_get() < window_ms - 25, "test started too late");
	stc8_emul_nak(emul_window, 0, 1000);
	k_sleep(K_TIMEOUT_ABS_MS(window_ms - 25));
	zassert_equal(device_init(mfd_window), -EIO);

	n = stc8_emul_count(emul_window);
	zassert_true(n >= 2 + 4, "%zu commands", n);
	for (size_t i = 0; i < n - 4; i++) {
		e = stc8_emul_entry(emul_window, i);
		zassert_equal(e->cmd, BUZ_OFF, "command %zu: %u", i, e->cmd);
		zassert_false(e->acked);
	}
	/* Some probes inside the window, the last one at or after its end */
	zassert_true(stc8_emul_entry(emul_window, 0)->uptime_ms < window_ms);
	zassert_true(stc8_emul_entry(emul_window, n - 5)->uptime_ms >= window_ms, "%lld ms",
		     stc8_emul_entry(emul_window, n - 5)->uptime_ms);
	zassert_equal(stc8_emul_entry(emul_window, n - 4)->cmd, TOUCH_RST);
	zassert_equal(stc8_emul_entry(emul_window, n - 3)->cmd, BUZ_OFF);
	zassert_equal(stc8_emul_entry(emul_window, n - 2)->cmd, TOUCH_RST);
	zassert_equal(stc8_emul_entry(emul_window, n - 1)->cmd, BUZ_OFF);
	stc8_emul_clear(emul_window);
}

ZTEST_SUITE(crowpanel_advance_stc8_mfd, NULL, NULL, mfd_before, common_after, NULL);

/* --- GPIO --------------------------------------------------------------------- */

static void gpio_before(void *fixture)
{
	ARG_UNUSED(fixture);

	/* All lines inactive (the touch reset release sends a reset pulse) */
	stc8_emul_nak(emul, 0, 0);
	zassert_ok(gpio_pin_configure(gpio, PIN_BUZZER, GPIO_OUTPUT_INACTIVE));
	zassert_ok(gpio_pin_configure(gpio, PIN_SPEAKER, GPIO_OUTPUT_INACTIVE));
	zassert_ok(gpio_pin_configure(gpio, PIN_TOUCH, GPIO_OUTPUT_INACTIVE));
	stc8_emul_clear(emul);
}

ZTEST(crowpanel_advance_stc8_gpio, test_configure_sends_initial_value)
{
	/* The controller state is unknown: an initial value is always sent */
	zassert_ok(gpio_pin_configure(gpio, PIN_BUZZER, GPIO_OUTPUT_ACTIVE));
	EXPECT(emul, ACK(BUZ_ON));
	zassert_ok(gpio_pin_configure(gpio, PIN_BUZZER, GPIO_OUTPUT_ACTIVE));
	EXPECT(emul, ACK(BUZ_ON));
	zassert_ok(gpio_pin_configure(gpio, PIN_BUZZER, GPIO_OUTPUT_INACTIVE));
	EXPECT(emul, ACK(BUZ_OFF));
	zassert_ok(gpio_pin_configure(gpio, PIN_BUZZER, GPIO_OUTPUT_INACTIVE));
	EXPECT(emul, ACK(BUZ_OFF));

	zassert_ok(gpio_pin_configure(gpio, PIN_SPEAKER, GPIO_OUTPUT_ACTIVE));
	EXPECT(emul, ACK(SPK_ON));
	zassert_ok(gpio_pin_configure(gpio, PIN_SPEAKER, GPIO_OUTPUT_INACTIVE));
	EXPECT(emul, ACK(SPK_OFF));

	/* Touch reset: asserting is a no-op, releasing sends the pulse */
	zassert_ok(gpio_pin_configure(gpio, PIN_TOUCH, GPIO_OUTPUT_ACTIVE));
	EXPECT_NOTHING(emul);
	zassert_ok(gpio_pin_configure(gpio, PIN_TOUCH, GPIO_OUTPUT_INACTIVE));
	EXPECT(emul, ACK(TOUCH_RST));

	/* Output without an initial value sends nothing */
	zassert_ok(gpio_pin_configure(gpio, PIN_BUZZER, GPIO_OUTPUT));
	EXPECT_NOTHING(emul);
}

ZTEST(crowpanel_advance_stc8_gpio, test_configure_unsupported)
{
	zassert_equal(gpio_pin_configure(gpio, PIN_BUZZER, GPIO_INPUT), -ENOTSUP);
	zassert_equal(gpio_pin_configure(gpio, PIN_BUZZER, GPIO_DISCONNECTED), -ENOTSUP);
	zassert_equal(gpio_pin_configure(gpio, PIN_BUZZER, GPIO_OUTPUT_ACTIVE | GPIO_PULL_UP),
		      -ENOTSUP);
	zassert_equal(gpio_pin_configure(gpio, PIN_BUZZER, GPIO_OUTPUT_ACTIVE | GPIO_PULL_DOWN),
		      -ENOTSUP);
	zassert_equal(gpio_pin_configure(gpio, PIN_SPEAKER, GPIO_OUTPUT_ACTIVE | GPIO_OPEN_DRAIN),
		      -ENOTSUP);
	EXPECT_NOTHING(emul);
}

ZTEST(crowpanel_advance_stc8_gpio, test_set_sends_changes_only)
{
	zassert_ok(gpio_pin_set(gpio, PIN_BUZZER, 1));
	EXPECT(emul, ACK(BUZ_ON));
	zassert_equal(gpio_pin_get(gpio, PIN_BUZZER), 1);
	zassert_ok(gpio_pin_set(gpio, PIN_BUZZER, 1));
	EXPECT_NOTHING(emul);
	zassert_ok(gpio_pin_set(gpio, PIN_BUZZER, 0));
	EXPECT(emul, ACK(BUZ_OFF));
	zassert_equal(gpio_pin_get(gpio, PIN_BUZZER), 0);
	zassert_ok(gpio_pin_set(gpio, PIN_BUZZER, 0));
	EXPECT_NOTHING(emul);

	zassert_ok(gpio_pin_set(gpio, PIN_SPEAKER, 1));
	EXPECT(emul, ACK(SPK_ON));
	zassert_ok(gpio_pin_set(gpio, PIN_SPEAKER, 1));
	EXPECT_NOTHING(emul);
	zassert_ok(gpio_pin_set(gpio, PIN_SPEAKER, 0));
	EXPECT(emul, ACK(SPK_OFF));
}

ZTEST(crowpanel_advance_stc8_gpio, test_toggle)
{
	zassert_ok(gpio_pin_toggle(gpio, PIN_BUZZER));
	EXPECT(emul, ACK(BUZ_ON));
	zassert_ok(gpio_pin_toggle(gpio, PIN_BUZZER));
	EXPECT(emul, ACK(BUZ_OFF));
	zassert_ok(gpio_pin_toggle(gpio, PIN_SPEAKER));
	EXPECT(emul, ACK(SPK_ON));
	zassert_ok(gpio_port_toggle_bits(gpio, BIT(PIN_BUZZER) | BIT(PIN_SPEAKER)));
	EXPECT(emul, ACK(BUZ_ON), ACK(SPK_OFF));
}

ZTEST(crowpanel_advance_stc8_gpio, test_touch_reset_on_release)
{
	int64_t t0;

	/* Asserting sends nothing: the controller cannot hold the reset */
	zassert_ok(gpio_pin_set(gpio, PIN_TOUCH, 1));
	EXPECT_NOTHING(emul);
	zassert_equal(gpio_pin_get(gpio, PIN_TOUCH), 1);
	zassert_ok(gpio_pin_set(gpio, PIN_TOUCH, 1));
	EXPECT_NOTHING(emul);

	/* Releasing sends the pulse and returns after touch-reset-delay-ms */
	t0 = k_uptime_get();
	zassert_ok(gpio_pin_set(gpio, PIN_TOUCH, 0));
	EXPECT(emul, ACK(TOUCH_RST));
	zassert_true(k_uptime_get() - t0 >= 30, "returned after %lld ms", k_uptime_get() - t0);
	zassert_true(k_uptime_get() - t0 < 30 + 10, "returned after %lld ms", k_uptime_get() - t0);
	zassert_equal(gpio_pin_get(gpio, PIN_TOUCH), 0);
	zassert_ok(gpio_pin_set(gpio, PIN_TOUCH, 0));
	EXPECT_NOTHING(emul);
}

ZTEST(crowpanel_advance_stc8_gpio, test_port_writes_in_pin_order)
{
	gpio_port_value_t raw;

	zassert_ok(gpio_port_set_bits_raw(gpio, BIT_MASK(3)));
	EXPECT(emul, ACK(BUZ_ON), ACK(SPK_ON));
	zassert_ok(gpio_port_get_raw(gpio, &raw));
	zassert_equal(raw, BIT_MASK(3));

	zassert_ok(gpio_port_clear_bits_raw(gpio, BIT_MASK(3)));
	EXPECT(emul, ACK(BUZ_OFF), ACK(SPK_OFF), ACK(TOUCH_RST));

	/* Only lines in the mask whose value changes */
	zassert_ok(gpio_port_set_masked_raw(gpio, BIT(PIN_BUZZER) | BIT(PIN_SPEAKER),
					    BIT(PIN_SPEAKER) | BIT(PIN_TOUCH)));
	EXPECT(emul, ACK(SPK_ON));
	zassert_ok(gpio_port_get_raw(gpio, &raw));
	zassert_equal(raw, BIT(PIN_SPEAKER));
}

ZTEST(crowpanel_advance_stc8_gpio, test_nak_keeps_state)
{
	gpio_port_value_t raw;

	stc8_emul_nak(emul, 0, 1);
	zassert_equal(gpio_pin_set(gpio, PIN_BUZZER, 1), -EIO);
	EXPECT(emul, NAK(BUZ_ON));
	zassert_equal(gpio_pin_get(gpio, PIN_BUZZER), 0);
	/* Not taken as set, so it is sent again */
	zassert_ok(gpio_pin_set(gpio, PIN_BUZZER, 1));
	EXPECT(emul, ACK(BUZ_ON));

	/* A port write stops at the first failing line, earlier lines stay set */
	stc8_emul_nak(emul, 1, 1);
	zassert_equal(
		gpio_port_set_masked_raw(gpio, BIT_MASK(3), BIT(PIN_SPEAKER) | BIT(PIN_TOUCH)),
		-EIO);
	EXPECT(emul, ACK(BUZ_OFF), NAK(SPK_ON));
	zassert_ok(gpio_port_get_raw(gpio, &raw));
	zassert_equal(raw, 0, "raw 0x%x", raw);

	/*
	 * A failed release leaves the touch reset asserted (the touch
	 * controller may not have been reset) and sends it again next time.
	 */
	stc8_emul_nak(emul, 0, 1);
	zassert_equal(gpio_pin_configure(gpio, PIN_TOUCH, GPIO_OUTPUT_INACTIVE), -EIO);
	EXPECT(emul, NAK(TOUCH_RST));
	zassert_equal(gpio_pin_get(gpio, PIN_TOUCH), 1);
	zassert_ok(gpio_pin_set(gpio, PIN_TOUCH, 0));
	EXPECT(emul, ACK(TOUCH_RST));
}

ZTEST_SUITE(crowpanel_advance_stc8_gpio, NULL, NULL, gpio_before, common_after, NULL);

/* --- LED ---------------------------------------------------------------------- */

static void led_before(void *fixture)
{
	ARG_UNUSED(fixture);

	/* Backlight off */
	stc8_emul_nak(emul, 0, 0);
	zassert_ok(led_set_brightness(leds, 0, 0));
	stc8_emul_clear(emul);
}

ZTEST(crowpanel_advance_stc8_led, test_full_from_off)
{
	zassert_ok(led_set_brightness(leds, 0, 100));
	EXPECT(emul, ACK(BRIGHTEST));
}

ZTEST(crowpanel_advance_stc8_led, test_dim_from_off)
{
	/* The controller takes a dimmed level only once the backlight is on */
	zassert_ok(led_set_brightness(leds, 0, 1));
	EXPECT(emul, ACK(BRIGHTEST), ACK(DIMMEST));
	zassert_ok(led_set_brightness(leds, 0, 50));
	EXPECT(emul, ACK(123));
	zassert_ok(led_set_brightness(leds, 0, 50));
	EXPECT(emul, ACK(123));
}

ZTEST(crowpanel_advance_stc8_led, test_off)
{
	zassert_ok(led_set_brightness(leds, 0, 0));
	EXPECT(emul, ACK(BL_OFF));
	zassert_ok(led_set_brightness(leds, 0, 50));
	EXPECT(emul, ACK(BRIGHTEST), ACK(123));
	zassert_ok(led_set_brightness(leds, 0, 0));
	EXPECT(emul, ACK(BL_OFF));
	/* Dimming again after off starts from full */
	zassert_ok(led_set_brightness(leds, 0, 50));
	EXPECT(emul, ACK(BRIGHTEST), ACK(123));
}

ZTEST(crowpanel_advance_stc8_led, test_on_off_api)
{
	zassert_ok(led_on(leds, 0));
	EXPECT(emul, ACK(BRIGHTEST));
	zassert_ok(led_off(leds, 0));
	EXPECT(emul, ACK(BL_OFF));
}

ZTEST(crowpanel_advance_stc8_led, test_level_mapping)
{
	/* (100 - value) * 244 / 99, rounded to the closest level */
	static const struct {
		uint8_t value;
		uint8_t level;
	} spots[] = {{1, 244}, {2, 242}, {10, 222}, {50, 123}, {51, 121},
		     {75, 62}, {90, 25}, {99, 2},   {100, 0}};
	int prev = DIMMEST + 1;

	zassert_ok(led_set_brightness(leds, 0, 100));
	stc8_emul_clear(emul);

	for (uint8_t v = 1; v <= 100; v++) {
		const struct stc8_emul_entry *e;

		zassert_ok(led_set_brightness(leds, 0, v));
		zassert_equal(stc8_emul_count(emul), 1, "value %u: %zu commands", v,
			      stc8_emul_count(emul));
		e = stc8_emul_entry(emul, 0);
		zassert_true(e->cmd < prev, "value %u: level %u not below %d", v, e->cmd, prev);
		for (size_t i = 0; i < ARRAY_SIZE(spots); i++) {
			if (spots[i].value == v) {
				zassert_equal(e->cmd, spots[i].level, "value %u: level %u", v,
					      e->cmd);
			}
		}
		prev = e->cmd;
		stc8_emul_clear(emul);
	}
	zassert_equal(prev, BRIGHTEST);
}

ZTEST(crowpanel_advance_stc8_led, test_out_of_range)
{
	zassert_equal(led_set_brightness(leds, 0, 101), -EINVAL);
	zassert_equal(led_set_brightness(leds, 0, 255), -EINVAL);
	zassert_equal(led_set_brightness(leds, 1, 50), -EINVAL);
	EXPECT_NOTHING(emul);
}

ZTEST(crowpanel_advance_stc8_led, test_nak_on_from_off)
{
	/* Switching on fails: still off, so the next level is preceded by full */
	stc8_emul_nak(emul, 0, 1);
	zassert_equal(led_set_brightness(leds, 0, 50), -EIO);
	EXPECT(emul, NAK(BRIGHTEST));
	zassert_ok(led_set_brightness(leds, 0, 50));
	EXPECT(emul, ACK(BRIGHTEST), ACK(123));
}

ZTEST(crowpanel_advance_stc8_led, test_nak_level_after_on)
{
	/* Switched on but the level failed: not taken as on either */
	stc8_emul_nak(emul, 1, 1);
	zassert_equal(led_set_brightness(leds, 0, 50), -EIO);
	EXPECT(emul, ACK(BRIGHTEST), NAK(123));
	zassert_ok(led_set_brightness(leds, 0, 50));
	EXPECT(emul, ACK(BRIGHTEST), ACK(123));
}

ZTEST(crowpanel_advance_stc8_led, test_nak_off_keeps_on)
{
	zassert_ok(led_set_brightness(leds, 0, 100));
	EXPECT(emul, ACK(BRIGHTEST));
	stc8_emul_nak(emul, 0, 1);
	zassert_equal(led_set_brightness(leds, 0, 0), -EIO);
	EXPECT(emul, NAK(BL_OFF));
	/* Still on: dimming needs no switch-on first */
	zassert_ok(led_set_brightness(leds, 0, 50));
	EXPECT(emul, ACK(123));
}

ZTEST_SUITE(crowpanel_advance_stc8_led, NULL, NULL, led_before, common_after, NULL);
