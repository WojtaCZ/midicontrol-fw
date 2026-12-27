# Native unit tests for the hardware-independent logic (src/logic), in their own build dir with no
# toolchain file: cmake -S . -B build-host -G Ninja -DHOST_TESTS=ON && cmake --build build-host && ctest --test-dir build-host
option(HOST_TESTS "Build native unit tests instead of firmware" OFF)
if(HOST_TESTS)
	cmake_minimum_required(VERSION 3.20)
	project(midicontrol-fw-host-tests LANGUAGES CXX)
	include(/opt/embedded/cmake/host-test.cmake)
	# Same dialect as the firmware (C++23): lib/gfx fonts are constexpr only from C++23 (constexpr std::bitset from a string)
	set(CMAKE_CXX_STANDARD 23)
	set(CMAKE_CXX_STANDARD_REQUIRED ON)
	# lib/ submodules may be empty in a fresh worktree: FW_LIB_DIR (cmake var or env) names a lib/ that has them.
	if(NOT FW_LIB_DIR)
		if(DEFINED ENV{FW_LIB_DIR})
			set(FW_LIB_DIR $ENV{FW_LIB_DIR})
		else()
			set(FW_LIB_DIR ${CMAKE_SOURCE_DIR}/lib)
		endif()
	endif()
	add_host_test_suite(logic_tests
		SOURCES    test/host/test_ble_status.cpp test/host/test_recovery.cpp test/host/test_link_stats.cpp test/host/test_indicator_bus.cpp test/host/test_status_framer.cpp test/host/test_crc8.cpp test/host/test_ram_guard.cpp test/host/test_router_core.cpp test/host/test_now_playing.cpp test/host/test_recording.cpp test/host/test_splash_guard.cpp test/host/test_stale_link.cpp test/host/test_organ_source.cpp test/host/test_indicator_writer.cpp test/host/test_song_window.cpp test/host/test_running_status.cpp test/host/test_led_logic.cpp test/host/test_settings_store.cpp test/host/test_hold_timer.cpp test/host/test_timed_splash.cpp test/host/test_pair_session.cpp
		UNDER_TEST src/logic/ble_status.cpp src/logic/recovery.cpp src/logic/link_stats.cpp src/logic/indicator_bus.cpp src/logic/status_framer.cpp src/logic/ram_guard.cpp src/logic/router_core.cpp src/logic/now_playing.cpp src/logic/recording.cpp src/logic/settings_store.cpp ${FW_LIB_DIR}/protocol/src/crc8.cpp
		INCLUDES   src/logic ${FW_LIB_DIR}/protocol/inc ${FW_LIB_DIR}/ui/inc)
	# Smoke test (P1-23): the screen exporter must still build and run against the current GUI code.
	add_test(NAME screens_export COMMAND ${CMAKE_SOURCE_DIR}/tools/screens/export.sh ${CMAKE_BINARY_DIR}/screens-png 1)
	# UI simulator flows (tools/screens/flows); needs the real lib/ui, so FW_LIB_DIR may point at another checkout.
	add_subdirectory(tools/screens screens-sim EXCLUDE_FROM_ALL)
	add_test(NAME sim_build COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target sim)
	add_test(NAME sim_flows COMMAND ${CMAKE_SOURCE_DIR}/tools/screens/run-sim.sh ${CMAKE_BINARY_DIR}/screens-sim/sim ${CMAKE_BINARY_DIR}/sim-out)
	set_tests_properties(sim_flows PROPERTIES DEPENDS sim_build)
	return()
endif()

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)
set(CMAKE_COLOR_MAKEFILE FALSE)
set(CMAKE_COLOR_DIAGNOSTICS TRUE)
set(CMAKE_TRY_COMPILE_TARGET_TYPE "STATIC_LIBRARY")

cmake_minimum_required(VERSION 3.10.0)

# Set the project name, otherwise it is based on the root folder name
#set (PROJECT "yournamehere")

# Set the device type
set(DEVICE STM32G431xx)

