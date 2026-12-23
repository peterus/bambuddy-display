/*
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_DRIVERS_FUEL_GAUGE_MAX17043_MAX17043_H_
#define ZEPHYR_DRIVERS_FUEL_GAUGE_MAX17043_MAX17043_H_

/* 16-bit registers, most significant byte first */
#define MAX17043_REG_VCELL   0x02
#define MAX17043_REG_SOC     0x04
#define MAX17043_REG_MODE    0x06
#define MAX17043_REG_VERSION 0x08
#define MAX17043_REG_CONFIG  0x0C
#define MAX17043_REG_COMMAND 0xFE

/* VCELL: 12-bit result in bits 15:4 */
#define MAX17043_VCELL_SHIFT 4

/* CONFIG: RCOMP (15:8), SLEEP (7), ALRT (5), ATHD (4:0) */
#define MAX17043_CONFIG_ALRT      BIT(5)
#define MAX17043_CONFIG_ATHD_MASK GENMASK(4, 0)

/*
 * ATHD holds the alert threshold as 32 % minus the value (0 = 32 %,
 * 31 = 1 %).
 */
#define MAX17043_ATHD_MIN_PCT 1
#define MAX17043_ATHD_MAX_PCT 32

/* VERSION of a MAX17048/MAX17049, with the low nibble masked */
#define MAX17048_VERSION      0x0010
#define MAX17048_VERSION_MASK 0xFFF0

#endif /* ZEPHYR_DRIVERS_FUEL_GAUGE_MAX17043_MAX17043_H_ */
