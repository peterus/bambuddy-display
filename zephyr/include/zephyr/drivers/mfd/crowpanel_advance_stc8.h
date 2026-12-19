/*
 * Copyright (c) 2026 Peter Buchegger
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_INCLUDE_DRIVERS_MFD_CROWPANEL_ADVANCE_STC8_H_
#define ZEPHYR_INCLUDE_DRIVERS_MFD_CROWPANEL_ADVANCE_STC8_H_

/**
 * @brief Elecrow CrowPanel Advance board controller
 * @defgroup mfd_interface_crowpanel_advance_stc8 Elecrow CrowPanel Advance board controller
 * @ingroup mfd_interfaces
 *
 * The CrowPanel Advance boards carry an STC8H1K28 microcontroller that
 * switches the display backlight, the buzzer, the speaker amplifier and the
 * reset of the touch controller. It takes single-byte commands written to
 * it over I2C, without a register address, and cannot be read back.
 * @{
 */

#include <stdint.h>

#include <zephyr/device.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Brightest backlight level. */
#define CROWPANEL_ADVANCE_STC8_BACKLIGHT_BRIGHTEST 0U
/** Dimmest backlight level that is still on. */
#define CROWPANEL_ADVANCE_STC8_BACKLIGHT_DIMMEST   244U
/** Switch the backlight off. */
#define CROWPANEL_ADVANCE_STC8_BACKLIGHT_OFF       245U
/** Switch the buzzer on. */
#define CROWPANEL_ADVANCE_STC8_BUZZER_ON           246U
/** Switch the buzzer off. */
#define CROWPANEL_ADVANCE_STC8_BUZZER_OFF          247U
/** Enable the speaker amplifier. */
#define CROWPANEL_ADVANCE_STC8_SPEAKER_ON          248U
/** Mute the speaker amplifier. */
#define CROWPANEL_ADVANCE_STC8_SPEAKER_OFF         249U
/** Pulse the reset line of the touch controller. */
#define CROWPANEL_ADVANCE_STC8_TOUCH_RESET         250U

/**
 * @brief Send a command to the board controller.
 *
 * @param dev Board controller device.
 * @param cmd Command byte, one of the CROWPANEL_ADVANCE_STC8_* values or a
 *            backlight level between CROWPANEL_ADVANCE_STC8_BACKLIGHT_BRIGHTEST
 *            and CROWPANEL_ADVANCE_STC8_BACKLIGHT_DIMMEST.
 *
 * @retval 0 If successful.
 * @retval -errno In case of an I2C error.
 */
int mfd_crowpanel_advance_stc8_send(const struct device *dev, uint8_t cmd);

#ifdef __cplusplus
}
#endif

/** @} */

#endif /* ZEPHYR_INCLUDE_DRIVERS_MFD_CROWPANEL_ADVANCE_STC8_H_ */
