/*
 * A recording display for the platform tests (compatible
 * "vnd,pocket-test-display"): it keeps the last display_write, a copy of
 * its pixels and the blanking state, so the panel code can be checked
 * without a screen.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#define DT_DRV_COMPAT vnd_pocket_test_display

#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/display.h>
#include <zephyr/sys/util.h>

#include "test_display.h"

struct test_display_config {
	uint16_t width;
	uint16_t height;
	enum display_pixel_format format;
	uint16_t *fb[2]; /* NULL without frame-buffers */
};

/* Frame-buffer state (one instance in these tests), as in the RGB driver */
static int test_display_front_idx;
static int test_display_back = 1;
static int test_display_pending = -1;
static bool test_display_auto = true;

void test_display_set_auto_vsync(const struct device *dev, bool on)
{
	ARG_UNUSED(dev);
	test_display_auto = on;
}

void test_display_reset_frame_buffers(const struct device *dev)
{
	ARG_UNUSED(dev);
	test_display_front_idx = 0;
	test_display_back = 1;
	test_display_pending = -1;
	test_display_auto = true;
}

void test_display_vsync(const struct device *dev)
{
	ARG_UNUSED(dev);
	if (test_display_pending >= 0) {
		test_display_front_idx = test_display_pending;
		test_display_pending = -1;
	}
}

int test_display_front(const struct device *dev)
{
	ARG_UNUSED(dev);
	return test_display_front_idx;
}

static int test_display_blanking_on(const struct device *dev)
{
	struct test_display_record *rec = dev->data;

	rec->blankingOn++;
	rec->blanked = true;
	return 0;
}

static int test_display_blanking_off(const struct device *dev)
{
	struct test_display_record *rec = dev->data;

	rec->blankingOff++;
	rec->blanked = false;
	return 0;
}

static int test_display_write(const struct device *dev, const uint16_t x, const uint16_t y,
			      const struct display_buffer_descriptor *desc, const void *buf)
{
	struct test_display_record *rec = dev->data;
	const struct test_display_config *cfg = dev->config;

	rec->writes++;
	rec->x = x;
	rec->y = y;
	rec->desc = *desc;
	rec->copied = MIN(desc->buf_size / sizeof(uint16_t), ARRAY_SIZE(rec->pixels));
	memcpy(rec->pixels, buf, rec->copied * sizeof(uint16_t));

	rec->lastSrc = buf;

	if (x + desc->width > cfg->width || y + desc->height > cfg->height) {
		return -EINVAL;
	}

	if (cfg->fb[0] != NULL) {
		uint16_t *back;
		uint16_t *dst;

		/* The back buffer is still on the panel: wait for the switch */
		if (test_display_back == test_display_front_idx) {
			if (!test_display_auto || test_display_pending < 0) {
				rec->timeouts++;
				return -ETIMEDOUT;
			}
			test_display_vsync(dev);
			rec->waits++;
		}
		back = cfg->fb[test_display_back];
		dst = back + (size_t)y * cfg->width + x;
		if ((const void *)dst != buf) {
			rec->copies++;
			for (uint16_t row = 0; row < desc->height; row++) {
				memcpy(dst + (size_t)row * cfg->width,
				       (const uint16_t *)buf + (size_t)row * desc->pitch,
				       desc->width * sizeof(uint16_t));
			}
		}
		if (!desc->frame_incomplete) {
			rec->presents++;
			test_display_pending = test_display_back;
			test_display_back = test_display_front_idx;
		}
	}
	return 0;
}

static void *test_display_get_framebuffer(const struct device *dev)
{
	const struct test_display_config *cfg = dev->config;

	return cfg->fb[0] != NULL ? cfg->fb[test_display_back] : NULL;
}

uint16_t *test_display_fb(const struct device *dev, int i)
{
	const struct test_display_config *cfg = dev->config;

	return cfg->fb[i];
}

static void test_display_get_capabilities(const struct device *dev,
					  struct display_capabilities *caps)
{
	const struct test_display_config *cfg = dev->config;

	memset(caps, 0, sizeof(*caps));
	caps->x_resolution = cfg->width;
	caps->y_resolution = cfg->height;
	caps->supported_pixel_formats = cfg->format;
	caps->current_pixel_format = cfg->format;
	caps->current_orientation = DISPLAY_ORIENTATION_NORMAL;
}

static int test_display_set_pixel_format(const struct device *dev,
					 const enum display_pixel_format format)
{
	struct test_display_record *rec = dev->data;
	const struct test_display_config *cfg = dev->config;

	rec->setFormatCalls++;
	return format == cfg->format ? 0 : -ENOTSUP;
}

const struct test_display_record *test_display_get(const struct device *dev)
{
	return dev->data;
}

void test_display_reset(const struct device *dev)
{
	memset(dev->data, 0, sizeof(struct test_display_record));
}

static DEVICE_API(display, test_display_api) = {
	.blanking_on = test_display_blanking_on,
	.blanking_off = test_display_blanking_off,
	.write = test_display_write,
	.get_framebuffer = test_display_get_framebuffer,
	.get_capabilities = test_display_get_capabilities,
	.set_pixel_format = test_display_set_pixel_format,
};

#define TEST_DISPLAY_DEFINE(inst)                                                                  \
	static uint16_t test_display_fb_##inst[DT_INST_PROP(inst, frame_buffers) ? 2 : 1]       \
					      [DT_INST_PROP(inst, width) * DT_INST_PROP(inst, height)];    \
	static const struct test_display_config test_display_config_##inst = {                     \
		.width = DT_INST_PROP(inst, width),                                                \
		.height = DT_INST_PROP(inst, height),                                              \
		.format = DT_INST_PROP(inst, rgb565x_only) ? PIXEL_FORMAT_RGB_565X                 \
							   : PIXEL_FORMAT_RGB_565,                 \
		.fb = {DT_INST_PROP(inst, frame_buffers) ? test_display_fb_##inst[0] : NULL,       \
		       DT_INST_PROP(inst, frame_buffers)                                           \
			       ? test_display_fb_##inst[DT_INST_PROP(inst, frame_buffers) ? 1 : 0] \
			       : NULL},                                                            \
	};                                                                                         \
	static struct test_display_record test_display_data_##inst;                                \
	DEVICE_DT_INST_DEFINE(inst, NULL, NULL, &test_display_data_##inst,                         \
			      &test_display_config_##inst, POST_KERNEL,                            \
			      CONFIG_KERNEL_INIT_PRIORITY_DEVICE, &test_display_api);

DT_INST_FOREACH_STATUS_OKAY(TEST_DISPLAY_DEFINE)