add_compile_definitions(DEVICE=${DEVICE})

# Power A/B builds only (plan 6.2: remote current with 1M instead of Coded S8). Never ON in a release.
option(MC_BLE_AB_PHY1M "A/B test: request 1M PHY instead of Coded S8" OFF)
if(MC_BLE_AB_PHY1M)
	add_compile_definitions(MC_BLE_AB_PHY1M=1)
endif()

# DIN OUT running status (src/logic/running_status.hpp, 2026-11-22): omits repeated status bytes and sends
# Note Off as Note On velocity 0 (shorter chords on the 31250 Bd wire). Revert with -DMIDI_RUNNING_STATUS=OFF
# if the organ misreads notes (then every message goes out in full, as before).
option(MIDI_RUNNING_STATUS "DIN OUT: running status + Note Off as Note On vel 0" ON)
if(MIDI_RUNNING_STATUS)
	add_compile_definitions(MC_MIDI_RUNNING_STATUS=1)
else()
	add_compile_definitions(MC_MIDI_RUNNING_STATUS=0)
endif()

# SYS-PC-03 (owner 2026-12-26): organ power (SSR) after the base loses the PC. All Notes Off always goes out at once.
#   -DPC_LOSS_SSR_OFF=OFF            the SSR stays on (only the 2 h backstop, SYS-IDLE-04, still switches it off)
#   -DPC_LOSS_SSR_OFF_DELAY_S=<n>    the SSR goes off n seconds after the loss (0..7199); a PC that returns cancels it
# The loss itself is declared 6 s after the last PC frame, the delay runs from there. The base is powered from USB, so a
# pulled cable cuts the SSR at once whatever is set here.
option(PC_LOSS_SSR_OFF "Switch the organ power off when the PC is lost" ON)
set(PC_LOSS_SSR_OFF_DELAY_S 0 CACHE STRING "Seconds from the PC loss to the organ power going off (0 = at once)")
if(NOT PC_LOSS_SSR_OFF_DELAY_S MATCHES "^(0|[1-9][0-9]?[0-9]?[0-9]?)$" OR PC_LOSS_SSR_OFF_DELAY_S GREATER 7199)
	message(FATAL_ERROR "PC_LOSS_SSR_OFF_DELAY_S must be whole seconds, 0 to 7199 (got '${PC_LOSS_SSR_OFF_DELAY_S}')")
endif()
if(PC_LOSS_SSR_OFF)
	add_compile_definitions(MC_PC_LOSS_SSR_OFF=1)
else()
	add_compile_definitions(MC_PC_LOSS_SSR_OFF=0)
endif()
add_compile_definitions(MC_PC_LOSS_SSR_OFF_DELAY_S=${PC_LOSS_SSR_OFF_DELAY_S})

#set(TOOLCHAIN_PREFIX "C:/Program Files (x86)/GNU Arm Embedded Toolchain/10/")

# Replace with appropriate linker script
set(LINKER_SCRIPT ${CMAKE_SOURCE_DIR}/STM32G431CBTx_FLASH.ld)

