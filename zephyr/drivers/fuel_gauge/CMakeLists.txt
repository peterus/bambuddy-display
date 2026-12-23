# SPDX-License-Identifier: Apache-2.0

# The module's CMake root is zephyr/, so the library name is derived from there
zephyr_library_amend(${ZEPHYR_CURRENT_MODULE_DIR}/zephyr)

add_subdirectory_ifdef(CONFIG_MAX17043 max17043)
