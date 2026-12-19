# SPDX-License-Identifier: Apache-2.0

# The module's CMake root is zephyr/, so the library name is derived from there
zephyr_library_amend(${ZEPHYR_CURRENT_MODULE_DIR}/zephyr)

zephyr_library_sources_ifdef(CONFIG_BUZZER_I2S buzzer_i2s.c)
