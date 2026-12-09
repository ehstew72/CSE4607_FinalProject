# Generated Cmake Pico project file

cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Initialise pico_sdk from installed location
# (note this can come from environment, CMake cache etc)

# picotoolVersion 2.3.0 flashes SDK 2.3.1 builds fine; set it to 2.3.1 if that is the picotool you have.
# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.1)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.0)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
set(PICO_BOARD pico2_w CACHE STRING "Board type")

# Pull in Raspberry Pi Pico SDK (must be before project)
include(pico_sdk_import.cmake)

project(ADC_Test C CXX ASM)

# Initialise the Raspberry Pi Pico SDK
pico_sdk_init()

# Add executable. Default name is the project name, version 0.1

# Source layout: one folder per device, plus the app and the recognition logic.
#   src/                 main.c, config.h
#   src/app/             state machine (modes, keys, output)
#   src/recognition/     gesture classifier (pure math, no hardware)
#   src/devices/flex/    ADS7830 ADC + flex sensor processing
#   src/devices/imu/     BNO085 driver, IMU logic, CEVA sh2 library
#   src/devices/oled/    SSD1306 driver, font, OLED screens
#   src/devices/ble/     Bluetooth LE keyboard + mouse
#   src/devices/board/   Pico buttons + on-board LED
set(SRC ${CMAKE_CURRENT_LIST_DIR}/src)

add_executable(ADC_Test
        ${SRC}/main.c
        ${SRC}/app/app_state_machine.c
        ${SRC}/recognition/gesture_classifier.c
        ${SRC}/recognition/flick_detector.c
        ${SRC}/devices/flex/ads7830.c
        ${SRC}/devices/flex/flex_sensors.c
        ${SRC}/devices/imu/imu.c
        ${SRC}/devices/imu/bno08x.c
        ${SRC}/devices/oled/ssd1306.c
        ${SRC}/devices/oled/glove_display.c
        ${SRC}/devices/ble/ble_hid.c
        ${SRC}/devices/board/button.c
        ${SRC}/devices/board/status_led.c
        )

# CEVA SH-2 library (plain C, unmodified) used by bno08x.c
add_subdirectory(${SRC}/devices/imu/sh2 sh2)

# Warnings for our own sources (the sh2 library target is not affected)
target_compile_options(ADC_Test PRIVATE -Wall -Wextra)

pico_set_program_name(ADC_Test "ADC_Test")
pico_set_program_version(ADC_Test "0.1")

# Modify the below lines to enable/disable output over UART/USB
pico_enable_stdio_uart(ADC_Test 0)
pico_enable_stdio_usb(ADC_Test 1)

# Add the standard library to the build
target_link_libraries(ADC_Test
        pico_stdlib)

# Every source folder is on the include path, so files include each other by
# name only ("#include \"imu.h\"") wherever they live.
# (devices/ble is also where BTstack finds btstack_config.h.)
target_include_directories(ADC_Test PRIVATE
        ${SRC}
        ${SRC}/app
        ${SRC}/recognition
        ${SRC}/devices/flex
        ${SRC}/devices/imu
        ${SRC}/devices/oled
        ${SRC}/devices/ble
        ${SRC}/devices/board
)

# Add any user requested libraries
target_link_libraries(ADC_Test 
        hardware_i2c
        pico_cyw43_arch_none   # CYW43 radio without Wi-Fi networking (lwIP)
        pico_btstack_cyw43     # Bluetooth through the CYW43
        pico_btstack_ble       # Bluetooth LE
        sh2
        )

# Builds glove_gatt.h (the BLE services) from glove_gatt.gatt
pico_btstack_make_gatt_header(ADC_Test PRIVATE
        ${SRC}/devices/ble/glove_gatt.gatt
)

pico_add_extra_outputs(ADC_Test)