# List the source files to be compiled
set(SOURCE_BASE ${CMAKE_SOURCE_DIR}/src)
set(SOURCES
	${SOURCE_BASE}/main.cpp
	${SOURCE_BASE}/base.cpp
	${SOURCE_BASE}/display.cpp
	${SOURCE_BASE}/menu.cpp
	${SOURCE_BASE}/bluetooth.cpp
	${SOURCE_BASE}/logic/ble_status.cpp
	${SOURCE_BASE}/logic/link_stats.cpp
	${SOURCE_BASE}/logic/recovery.cpp
	${SOURCE_BASE}/logic/indicator_bus.cpp
	${SOURCE_BASE}/logic/status_framer.cpp
	${SOURCE_BASE}/logic/ram_guard.cpp
	${SOURCE_BASE}/logic/router_core.cpp
	${SOURCE_BASE}/logic/now_playing.cpp
	${SOURCE_BASE}/logic/recording.cpp
	${SOURCE_BASE}/logic/settings_store.cpp
	${SOURCE_BASE}/ram.cpp
	${SOURCE_BASE}/led.cpp
	${SOURCE_BASE}/midi.cpp
	${SOURCE_BASE}/oled.cpp
	${SOURCE_BASE}/usb.cpp
	${SOURCE_BASE}/usb_descriptors.c
	${SOURCE_BASE}/debug.cpp
	${SOURCE_BASE}/resetcause.cpp
	${SOURCE_BASE}/fault.cpp
	${SOURCE_BASE}/wdg.cpp
	${SOURCE_BASE}/settings.cpp
	${SOURCE_BASE}/router.cpp
	${CMAKE_SOURCE_DIR}/lib/bootloader/src/persist.cpp


	${CMAKE_SOURCE_DIR}/lib/gfx/src/icons.cpp
	${CMAKE_SOURCE_DIR}/lib/gfx/src/font_7x10.cpp
	${CMAKE_SOURCE_DIR}/lib/gfx/src/font_11x18.cpp

	${CMAKE_SOURCE_DIR}/lib/ui/src/menu_screen.cpp
	${CMAKE_SOURCE_DIR}/lib/ui/src/list.cpp
	${CMAKE_SOURCE_DIR}/lib/ui/src/splash_screen.cpp
	${CMAKE_SOURCE_DIR}/lib/ui/src/timed_splash.cpp
	${CMAKE_SOURCE_DIR}/lib/ui/src/paragraph_screen.cpp
	${CMAKE_SOURCE_DIR}/lib/ui/src/number_screen.cpp
	${CMAKE_SOURCE_DIR}/lib/ui/src/confirm_screen.cpp
	${CMAKE_SOURCE_DIR}/lib/ui/src/progress.cpp
	${CMAKE_SOURCE_DIR}/lib/ui/src/navigator.cpp

	${CMAKE_SOURCE_DIR}/lib/protocol/src/crc8.cpp
	${CMAKE_SOURCE_DIR}/lib/protocol/src/codec.cpp
	${CMAKE_SOURCE_DIR}/lib/protocol/src/parser.cpp

	# common
	${CMAKE_SOURCE_DIR}/lib/tinyusb/src/tusb.c
	${CMAKE_SOURCE_DIR}/lib/tinyusb/src/common/tusb_fifo.c
	# device
	${CMAKE_SOURCE_DIR}/lib/tinyusb/src/device/usbd.c
	${CMAKE_SOURCE_DIR}/lib/tinyusb/src/device/usbd_control.c
	${CMAKE_SOURCE_DIR}/lib/tinyusb/src/class/cdc/cdc_device.c
	${CMAKE_SOURCE_DIR}/lib/tinyusb/src/class/midi/midi_device.c
	${CMAKE_SOURCE_DIR}/lib/tinyusb/src/portable/st/stm32_fsdev/dcd_stm32_fsdev.c

	startup/startup_stm32g431xx.s

)



#
# User setup ends here
#



# If the project name is not set, base it on the root folder name
if (NOT DEFINED PROJECT)
	get_filename_component(PROJECT ${CMAKE_CURRENT_SOURCE_DIR} NAME)
	string(REPLACE " " "_" PROJECT ${PROJECT})
endif (NOT DEFINED PROJECT)

project(${PROJECT} LANGUAGES CXX C ASM VERSION 0.1.0)

# Set a default build type if none was specified
set(default_build_type "Debug")
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	message(STATUS "Setting build type to '${default_build_type}' as none was specified.")
	set(CMAKE_BUILD_TYPE "${default_build_type}" CACHE
			STRING "Choose the type of build." FORCE)
	# Set the possible values of build type for cmake-gui
	set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS
		"Debug" "Release")
endif()

add_executable(${PROJECT_NAME}.elf ${SOURCES})

