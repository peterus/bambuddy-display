/*
 * Font declarations for LVGL (CONFIG_LV_FONT_CUSTOM_INCLUDE): the GUI's
 * own fonts (src/ui/fonts/), like LV_FONT_DEFAULT in include/lv_conf.h of
 * the Arduino build.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef POCKET_LVGL_FONTS_H_
#define POCKET_LVGL_FONTS_H_

/* Replaces LVGL's built-in default (CONFIG_LV_USE_CUSTOM_FONT_DEFAULT). */
#undef LV_FONT_DEFAULT

#ifdef CONFIG_POCKET_UI_COMPACT
#define LV_FONT_CUSTOM_DECLARE LV_FONT_DECLARE(pocket_compact_body)
#define LV_FONT_DEFAULT        &pocket_compact_body
#else
#define LV_FONT_CUSTOM_DECLARE LV_FONT_DECLARE(pocket_wide_body)
#define LV_FONT_DEFAULT        &pocket_wide_body
#endif

#endif /* POCKET_LVGL_FONTS_H_ */
