/*
 * Tests of the MAX17043/MAX17044 fuel gauge driver against its emulator.
 *
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/drivers/emul.h>
#include <zephyr/drivers/fuel_gauge.h>
#include <zephyr/drivers/fuel_gauge/max17043.h>
#include <zephyr/ztest.h>

#include "emul_max17043.h"
#include "max17043.h"

static const struct device *const gauge = DEVICE_DT_GET(DT_NODELABEL(max17043));
static const struct emul *const gauge_emul = EMUL_DT_GET(DT_NODELABEL(max17043));
static const struct device *const gauge2 = DEVICE_DT_GET(DT_NODELABEL(max17044));
static const struct emul *const gauge2_emul = EMUL_DT_GET(DT_NODELABEL(max17044));
static const struct device *const lookalike = DEVICE_DT_GET(DT_NODELABEL(max17048_lookalike));
static const struct emul *const lookalike_emul =
	EMUL_DT_GET(DT_NODELABEL(max17048_lookalike));

static void *max17043_setup(void)
{
	zassert_true(device_is_ready(gauge));
	zassert_true(device_is_ready(gauge2));
	return NULL;
}

static void max17043_before(void *fixture)
{
	ARG_UNUSED(fixture);

	emul_max17043_set_fail(gauge_emul, false);
	emul_max17043_set_reg(gauge_emul, MAX17043_REG_CONFIG, 0x971C);
}

ZTEST_SUITE(max17043, NULL, max17043_setup, max17043_before, NULL, NULL);

ZTEST(max17043, test_voltage)
{
	union fuel_gauge_prop_val val;

	/* 12 bits in 15:4, 1.25 mV each: 0xD00 = 3328 -> 4.16 V */
	emul_max17043_set_reg(gauge_emul, MAX17043_REG_VCELL, 0xD000);
	zassert_ok(fuel_gauge_get_prop(gauge, FUEL_GAUGE_VOLTAGE_UV, &val));
	zassert_equal(val.voltage_uv, 4160000);

	/* The low nibble is not part of the result */
	emul_max17043_set_reg(gauge_emul, MAX17043_REG_VCELL, 0xA00F);
	zassert_ok(fuel_gauge_get_prop(gauge, FUEL_GAUGE_VOLTAGE_UV, &val));
	zassert_equal(val.voltage_uv, 3200000);

	/* Full scale: 4095 * 1.25 mV */
	emul_max17043_set_reg(gauge_emul, MAX17043_REG_VCELL, 0xFFF0);
	zassert_ok(fuel_gauge_get_prop(gauge, FUEL_GAUGE_VOLTAGE_UV, &val));
	zassert_equal(val.voltage_uv, 5118750);
}

ZTEST(max17043, test_voltage_max17044)
{
	union fuel_gauge_prop_val val;

	/* 2.5 mV per step: 0xD00 -> 8.32 V */
	emul_max17043_set_reg(gauge2_emul, MAX17043_REG_VCELL, 0xD000);
	zassert_ok(fuel_gauge_get_prop(gauge2, FUEL_GAUGE_VOLTAGE_UV, &val));
	zassert_equal(val.voltage_uv, 8320000);
}

ZTEST(max17043, test_state_of_charge)
{
	union fuel_gauge_prop_val val;

	/* 58 % and 128/256 % */
	emul_max17043_set_reg(gauge_emul, MAX17043_REG_SOC, 0x3A80);
	zassert_ok(fuel_gauge_get_prop(gauge, FUEL_GAUGE_RELATIVE_STATE_OF_CHARGE_PCT, &val));
	zassert_equal(val.relative_state_of_charge_pct, 58);
	zassert_ok(fuel_gauge_get_prop(gauge, FUEL_GAUGE_MAX17043_SOC_FINE, &val));
	zassert_equal(val.custom_uint, 0x3A80);

	/* The gauge may report a little over 100 % on a full cell */
	emul_max17043_set_reg(gauge_emul, MAX17043_REG_SOC, 0x6540);
	zassert_ok(fuel_gauge_get_prop(gauge, FUEL_GAUGE_RELATIVE_STATE_OF_CHARGE_PCT, &val));
	zassert_equal(val.relative_state_of_charge_pct, 101);
}

ZTEST(max17043, test_get_props)
{
	fuel_gauge_prop_t props[] = {FUEL_GAUGE_VOLTAGE_UV, FUEL_GAUGE_RELATIVE_STATE_OF_CHARGE_PCT};
	union fuel_gauge_prop_val vals[ARRAY_SIZE(props)];

	emul_max17043_set_reg(gauge_emul, MAX17043_REG_VCELL, 0xC350);
	emul_max17043_set_reg(gauge_emul, MAX17043_REG_SOC, 0x1400);
	zassert_ok(fuel_gauge_get_props(gauge, props, vals, ARRAY_SIZE(props)));
	zassert_equal(vals[0].voltage_uv, 0xC35 * 1250);
	zassert_equal(vals[1].relative_state_of_charge_pct, 20);
}

