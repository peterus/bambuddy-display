# Bambuddy Pocket — Zephyr application (docs/zephyr.md).
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Builds the shared portable code of the repository in place (src/core,
# src/net, src/platform without esp32/, src/ui, src/app, src/third_party)
# on top of the Zephyr platform layer in src/. The boards and drivers come
# from the out-of-tree module in ../ (zephyr/module.yml).

cmake_minimum_required(VERSION 3.20.0)

get_filename_component(POCKET_ROOT ${CMAKE_CURRENT_LIST_DIR}/../.. ABSOLUTE)

# The module (boards, drivers, bindings) of this repository. In a west
# workspace whose manifest is zephyr/west.yml it is found anyway.
if(NOT "${POCKET_ROOT}" IN_LIST ZEPHYR_EXTRA_MODULES)
  list(APPEND ZEPHYR_EXTRA_MODULES ${POCKET_ROOT})
endif()

# Project-specific board variants (NOT for upstream): boards/pocket/ extends
# the CrowPanel Advance boards of the module with a "battery" variant
# (MAX17048 fuel gauge on I2C-OUT), e.g. crowpanel_advance_5/esp32s3/procpu/battery.
list(APPEND BOARD_ROOT ${CMAKE_CURRENT_LIST_DIR})

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bambuddy_pocket)

# ArduinoJson (header only): the west project of zephyr/west.yml, or
# -DARDUINOJSON_DIR=<checkout>.
if(NOT ARDUINOJSON_DIR)
  set(ARDUINOJSON_DIR ${ZEPHYR_BASE}/../modules/lib/ArduinoJson)
endif()
if(NOT EXISTS ${ARDUINOJSON_DIR}/src/ArduinoJson.h)
  message(FATAL_ERROR "ArduinoJson not found at ${ARDUINOJSON_DIR} (west update, or -DARDUINOJSON_DIR=...)")
endif()

set(SRC ${POCKET_ROOT}/src)
file(GLOB POCKET_SHARED_SOURCES CONFIGURE_DEPENDS
  ${SRC}/core/*.cpp
  ${SRC}/net/*.cpp
  ${SRC}/platform/*.cpp
  ${SRC}/app/*.cpp
  ${SRC}/ui/*.cpp
  ${SRC}/third_party/tjpgd/*.c
)
# TFT_eSPI panel: Arduino only (the Zephyr panel is src/zephyr_io.cpp).
list(FILTER POCKET_SHARED_SOURCES EXCLUDE REGEX ".*/ui/tft_panel\\.cpp$")
# The font sets of the resolution: 320x240, or all three densities of
# 800x480 (pocket_wide_*, pocket_wide_compact_*, pocket_wide_large_*).
if(CONFIG_POCKET_UI_COMPACT)
  file(GLOB POCKET_FONTS ${SRC}/ui/fonts/pocket_compact_*.c)
else()
  file(GLOB POCKET_FONTS ${SRC}/ui/fonts/pocket_wide_*.c)
endif()

target_sources(app PRIVATE
  src/main.cpp
  src/zephyr_platform.cpp
  src/zephyr_net.cpp
  src/zephyr_io.cpp
  src/perf.cpp
  ${POCKET_SHARED_SOURCES}
  ${POCKET_FONTS}
)

# include/ of this app first: lvgl_fonts.h for LV_FONT_CUSTOM_INCLUDE. The
# repository's include/lv_conf.h is not used (Zephyr configures LVGL from
# Kconfig, see prj.conf).
zephyr_include_directories(include)
target_include_directories(app PRIVATE
  ${POCKET_ROOT}/include
  ${SRC}
  ${ARDUINOJSON_DIR}/src
)
target_compile_definitions(app PRIVATE
  $<$<BOOL:${CONFIG_POCKET_DEMO}>:POCKET_DEMO>
  $<IF:$<BOOL:${CONFIG_POCKET_UI_COMPACT}>,POCKET_UI_COMPACT,POCKET_UI_WIDE>
  # No Arduino: ArduinoJson must not look for Arduino.h / String.
  ARDUINOJSON_ENABLE_ARDUINO_STRING=0
  ARDUINOJSON_ENABLE_ARDUINO_STREAM=0
  ARDUINOJSON_ENABLE_ARDUINO_PRINT=0
  ARDUINOJSON_ENABLE_PROGMEM=0
)
if(CONFIG_POCKET_UI_DENSITY_COMPACT)
  target_compile_definitions(app PRIVATE POCKET_UI_DENSITY=Compact)
elseif(CONFIG_POCKET_UI_DENSITY_LARGE)
  target_compile_definitions(app PRIVATE POCKET_UI_DENSITY=Large)
else()
  target_compile_definitions(app PRIVATE POCKET_UI_DENSITY=Normal)
endif()
if(CONFIG_POCKET_LVGL_MAX_BAND_BYTES GREATER 0)
  target_compile_definitions(app PRIVATE POCKET_LVGL_MAX_BAND_BYTES=${CONFIG_POCKET_LVGL_MAX_BAND_BYTES})
endif()

# The shared GUI is written against LVGL 9.2 (platformio.ini); Zephyr's
# module is newer and deprecates some of its calls (docs/zephyr.md).
target_compile_options(app PRIVATE -Wno-deprecated-declarations)

# LVGL's software renderer is the hot path of every frame: -O2 for it alone
# (a global -O2 grew the IRAM code by ~10 KB of the scarce internal RAM).
# Source options come after Zephyr's global -Os on the command line.
if(TARGET modules__lvgl AND CONFIG_SIZE_OPTIMIZATIONS)
  get_target_property(lvgl_sources modules__lvgl SOURCES)
  set_source_files_properties(${lvgl_sources} TARGET_DIRECTORY modules__lvgl
                              PROPERTIES COMPILE_OPTIONS -O2)
endif()
