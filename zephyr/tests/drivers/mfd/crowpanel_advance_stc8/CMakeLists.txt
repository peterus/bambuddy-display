# Copyright (c) 2026 Peter Buchegger
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crowpanel_advance_stc8)

target_sources(app PRIVATE
  src/main.c
  src/emul_crowpanel_advance_stc8.c
)
