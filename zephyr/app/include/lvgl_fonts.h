/*
 * Font declarations for LVGL (CONFIG_LV_FONT_CUSTOM_INCLUDE): the GUI's
 * own fonts (src/ui/fonts/), like LV_FONT_DEFAULT in include/lv_conf.h.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef POCKET_LVGL_FONTS_H_
#define POCKET_LVGL_FONTS_H_

/* Replaces LVGL's built-in default (CONFIG_LV_USE_CUSTOM_FONT_DEFAULT). */
#undef LV_FONT_DEFAULT

#define LV_FONT_CUSTOM_DECLARE LV_FONT_DECLARE(pocket_wide_body)
#define LV_FONT_DEFAULT        &pocket_wide_body

#endif /* POCKET_LVGL_FONTS_H_ */
