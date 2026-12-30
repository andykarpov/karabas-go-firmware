# Karabas Go RP2040 firmware: C11 on the pico-sdk, FreeRTOS SMP, TinyUSB, Pico-PIO-USB.
# One uf2 per board: karabas_go (HW_ID 1), karabas_mini (2), karabas_minig (3),
# karabas_notebook (4).
#
#   cmake -S . -B build -G Ninja && ninja -C build
#
# The pico-sdk and the FreeRTOS kernel come from PICO_SDK_PATH / FREERTOS_KERNEL_PATH (the
# environment or -D), or are fetched at the pinned versions below. The host tests are a
# separate project: test/CMakeLists.txt.
cmake_minimum_required(VERSION 3.13)

# pinned: the firmware is written and checked against these
set(KG_PICO_SDK_TAG 2.2.0)          # TinyUSB 0.18.0
set(KG_FREERTOS_TAG V11.2.0)

if (NOT PICO_SDK_PATH AND NOT DEFINED ENV{PICO_SDK_PATH})
  set(PICO_SDK_FETCH_FROM_GIT ON)
  set(PICO_SDK_FETCH_FROM_GIT_TAG ${KG_PICO_SDK_TAG})
endif()
if (NOT FREERTOS_KERNEL_PATH AND NOT DEFINED ENV{FREERTOS_KERNEL_PATH})
  include(FetchContent)
  FetchContent_Declare(freertos_kernel
    GIT_REPOSITORY https://github.com/FreeRTOS/FreeRTOS-Kernel.git
    GIT_TAG ${KG_FREERTOS_TAG}
    GIT_SHALLOW ON)
  FetchContent_Populate(freertos_kernel)
  set(FREERTOS_KERNEL_PATH ${freertos_kernel_SOURCE_DIR})
endif()

set(PICO_BOARD pico)
# TinyUSB of the pico-sdk on FreeRTOS, its PIO-USB host driver with our copy of Pico-PIO-USB
# (upstream 0.7.3 with our diagnostics)
set(TINYUSB_OPT_OS OPT_OS_FREERTOS)
set(PICO_PIO_USB_PATH ${CMAKE_CURRENT_LIST_DIR}/third_party/pico_pio_usb CACHE PATH "Pico-PIO-USB sources")

include(cmake/pico_sdk_import.cmake)
include(cmake/FreeRTOS_Kernel_import.cmake)

project(karabas_go_firmware C CXX ASM)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

# BUILD_VER: the date stamp of a release (CI), shown in About
set(BUILD_VER "" CACHE STRING "firmware version")

# lib/: our libraries; third_party/: upstream code (with our changes marked `karabas`)
set(KG_LIB_DIRS
  lib/common lib/ft812 lib/i2c lib/ms_time lib/rtc lib/sd lib/spi0
  third_party/fatfs third_party/mist_hdd third_party/tusb_xinput third_party/u8g2)

