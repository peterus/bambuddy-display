/*
 * Emulator of the Maxim MAX17043/MAX17044 fuel gauges: a register file with
 * the chip's power-on values, word reads and writes as on the real chip
 * (register address, then the most significant byte first).
 *
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/emul.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/i2c_emul.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/byteorder.h>

#include "emul_max17043.h"
#include "max17043.h"

LOG_MODULE_REGISTER(emul_max17043, CONFIG_FUEL_GAUGE_LOG_LEVEL);

struct max17043_emul_data {
	uint16_t vcell;
	uint16_t soc;
	uint16_t mode;
	uint16_t version;
	uint16_t config;
	uint16_t command;
	bool fail;
};

static uint16_t *max17043_emul_reg(struct max17043_emul_data *data, uint8_t reg)
{
	switch (reg) {
	case MAX17043_REG_VCELL:
		return &data->vcell;
	case MAX17043_REG_SOC:
		return &data->soc;
	case MAX17043_REG_MODE:
		return &data->mode;
	case MAX17043_REG_VERSION:
		return &data->version;
	case MAX17043_REG_CONFIG:
		return &data->config;
	case MAX17043_REG_COMMAND:
		return &data->command;
	default:
		return NULL;
	}
}

void emul_max17043_set_reg(const struct emul *target, uint8_t reg, uint16_t val)
{
	uint16_t *r = max17043_emul_reg(target->data, reg);

	__ASSERT(r != NULL, "no register 0x%02x", reg);
	*r = val;
}

uint16_t emul_max17043_get_reg(const struct emul *target, uint8_t reg)
{
	uint16_t *r = max17043_emul_reg(target->data, reg);

	__ASSERT(r != NULL, "no register 0x%02x", reg);
	return *r;
}

void emul_max17043_set_fail(const struct emul *target, bool fail)
{
	struct max17043_emul_data *data = target->data;

	data->fail = fail;
}

static int max17043_emul_transfer(const struct emul *target, struct i2c_msg *msgs, int num_msgs,
				  int addr)
{
	struct max17043_emul_data *data = target->data;
	uint16_t *r;

	ARG_UNUSED(addr);

	if (data->fail) {
		return -EIO;
	}

	if (num_msgs < 1 || (msgs[0].flags & I2C_MSG_READ) || msgs[0].len < 1) {
		LOG_ERR("Expected a register address first");
		return -EIO;
	}

	r = max17043_emul_reg(data, msgs[0].buf[0]);
	if (r == NULL) {
		LOG_ERR("Unknown register 0x%02x", msgs[0].buf[0]);
		return -EIO;
	}

	if (num_msgs == 1 && msgs[0].len == 3) {
		/* VCELL, SOC and VERSION are read only */
		if (r != &data->mode && r != &data->config && r != &data->command) {
			LOG_ERR("Write to read-only register 0x%02x", msgs[0].buf[0]);
			return -EIO;
		}
		*r = sys_get_be16(&msgs[0].buf[1]);
		return 0;
	}

	if (num_msgs == 2 && msgs[0].len == 1 && (msgs[1].flags & I2C_MSG_READ) &&
	    msgs[1].len == 2) {
		sys_put_be16(*r, msgs[1].buf);
		return 0;
	}

	LOG_ERR("Unsupported transfer");
	return -EIO;
}

static const struct i2c_emul_api max17043_emul_api = {
	.transfer = max17043_emul_transfer,
};

static int max17043_emul_init(const struct emul *target, const struct device *parent)
{
	ARG_UNUSED(parent);

	struct max17043_emul_data *data = target->data;

	/* Power-on values (datasheet, register summary) */
	data->vcell = 0;
	data->soc = 0;
	data->mode = 0;
	data->version = 0x0003;
	data->config = 0x971C;
	data->command = 0;
	data->fail = false;

	return 0;
}

#define MAX17043_EMUL(node_id)                                                                     \
	static struct max17043_emul_data max17043_emul_data_##node_id;                             \
	EMUL_DT_DEFINE(node_id, max17043_emul_init, &max17043_emul_data_##node_id, NULL,           \
		       &max17043_emul_api, NULL)

DT_FOREACH_STATUS_OKAY(maxim_max17043, MAX17043_EMUL)
DT_FOREACH_STATUS_OKAY(maxim_max17044, MAX17043_EMUL)
