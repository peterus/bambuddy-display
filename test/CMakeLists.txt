# Host unit tests of the hardware-independent code (src/core, src/net,
# src/platform, src/app, src/ui) — plain CMake + CTest, no Zephyr needed:
#
#   cmake -S test -B build/test && cmake --build build/test -j
#   ctest --test-dir build/test --output-on-failure
#
# One Unity executable per test/test_*/ directory, built with
# AddressSanitizer + UBSan. test_gui renders every screen to docs/screens/.
# The Zephyr platform layer (zephyr/app/src) has its own twister tests on
# native_sim (zephyr/app/tests, docs/zephyr.md).
#
# Dependencies are fetched at pinned versions. Offline, point CMake at local
# checkouts: -DFETCHCONTENT_SOURCE_DIR_LVGL=<dir> (likewise UNITY,
# ARDUINOJSON).
# SPDX-License-Identifier: AGPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
project(bambuddy_pocket_tests C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug)
endif()

get_filename_component(ROOT ${CMAKE_CURRENT_LIST_DIR}/.. ABSOLUTE)

# Sources only (their own CMake projects are not used): the single-argument
# FetchContent_Populate(), deprecated since CMake 3.30 but still supported.
if(POLICY CMP0169)
  cmake_policy(SET CMP0169 OLD)
endif()
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)  # extracted files get the extraction time
endif()
include(FetchContent)
# The shared GUI is written against LVGL 9.2; ArduinoJson matches
# zephyr/west.yml.
FetchContent_Declare(unity
  URL https://github.com/ThrowTheSwitch/Unity/archive/refs/tags/v2.6.1.tar.gz
  URL_HASH SHA256=b41a66d45a6b99758fb3202ace6178177014d52fc524bf1f72687d93e9867292)
FetchContent_Declare(lvgl
  URL https://github.com/lvgl/lvgl/archive/refs/tags/v9.2.2.tar.gz
  URL_HASH SHA256=129b4e00e06639fa79d7e8a6cab3c1ecce2445b1a246652ccd34f22e7b17ad6f)
FetchContent_Declare(arduinojson
  URL https://github.com/bblanchon/ArduinoJson/archive/refs/tags/v7.4.3.tar.gz
  URL_HASH SHA256=a2a8a277fc3cd0404499199bf1468682ea3688f354be0eaf6af8648366911257)
foreach(dep unity lvgl arduinojson)
  FetchContent_GetProperties(${dep})
  if(NOT ${dep}_POPULATED)
    FetchContent_Populate(${dep})
  endif()
endforeach()

# Our code: both sanitizers, no recovery. Third-party code keeps ASan but
# not UBSan (LVGL left-shifts negative coordinates, fine with gcc) and is
# not held to -Werror (its headers are SYSTEM includes).
set(SAN_FULL -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
set(SAN_ASAN -fsanitize=address -fno-omit-frame-pointer)
add_link_options(-fsanitize=address,undefined)

# --- third party ------------------------------------------------------------
add_library(unity STATIC ${unity_SOURCE_DIR}/src/unity.c)
target_include_directories(unity SYSTEM PUBLIC ${unity_SOURCE_DIR}/src)
target_compile_options(unity PRIVATE ${SAN_ASAN})

# include/lv_conf.h configures LVGL; both font sets (320x240 and 800x480).
file(GLOB_RECURSE LVGL_SOURCES CONFIGURE_DEPENDS ${lvgl_SOURCE_DIR}/src/*.c)
add_library(lvgl STATIC ${LVGL_SOURCES})
target_include_directories(lvgl SYSTEM PUBLIC ${lvgl_SOURCE_DIR})
target_include_directories(lvgl PUBLIC ${ROOT}/include)
target_compile_definitions(lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE POCKET_UI_COMPACT POCKET_UI_WIDE)
target_compile_options(lvgl PRIVATE ${SAN_ASAN} -w)

# --- the code under test ----------------------------------------------------
set(SRC ${ROOT}/src)
file(GLOB POCKET_SOURCES CONFIGURE_DEPENDS
  ${SRC}/core/*.cpp ${SRC}/net/*.cpp ${SRC}/platform/*.cpp ${SRC}/app/*.cpp
  ${SRC}/ui/*.cpp ${SRC}/ui/fonts/*.c ${SRC}/third_party/tjpgd/*.c)
add_library(pocket STATIC ${POCKET_SOURCES})
target_include_directories(pocket PUBLIC ${ROOT}/include ${SRC})
target_include_directories(pocket SYSTEM PUBLIC ${arduinojson_SOURCE_DIR}/src)
target_link_libraries(pocket PUBLIC lvgl)
target_compile_options(pocket PUBLIC -Wall -Wextra -Werror ${SAN_FULL})

# --- one executable per suite ----------------------------------------------
enable_testing()
file(GLOB SUITES LIST_DIRECTORIES true ${CMAKE_CURRENT_LIST_DIR}/test_*)
foreach(dir ${SUITES})
  get_filename_component(name ${dir} NAME)
  add_executable(${name} ${dir}/test_main.cpp)
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_LIST_DIR}/helpers)
  target_compile_definitions(${name} PRIVATE
    FIXTURE_DIR="${CMAKE_CURRENT_LIST_DIR}/fixtures"
    SCREENS_DIR="${ROOT}/docs/screens")
  target_link_libraries(${name} PRIVATE pocket unity)
  add_test(NAME ${name} COMMAND ${name})
endforeach()
