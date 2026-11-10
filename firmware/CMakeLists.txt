# Warps test firmwares. Mirrors what stmlib/makefile.inc does for an
# FAMILY = f4xx, APPLICATION_LARGE = TRUE target (warps/makefile): same
# compiler flags and defines, every StdPeriph driver, the CMSIS system file,
# the GCC startup code and an application linker script (0x08008000): the
# fork's copy of the stmlib script, which also places .ARM.exidx.
#
#   warps_bench        times the kernels of bench/m4_kernels.cc.
#   warps_output_test  plays a slow square wave, to see whether the outputs
#                      are DC-coupled.
#
# Configure with:
#   cmake -S firmware -B build/firmware -G "MinGW Makefiles"
#         -DCMAKE_TOOLCHAIN_FILE=firmware/arm-none-eabi.cmake
#         -DBENCH_DATA_DIR=<directory with bench_data.h and bench_data.cc>
# (tools/build_firmware.py does all of this.)

cmake_minimum_required(VERSION 3.20)
project(warps_test_firmware C CXX ASM)

set(EURORACK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../eurorack" CACHE PATH
    "Checkout of the Warps LPC vocoder fork (branch lpc-vocoder)")
set(STOCK_EURORACK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../eurorack-stock" CACHE PATH
    "Checkout of github.com/pichenettes/eurorack master, with the stmlib submodule")
set(LAB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/..")
if(NOT BENCH_DATA_DIR)
  message(FATAL_ERROR "set BENCH_DATA_DIR (see tools/build_firmware.py)")
endif()

set(STM32_PATH "${STOCK_EURORACK_DIR}/stmlib/third_party/STM")
set(FW_CORE_DIR "${STM32_PATH}/CMSIS/CM3_f4xx")
set(FW_STDDRIVER_DIR "${STM32_PATH}/STM32F4xx_StdPeriph_Driver")

# stmlib/makefile.inc: ARCHFLAGS (f4xx), CCFLAGS without -Werror (newer
# compilers warn about the upstream code), INCFLAGS defines, CPPFLAGS.
set(ARCH_FLAGS -mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16
    -mthumb-interwork -funroll-loops)
set(COMMON_FLAGS -g -O2 -Wall -Wno-unused-local-typedefs -Wno-strict-aliasing
    -fasm -finline -finline-functions-called-once -fdata-sections
    -ffunction-sections -fshort-enums -fno-move-loop-invariants -fno-unwind-tables)
set(DEFINES GCC_ARMCM4 STM32F40_41xxx STM32F4XX ARM_MATH_CM4 __FPU_PRESENT
    APPLICATION F_CPU=168000000L F_CRYSTAL=8000000L HSE_VALUE=8000000L
    USE_STDPERIPH_DRIVER SYSCLK_FREQ_168MHz=168000000L)

file(GLOB STDPERIPH_SOURCES "${FW_STDDRIVER_DIR}/src/*.c")

# A Warps application named name, from the given sources plus the stock Warps
# drivers, CMSIS and StdPeriph; writes name.elf and name.bin.
function(add_warps_firmware name)
  add_executable(${name}
    ${ARGN}
    "${STOCK_EURORACK_DIR}/warps/drivers/codec.cc"
    "${STOCK_EURORACK_DIR}/warps/drivers/leds.cc"
    "${STOCK_EURORACK_DIR}/warps/drivers/switches.cc"
    "${STOCK_EURORACK_DIR}/warps/drivers/system.cc"
    "${FW_CORE_DIR}/system_stm32f4xx.c"
    "${FW_CORE_DIR}/startup/gcc/startup_stm32f4xx.s"
    ${STDPERIPH_SOURCES})
  set_target_properties(${name} PROPERTIES SUFFIX ".elf")
  target_include_directories(${name} PRIVATE
    "${STOCK_EURORACK_DIR}" "${STM32_PATH}" "${FW_CORE_DIR}" "${FW_CORE_DIR}/startup/gcc"
    "${FW_STDDRIVER_DIR}/inc")
  target_compile_definitions(${name} PRIVATE ${DEFINES})
  target_compile_options(${name} PRIVATE
    ${ARCH_FLAGS}
    $<$<COMPILE_LANGUAGE:C>:${COMMON_FLAGS} -std=c99>
    $<$<COMPILE_LANGUAGE:CXX>:${COMMON_FLAGS} -std=gnu++14 -fno-exceptions -fno-rtti>
    $<$<COMPILE_LANGUAGE:ASM>:-x assembler-with-cpp>)
  target_link_options(${name} PRIVATE
    ${ARCH_FLAGS}
    "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/${name}.map"
    -Wl,--gc-sections
    -T "${EURORACK_DIR}/warps/stm32f4xx_flash_application_large.ld")
  add_custom_command(TARGET ${name} POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary ${name}.elf ${name}.bin
    COMMAND ${CMAKE_SIZE} ${name}.elf
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    BYPRODUCTS ${name}.bin)
endfunction()

# units.cc: stmlib's semitone tables, for the formant filter.
add_warps_firmware(warps_bench
  warps_bench.cc
  "${LAB_DIR}/bench/m4_kernels.cc"
  "${STOCK_EURORACK_DIR}/stmlib/dsp/units.cc"
  "${BENCH_DATA_DIR}/bench_data.cc")
# The fork's LPC vocoder is included as "lpc_vocoder.h", so that every
# "warps/..." include resolves to the stock code.
target_include_directories(warps_bench PRIVATE
  "${EURORACK_DIR}/warps/dsp" "${LAB_DIR}/bench" "${BENCH_DATA_DIR}")

add_warps_firmware(warps_output_test warps_output_test.cc)
