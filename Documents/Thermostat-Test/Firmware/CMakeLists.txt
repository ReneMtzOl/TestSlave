# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)

# Out-of-tree board definition lives in ./boards
list(APPEND BOARD_ROOT ${CMAKE_CURRENT_SOURCE_DIR})

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(thermostat_fw)

target_include_directories(app PRIVATE src src/drivers)

target_sources(app PRIVATE
  src/main.c
  src/evlog.c
  src/sensors.c
  src/pmic.c
  src/ui.c
  src/drivers/ssd168x.c
  src/drivers/gfx.c
  src/drivers/fonts.c
  src/drivers/pir.c
  src/drivers/buttons.c
  src/drivers/tca9534.c
  src/drivers/tmp119.c
  src/drivers/sht4x.c
  src/drivers/dps368.c
  src/drivers/veml6035.c
)

# Diagnostic shell commands only exist when the shell does (see prj_quiet.conf)
if(CONFIG_SHELL)
  target_sources(app PRIVATE src/chirp_test.c)
endif()