set_target_properties(${PROJECT_NAME}.elf PROPERTIES CXX_STANDARD 23)
set_target_properties(${PROJECT_NAME}.elf PROPERTIES C_STANDARD 11)
#set_target_properties(${PROJECT_NAME}.elf PROPERTIES COMPILE_FLAGS "-save-temps") 


set(W_ERRORS "-Werror=switch -Werror=return-type -Werror=stringop-overflow -Werror=parentheses -Wfatal-errors" CACHE INTERNAL "Warning to error promotion")
set(W_IGNORED "-Wno-unused-function " CACHE INTERNAL "Supressed warnings")
set(VALIDATION_OPTS "${W_ERRORS} ${W_IGNORED} -Wall -Wextra -Wundef -Wduplicated-cond -Wduplicated-branches -Wlogical-op -Wnull-dereference -Wcast-align -Wvla -Wmissing-format-attribute -Wuninitialized -Winit-self -Wdouble-promotion -Wstrict-aliasing -Wno-unused-parameter -pedantic" CACHE INTERNAL "Sources validation options")
set(OTHER_C "-Werror=int-conversion -Werror=incompatible-pointer-types -Werror=implicit-function-declaration" CACHE INTERNAL "Other C specific options")
set(OTHER_CPP "-fno-use-cxa-atexit -Wint-to-pointer-cast -Wno-old-style-cast -Wno-volatile -Weffc++ -Wno-register -fno-exceptions -fno-threadsafe-statics" CACHE INTERNAL "Other CPP specific options")
set(OPTIMIZATIONS "-funsigned-char -funsigned-bitfields -fdiagnostics-color=always -fstack-protector-strong -finline-small-functions -findirect-inlining -fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables" CACHE INTERNAL "Optimizations options")
set(LIBS "" CACHE INTERNAL "which libs to use")

set(CMAKE_C_FLAGS     "${CMAKE_C_FLAGS} ${VALIDATION_OPTS} ${OPTIMIZATIONS} ${LIBS} ${OTHER_C} -D${DEVICE}" CACHE INTERNAL "(Project) C Compiler options")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${VALIDATION_OPTS} ${OPTIMIZATIONS} ${LIBS} ${OTHER_CPP} -D${DEVICE}" CACHE INTERNAL "(Project) C++ Compiler options")
set(CMAKE_ASM_FLAGS "${CMAKE_ASM_FLAGS} -D${DEVICE}" CACHE INTERNAL "(Project) ASM Compiler options")
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -D${DEVICE} -lm -ffreestanding -fdiagnostics-color=always -Wl,--print-memory-usage " CACHE INTERNAL "(Project) Project linker options")
#-Wl,--wrap,printf -Wl,--wrap,snprintf -Wl,--wrap,vsnprintf


target_include_directories(${PROJECT_NAME}.elf PRIVATE 
${SOURCE_BASE}
${CMAKE_SOURCE_DIR}/inc/
${CMAKE_SOURCE_DIR}/lib/
${CMAKE_SOURCE_DIR}/lib/CMSIS_5/CMSIS/Core/Include
${CMAKE_SOURCE_DIR}/lib/cmsis-device-g4/Include
${CMAKE_SOURCE_DIR}/lib/tinyusb/src/
${CMAKE_SOURCE_DIR}/lib/stmcpp
${CMAKE_SOURCE_DIR}/lib/gfx/inc/
${CMAKE_SOURCE_DIR}/lib/ui/inc/
${CMAKE_SOURCE_DIR}/lib/protocol/inc/
${CMAKE_SOURCE_DIR}/lib/bootloader/inc/

)

# Select the device definition
if (DEVICE MATCHES ^STM32H7)
	include(${CMAKE_SOURCE_DIR}/cmake/stm32h7.cmake)
elseif (DEVICE MATCHES ^STM32G4)
	include(${CMAKE_SOURCE_DIR}/cmake/stm32g4.cmake)
elseif (DEVICE MATCHES ^STM32F0)
	include(${CMAKE_SOURCE_DIR}/cmake/stm32f0.cmake)	