ZTEST(max17043, test_unsupported)
{
	union fuel_gauge_prop_val val;

	/* No current sense, no capacity, no charge rate */
	zassert_equal(fuel_gauge_get_prop(gauge, FUEL_GAUGE_CURRENT_UA, &val), -ENOTSUP);
	zassert_equal(fuel_gauge_get_prop(gauge, FUEL_GAUGE_REMAINING_CAPACITY_UAH, &val),
		      -ENOTSUP);
	zassert_equal(fuel_gauge_get_prop(gauge, FUEL_GAUGE_RUNTIME_TO_EMPTY_MINS, &val),
		      -ENOTSUP);
	val.voltage_uv = 0;
	zassert_equal(fuel_gauge_set_prop(gauge, FUEL_GAUGE_VOLTAGE_UV, val), -ENOTSUP);
}

ZTEST(max17043, test_alarm_threshold)
{
	union fuel_gauge_prop_val val;

	/* Power-on ATHD 0x1C: 32 % - 28 = 4 % */
	zassert_ok(fuel_gauge_get_prop(gauge, FUEL_GAUGE_STATE_OF_CHARGE_ALARM_PCT, &val));
	zassert_equal(val.state_of_charge_alarm_pct, 4);

	/* Keeps RCOMP (0x97) and SLEEP, clears ALRT */
	emul_max17043_set_reg(gauge_emul, MAX17043_REG_CONFIG, 0x97BC);
	val.state_of_charge_alarm_pct = 10;
	zassert_ok(fuel_gauge_set_prop(gauge, FUEL_GAUGE_STATE_OF_CHARGE_ALARM_PCT, val));
	zassert_equal(emul_max17043_get_reg(gauge_emul, MAX17043_REG_CONFIG), 0x9796);
	zassert_ok(fuel_gauge_get_prop(gauge, FUEL_GAUGE_STATE_OF_CHARGE_ALARM_PCT, &val));
	zassert_equal(val.state_of_charge_alarm_pct, 10);

	/* Both ends of the range: 32 % is ATHD 0, 1 % is ATHD 31 */
	val.state_of_charge_alarm_pct = 32;
	zassert_ok(fuel_gauge_set_prop(gauge, FUEL_GAUGE_STATE_OF_CHARGE_ALARM_PCT, val));
	zassert_equal(emul_max17043_get_reg(gauge_emul, MAX17043_REG_CONFIG), 0x9780);
	val.state_of_charge_alarm_pct = 1;
	zassert_ok(fuel_gauge_set_prop(gauge, FUEL_GAUGE_STATE_OF_CHARGE_ALARM_PCT, val));
	zassert_equal(emul_max17043_get_reg(gauge_emul, MAX17043_REG_CONFIG), 0x979F);

	val.state_of_charge_alarm_pct = 0;
	zassert_equal(fuel_gauge_set_prop(gauge, FUEL_GAUGE_STATE_OF_CHARGE_ALARM_PCT, val),
		      -EINVAL);
	val.state_of_charge_alarm_pct = 33;
	zassert_equal(fuel_gauge_set_prop(gauge, FUEL_GAUGE_STATE_OF_CHARGE_ALARM_PCT, val),
		      -EINVAL);
	zassert_equal(emul_max17043_get_reg(gauge_emul, MAX17043_REG_CONFIG), 0x979F);
}

ZTEST(max17043, test_bus_error)
{
	union fuel_gauge_prop_val val;

	emul_max17043_set_fail(gauge_emul, true);
	zassert_equal(fuel_gauge_get_prop(gauge, FUEL_GAUGE_VOLTAGE_UV, &val), -EIO);
	zassert_equal(fuel_gauge_get_prop(gauge, FUEL_GAUGE_RELATIVE_STATE_OF_CHARGE_PCT, &val),
		      -EIO);
	zassert_equal(fuel_gauge_get_prop(gauge, FUEL_GAUGE_MAX17043_SOC_FINE, &val), -EIO);
	zassert_equal(fuel_gauge_get_prop(gauge, FUEL_GAUGE_STATE_OF_CHARGE_ALARM_PCT, &val),
		      -EIO);
	val.state_of_charge_alarm_pct = 10;
	zassert_equal(fuel_gauge_set_prop(gauge, FUEL_GAUGE_STATE_OF_CHARGE_ALARM_PCT, val), -EIO);
}

ZTEST(max17043, test_refuses_max17048)
{
	/* A MAX17048 reports version 0x001x */
	emul_max17043_set_reg(lookalike_emul, MAX17043_REG_VERSION, 0x0012);
	zassert_equal(device_init(lookalike), -ENODEV);
	zassert_false(device_is_ready(lookalike));
}
