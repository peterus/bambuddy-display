/*
 * Emulator of the Elecrow CrowPanel Advance board controller (STC8H1K28):
 * records every command byte written to it and can refuse to acknowledge
 * transfers.
 *
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT elecrow_crowpanel_advance_stc8

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/drivers/emul.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/i2c_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/spinlock.h>

#include "emul_crowpanel_advance_stc8.h"

struct stc8_emul_data {
	struct k_spinlock lock;
	struct stc8_emul_entry log[STC8_EMUL_LOG_SIZE];
	size_t count;
	unsigned int skip;
	unsigned int nak;
	unsigned int malformed;
};

void stc8_emul_clear(const struct emul *target)
{
	struct stc8_emul_data *data = target->data;
	k_spinlock_key_t key = k_spin_lock(&data->lock);

	data->count = 0;
	data->skip = 0;
	data->nak = 0;
	data->malformed = 0;
	k_spin_unlock(&data->lock, key);
}

void stc8_emul_nak(const struct emul *target, unsigned int skip, unsigned int count)
{
	struct stc8_emul_data *data = target->data;
	k_spinlock_key_t key = k_spin_lock(&data->lock);

	data->skip = skip;
	data->nak = count;
	k_spin_unlock(&data->lock, key);
}

size_t stc8_emul_count(const struct emul *target)
{
	struct stc8_emul_data *data = target->data;

	return data->count;
}

const struct stc8_emul_entry *stc8_emul_entry(const struct emul *target, size_t idx)
{
	struct stc8_emul_data *data = target->data;

	return idx < data->count ? &data->log[idx] : NULL;
}

unsigned int stc8_emul_malformed(const struct emul *target)
{
	struct stc8_emul_data *data = target->data;

	return data->malformed;
}

static int stc8_emul_transfer(const struct emul *target, struct i2c_msg *msgs, int num_msgs,
			      int addr)
{
	struct stc8_emul_data *data = target->data;
	k_spinlock_key_t key;
	bool acked;

	ARG_UNUSED(addr);

	key = k_spin_lock(&data->lock);

	/* The controller takes single-byte writes only and cannot be read */
	if (num_msgs != 1 || (msgs[0].flags & I2C_MSG_READ) != 0U || msgs[0].len != 1U ||
	    (msgs[0].flags & I2C_MSG_STOP) == 0U) {
		data->malformed++;
		k_spin_unlock(&data->lock, key);
		return -EIO;
	}

	if (data->skip > 0U) {
		data->skip--;
		acked = true;
	} else {
		acked = data->nak == 0U;
		if (!acked) {
			data->nak--;
		}
	}

	if (data->count < ARRAY_SIZE(data->log)) {
		data->log[data->count++] = (struct stc8_emul_entry){
			.cmd = msgs[0].buf[0],
			.acked = acked,
			.uptime_ms = k_uptime_get(),
		};
	}

	k_spin_unlock(&data->lock, key);

	return acked ? 0 : -EIO;
}

static int stc8_emul_init(const struct emul *target, const struct device *parent)
{
	ARG_UNUSED(target);
	ARG_UNUSED(parent);

	return 0;
}

static const struct i2c_emul_api stc8_emul_api_i2c = {
	.transfer = stc8_emul_transfer,
};

#define STC8_EMUL(n)                                                                               \
	static struct stc8_emul_data stc8_emul_data_##n;                                           \
	EMUL_DT_INST_DEFINE(n, stc8_emul_init, &stc8_emul_data_##n, NULL, &stc8_emul_api_i2c,      \
			    NULL)

DT_INST_FOREACH_STATUS_OKAY(STC8_EMUL)
