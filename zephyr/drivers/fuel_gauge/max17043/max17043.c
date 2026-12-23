/*
 * Driver for the Maxim MAX17043 (1 cell) and MAX17044 (2 cells) ModelGauge
 * fuel gauges.
 *
 * Unlike their successors MAX17048/MAX17049 these chips have no CRATE,
 * HIBRT, VALRT, VRESET/ID and STATUS registers, and the cell voltage is a
 * 12-bit value. They report the cell voltage and the state of charge.
 *
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/fuel_gauge.h>
#include <zephyr/drivers/fuel_gauge/max17043.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>

#include "max17043.h"

LOG_MODULE_REGISTER(max17043, CONFIG_FUEL_GAUGE_LOG_LEVEL);

struct max17043_config {
	struct i2c_dt_spec i2c;
	/* Cell voltage per VCELL step: 1250 uV (MAX17043), 2500 uV (MAX17044) */
	uint16_t vcell_lsb_uv;
};

static int max17043_read(const struct device *dev, uint8_t reg, uint16_t *val)
{
	const struct max17043_config *cfg = dev->config;
	uint8_t buf[2];
	int ret;

	ret = i2c_write_read_dt(&cfg->i2c, &reg, sizeof(reg), buf, sizeof(buf));
	if (ret < 0) {
		LOG_ERR("Reading register 0x%02x failed (%d)", reg, ret);
		return ret;
	}

	*val = sys_get_be16(buf);

	return 0;
}

static int max17043_write(const struct device *dev, uint8_t reg, uint16_t val)
{
	const struct max17043_config *cfg = dev->config;
	uint8_t buf[3] = {reg};
	int ret;

	sys_put_be16(val, &buf[1]);
	ret = i2c_write_dt(&cfg->i2c, buf, sizeof(buf));
	if (ret < 0) {
		LOG_ERR("Writing register 0x%02x failed (%d)", reg, ret);
	}

	return ret;
}

static int max17043_get_prop(const struct device *dev, fuel_gauge_prop_t prop,
			     union fuel_gauge_prop_val *val)
{
	const struct max17043_config *cfg = dev->config;
	uint16_t raw;
	int ret;

	switch (prop) {
	case FUEL_GAUGE_VOLTAGE_UV:
		ret = max17043_read(dev, MAX17043_REG_VCELL, &raw);
		if (ret == 0) {
			val->voltage_uv = (raw >> MAX17043_VCELL_SHIFT) * cfg->vcell_lsb_uv;
		}
		return ret;
	case FUEL_GAUGE_RELATIVE_STATE_OF_CHARGE_PCT:
		/* High byte: whole percent, low byte: 1/256 % */
		ret = max17043_read(dev, MAX17043_REG_SOC, &raw);
		if (ret == 0) {
			val->relative_state_of_charge_pct = raw >> 8;
		}
		return ret;
	case FUEL_GAUGE_MAX17043_SOC_FINE:
		ret = max17043_read(dev, MAX17043_REG_SOC, &raw);
		if (ret == 0) {
			val->custom_uint = raw;
		}
		return ret;
	case FUEL_GAUGE_STATE_OF_CHARGE_ALARM_PCT:
		ret = max17043_read(dev, MAX17043_REG_CONFIG, &raw);
		if (ret == 0) {
			val->state_of_charge_alarm_pct =
				MAX17043_ATHD_MAX_PCT - FIELD_GET(MAX17043_CONFIG_ATHD_MASK, raw);
		}
		return ret;
	default:
		return -ENOTSUP;
	}
}

static int max17043_set_prop(const struct device *dev, fuel_gauge_prop_t prop,
			     union fuel_gauge_prop_val val)
{
	uint16_t raw;
	int ret;

	switch (prop) {
	case FUEL_GAUGE_STATE_OF_CHARGE_ALARM_PCT:
		if (val.state_of_charge_alarm_pct < MAX17043_ATHD_MIN_PCT ||
		    val.state_of_charge_alarm_pct > MAX17043_ATHD_MAX_PCT) {
			return -EINVAL;
		}
		ret = max17043_read(dev, MAX17043_REG_CONFIG, &raw);
		if (ret < 0) {
			return ret;
		}
		/* Keeps RCOMP and SLEEP; a 0 in ALRT clears a pending alert */
		raw &= ~(MAX17043_CONFIG_ATHD_MASK | MAX17043_CONFIG_ALRT);
		raw |= FIELD_PREP(MAX17043_CONFIG_ATHD_MASK,
				  MAX17043_ATHD_MAX_PCT - val.state_of_charge_alarm_pct);
		return max17043_write(dev, MAX17043_REG_CONFIG, raw);
	default:
		return -ENOTSUP;
	}
}

static int max17043_init(const struct device *dev)
{
	const struct max17043_config *cfg = dev->config;
	uint16_t version;
	int ret;

	if (!i2c_is_ready_dt(&cfg->i2c)) {
		LOG_ERR("I2C bus not ready");
		return -ENODEV;
	}

	ret = max17043_read(dev, MAX17043_REG_VERSION, &version);
	if (ret < 0) {
		return ret;
	}

	/*
	 * Both families answer at the same address, but the MAX17048/9 has a
	 * different VCELL scale and its own driver.
	 */
	if ((version & MAX17048_VERSION_MASK) == MAX17048_VERSION) {
		LOG_ERR("Found a MAX17048/9 (version 0x%04x), use maxim,max17048", version);
		return -ENODEV;
	}

	LOG_DBG("Version 0x%04x", version);

	return 0;
}

static DEVICE_API(fuel_gauge, max17043_driver_api) = {
	.get_property = max17043_get_prop,
	.set_property = max17043_set_prop,
};

#define MAX17043_DEFINE(node_id, lsb_uv)                                                           \
	static const struct max17043_config max17043_config_##node_id = {                          \
		.i2c = I2C_DT_SPEC_GET(node_id),                                                   \
		.vcell_lsb_uv = (lsb_uv),                                                          \
	};                                                                                         \
                                                                                                   \
	DEVICE_DT_DEFINE(node_id, max17043_init, NULL, NULL, &max17043_config_##node_id,           \
			 POST_KERNEL, CONFIG_FUEL_GAUGE_INIT_PRIORITY, &max17043_driver_api);

DT_FOREACH_STATUS_OKAY_VARGS(maxim_max17043, MAX17043_DEFINE, 1250)
DT_FOREACH_STATUS_OKAY_VARGS(maxim_max17044, MAX17043_DEFINE, 2500)
