/*
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_DRIVERS_FUEL_GAUGE_MAX17043_EMUL_MAX17043_H_
#define ZEPHYR_DRIVERS_FUEL_GAUGE_MAX17043_EMUL_MAX17043_H_

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/drivers/emul.h>

/** Sets a register of the emulated gauge. */
void emul_max17043_set_reg(const struct emul *target, uint8_t reg, uint16_t val);

/** Returns a register of the emulated gauge. */
uint16_t emul_max17043_get_reg(const struct emul *target, uint8_t reg);

/** Fails every transfer with -EIO while @p fail is true. */
void emul_max17043_set_fail(const struct emul *target, bool fail);

#endif /* ZEPHYR_DRIVERS_FUEL_GAUGE_MAX17043_EMUL_MAX17043_H_ */
