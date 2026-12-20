# Tests of the device-config shell commands (../../src/zephyr_shell.cpp) on
# native_sim, through the shell's dummy backend.
# SPDX-License-Identifier: AGPL-3.0-or-later

cmake_minimum_required(VERSION 3.20.0)

get_filename_component(POCKET_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../../.. ABSOLUTE)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(pocket_shell_test)

set(APP ${POCKET_ROOT}/zephyr/app)
set(SRC ${POCKET_ROOT}/src)
target_sources(app PRIVATE
  src/main.cpp
  ${APP}/src/zephyr_shell.cpp
  ${SRC}/app/config_service.cpp
  ${SRC}/core/device_config.cpp
  ${SRC}/core/model.cpp
  ${SRC}/core/json_parse.cpp
  ${SRC}/net/http.cpp
  ${SRC}/platform/flash_log.cpp
  ${SRC}/platform/persist.cpp
  ${SRC}/platform/platform.cpp
)
target_include_directories(app PRIVATE
  ${APP}/src
  ${POCKET_ROOT}/include
  ${SRC}
  ${ZEPHYR_BASE}/../modules/lib/ArduinoJson/src
)