file(GLOB_RECURSE KG_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/src/*.c)
set(KG_INCLUDES ${CMAKE_CURRENT_LIST_DIR}/src)
foreach(dir ${KG_LIB_DIRS})
  file(GLOB dir_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/${dir}/*.c)
  list(APPEND KG_SOURCES ${dir_sources})
  list(APPEND KG_INCLUDES ${CMAKE_CURRENT_LIST_DIR}/${dir})
endforeach()

function(karabas_firmware target hw_id)
  add_executable(${target} ${KG_SOURCES})
  target_include_directories(${target} PRIVATE ${KG_INCLUDES})
  target_compile_definitions(${target} PRIVATE
    HW_ID=${hw_id}
    # loop rates, worst loop gaps, stack headroom and the flash cache every 10 s (debug=1)
    DIAG_STATS=1
    # one XInput interface per USB device (third_party/tusb_xinput)
    CFG_TUH_XINPUT=1
    # the pico-sdk's stdio is not used: the log is src/diag/debug_out on the CDC
    PICO_STDIO_ENABLE_CRLF_SUPPORT=0
    # the crystal of some Mini / Mini G boards starts slowly: with the pico-sdk default (6 ms)
    # they hang after a power-up or a RUN reset (a watchdog reboot keeps the XOSC running, so
    # the start after a uf2 copy works); 64 as in arduino-pico, which the firmware used up to #83
    PICO_XOSC_STARTUP_DELAY_MULTIPLIER=64
    # the slots fit in 2 MB (lib/common/fw_slots.h): the 25Q16 of some boards, the 25Q128 of most
    PICO_FLASH_SIZE_BYTES=2097152
  )
  if (BUILD_VER)
    target_compile_definitions(${target} PRIVATE BUILD_VER=${BUILD_VER})
  endif()
  # -Wno-format-truncation: snprintf into the OSD lines and paths cuts them on purpose
  target_compile_options(${target} PRIVATE -Wall -Wno-format-truncation -Os)
  target_link_options(${target} PRIVATE
    # panics are kept for the next boot's log (src/diag/hang_diag)
    -Wl,--wrap=panic
    # the ports of the usb hubs, followed from outside TinyUSB (src/usb/hub_watch)
    -Wl,--wrap=hcd_event_handler
    -Wl,--wrap=hub_port_get_status
    -Wl,--wrap=hub_open
    -Wl,--wrap=hub_close
    # newlib's reentrancy per task (src/platform/newlib.c)
    -Wl,--wrap=__getreent)
  target_link_libraries(${target} PRIVATE
    pico_stdlib
    pico_unique_id
    pico_util
    hardware_pio
    hardware_dma
    hardware_spi
    hardware_i2c
    hardware_divider
    hardware_watchdog
    hardware_clocks
    # the slots of the firmware update (storage/fw_flash)
    hardware_flash
    tinyusb_device
    tinyusb_host
    tinyusb_pico_pio_usb
    FreeRTOS-Kernel
    # pvPortMalloc on newlib's malloc: one heap, chip_free_heap() counts all of it
    FreeRTOS-Kernel-Heap3
  )
  pico_enable_stdio_usb(${target} 0)
  pico_enable_stdio_uart(${target} 0)
  # the program runs from slot A, behind the bootloader (lib/common/fw_slots.h): its own linker
  # script, no boot2 and no uf2 of its own; tools/fw_pack.py makes karabas_<board>.uf2 (all of the
  # flash, for BOOTSEL / kgff) and karabas_<board>.kgfw (the image the boot menu installs)
  pico_set_linker_script(${target} ${CMAKE_CURRENT_LIST_DIR}/cmake/memmap_slot.ld)
  pico_add_bin_output(${target})
  pico_add_dis_output(${target})
  pico_add_map_output(${target})
  set(ver ${BUILD_VER})
  if (NOT ver)
    set(ver DEVBUILD)
  endif()
  # its own step, made again when the program or the bootloader is linked again (a POST_BUILD of
  # the program kept an old bootloader in the uf2 when only boot/ changed, the bench 2026-12-05)
  set(out ${CMAKE_CURRENT_BINARY_DIR}/${target})
  add_custom_command(OUTPUT ${out}.uf2 ${out}.kgfw
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/tools/fw_pack.py
      --boot $<TARGET_FILE_DIR:kg_boot>/kg_boot.bin --app $<TARGET_FILE_DIR:${target}>/${target}.bin
      --hw ${hw_id} --version ${ver} --out ${out}
    DEPENDS ${target} kg_boot ${CMAKE_CURRENT_LIST_DIR}/tools/fw_pack.py
    VERBATIM)
  add_custom_target(${target}_pack ALL DEPENDS ${out}.uf2 ${out}.kgfw)
endfunction()

# The bootloader of the slots (boot/main.c): one for all boards, at the start of the flash
add_executable(kg_boot boot/main.c lib/common/fw_slots.c lib/common/crc32.c)
target_include_directories(kg_boot PRIVATE ${CMAKE_CURRENT_LIST_DIR}/lib/common)
target_compile_options(kg_boot PRIVATE -Wall -Os)
# the flash of the slots as in the program: flash_range_erase hard_asserts the end against it (an
# erase past it stops the chip, the bench 2026-12-05); boot/main.c checks it covers the slots
target_compile_definitions(kg_boot PRIVATE PICO_TIME_DEFAULT_ALARM_POOL_DISABLED=1
  PICO_FLASH_SIZE_BYTES=2097152)
target_link_libraries(kg_boot PRIVATE pico_stdlib hardware_flash pico_bootrom)
pico_enable_stdio_usb(kg_boot 0)
pico_enable_stdio_uart(kg_boot 0)
pico_add_bin_output(kg_boot)
pico_add_dis_output(kg_boot)

karabas_firmware(karabas_go 1)
karabas_firmware(karabas_mini 2)
karabas_firmware(karabas_minig 3)
karabas_firmware(karabas_notebook 4)
# a 24LC256 in place of the 24C08 (lib/i2c/eeprom24)
target_compile_definitions(karabas_notebook PRIVATE EEPROM24_ADDR16=1)