elseif (DEVICE MATCHES ^STM32F1)
	include(${CMAKE_SOURCE_DIR}/cmake/stm32f1.cmake)
elseif (DEVICE MATCHES ^STM32F4)
	include(${CMAKE_SOURCE_DIR}/cmake/stm32f4.cmake)
else ()
	message(FATAL_ERROR "Could not find a suitable device cmake definition for the specified device type!")
endif ()

set(HEX_FILE ${CMAKE_BINARY_DIR}/${PROJECT_NAME}.hex)
set(BIN_FILE ${CMAKE_BINARY_DIR}/${PROJECT_NAME}.bin)

add_custom_command(
	POST_BUILD
	TARGET ${PROJECT_NAME}.elf
	COMMAND ${CMAKE_OBJCOPY} -Oihex $<TARGET_FILE:${PROJECT_NAME}.elf> ${HEX_FILE}
	COMMAND ${CMAKE_OBJCOPY} -Obinary $<TARGET_FILE:${PROJECT_NAME}.elf> ${BIN_FILE}
	COMMENT "Building ${HEX_FILE} and ${BIN_FILE}"
)


# Application image with a trailer for the bootloader (lib/bootloader/README.md, "Image format"):
#   <name>-update.bin  for the PC updater (FW_UPDATE_*)
#   <name>-update.hex  at 0x08008000, filled with 0xFF up to 0x0801F800 (SWD) — a stale trailer in flash
#                      would otherwise make the bootloader refuse to start the application
include(${CMAKE_SOURCE_DIR}/lib/bootloader/cmake/bootloader.cmake)
bootlib_add_image(${PROJECT_NAME}.elf BIN ${BIN_FILE} BOARD base VERSION ${PROJECT_VERSION} APP_BASE 0x08008000 APP_END 0x0801F800)
set(APP_UPDATE_HEX ${CMAKE_BINARY_DIR}/${PROJECT_NAME}-update.hex)

# The bootloader (bootloader/, 0x08000000, 32 KB) has its own CMake project and its own flags,
# so it is built as an ExternalProject with the same toolchain. The result also includes a merged HEX
# (bootloader + application) for a single flash over SWD.
option(BUILD_BOOTLOADER "Build bootloader/ alongside the app and produce a merged hex" ON)
if(BUILD_BOOTLOADER)
	include(ExternalProject)
	set(BOOTLOADER_BINARY_DIR ${CMAKE_BINARY_DIR}/bootloader)
	set(BOOTLOADER_HEX ${BOOTLOADER_BINARY_DIR}/base-bootloader.hex)
	ExternalProject_Add(bootloader
		SOURCE_DIR ${CMAKE_SOURCE_DIR}/bootloader
		BINARY_DIR ${BOOTLOADER_BINARY_DIR}
		CMAKE_ARGS
			-DCMAKE_TOOLCHAIN_FILE=${CMAKE_SOURCE_DIR}/cmake/toolchain-arm-none-eabi.cmake
			-DCMAKE_BUILD_TYPE=Release
		BUILD_ALWAYS ON
		INSTALL_COMMAND ""
		BUILD_BYPRODUCTS ${BOOTLOADER_HEX}
	)

	set(MERGED_HEX ${CMAKE_BINARY_DIR}/${PROJECT_NAME}-full.hex)
	add_custom_target(merged_hex ALL
		COMMAND ${CMAKE_COMMAND} -DOUTPUT=${MERGED_HEX} -DINPUT1=${BOOTLOADER_HEX} -DINPUT2=${APP_UPDATE_HEX} -P ${CMAKE_SOURCE_DIR}/cmake/merge-hex.cmake
		BYPRODUCTS ${MERGED_HEX}
		COMMENT "Merging bootloader + app into ${MERGED_HEX}"
	)
	add_dependencies(merged_hex bootloader ${PROJECT_NAME}.elf)
endif()

include(${CMAKE_SOURCE_DIR}/cmake/git.cmake)
