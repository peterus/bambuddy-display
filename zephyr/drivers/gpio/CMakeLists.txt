# SPDX-License-Identifier: Apache-2.0

# The module's CMake root is zephyr/, so the library name is derived from there
zephyr_library_amend(${ZEPHYR_CURRENT_MODULE_DIR}/zephyr)

zephyr_library_sources_ifdef(CONFIG_GPIO_CROWPANEL_ADVANCE_STC8 gpio_crowpanel_advance_stc8.c)
