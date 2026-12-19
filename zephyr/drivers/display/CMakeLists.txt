# SPDX-License-Identifier: Apache-2.0

# The module's CMake root is zephyr/, so the library name is derived from there
zephyr_library_amend(${ZEPHYR_CURRENT_MODULE_DIR}/zephyr)

# Backport of zephyrproject-rtos/zephyr#121066: once the driver is in the
# Zephyr tree, it is built from there and this copy must be deleted.
if(EXISTS ${ZEPHYR_BASE}/drivers/display/display_esp32_rgb.c)
  if(CONFIG_DISPLAY_ESP32_RGB)
    message(WARNING "Zephyr now ships display_esp32_rgb.c, delete the backport in ${CMAKE_CURRENT_LIST_DIR}")
  endif()
else()
  zephyr_library_sources_ifdef(CONFIG_DISPLAY_ESP32_RGB display_esp32_rgb.c)
endif()
