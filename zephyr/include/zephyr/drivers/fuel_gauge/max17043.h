/*
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file
 * @brief Custom fuel gauge properties of the Maxim MAX17043/MAX17044.
 */

#ifndef ZEPHYR_INCLUDE_DRIVERS_FUEL_GAUGE_MAX17043_H_
#define ZEPHYR_INCLUDE_DRIVERS_FUEL_GAUGE_MAX17043_H_

#include <zephyr/drivers/fuel_gauge.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Custom properties of the maxim,max17043 and maxim,max17044 driver. */
enum fuel_gauge_prop_max17043 {
	/**
	 * Raw SOC register: relative state of charge in units of 1/256 %
	 * (read only, @ref fuel_gauge_prop_val.custom_uint). The chips
	 * report no charge rate, and the whole percent of
	 * FUEL_GAUGE_RELATIVE_STATE_OF_CHARGE_PCT is too coarse to derive
	 * one over short periods.
	 */
	FUEL_GAUGE_MAX17043_SOC_FINE = FUEL_GAUGE_CUSTOM_BEGIN,
};

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_INCLUDE_DRIVERS_FUEL_GAUGE_MAX17043_H_ */
