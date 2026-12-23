# Copyright (c) 2026 Peter Buchegger
# SPDX-License-Identifier: Apache-2.0

zephyr_library_sources(max17043.c)

zephyr_include_directories_ifdef(CONFIG_EMUL_MAX17043 .)
zephyr_library_sources_ifdef(CONFIG_EMUL_MAX17043 emul_max17043.c)
