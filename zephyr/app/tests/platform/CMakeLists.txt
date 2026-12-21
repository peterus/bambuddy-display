# Tests of the Zephyr platform layer (../../src/zephyr_*.cpp) on native_sim.
# SPDX-License-Identifier: AGPL-3.0-or-later

cmake_minimum_required(VERSION 3.20.0)

get_filename_component(POCKET_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../../.. ABSOLUTE)
# The recording test display's binding (dts/bindings)
list(APPEND DTS_ROOT ${CMAKE_CURRENT_LIST_DIR})
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(pocket_platform_test)

set(APP ${POCKET_ROOT}/zephyr/app)
set(SRC ${POCKET_ROOT}/src)
target_sources(app PRIVATE
  src/main.cpp
  src/test_display.c
  ${APP}/src/zephyr_platform.cpp
  ${APP}/src/zephyr_net.cpp
  ${APP}/src/zephyr_io.cpp
  ${APP}/src/frame_sync.cpp
  ${SRC}/platform/flash_log.cpp
  ${SRC}/platform/persist.cpp
  ${SRC}/platform/platform.cpp
  ${SRC}/platform/tone.cpp
  ${SRC}/core/json_parse.cpp
)
target_include_directories(app PRIVATE
  ${APP}/src
  ${POCKET_ROOT}/include
  ${SRC}
  ${ZEPHYR_BASE}/../modules/lib/ArduinoJson/src
)
