cmake_minimum_required(VERSION 3.20)
project(vocoder_lab CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(EURORACK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../eurorack" CACHE PATH
    "Checkout of github.com/pichenettes/eurorack, with the stmlib submodule")
if(NOT EXISTS "${EURORACK_DIR}/stmlib/stmlib.h")
  message(FATAL_ERROR "stmlib not found under ${EURORACK_DIR}: run "
                      "'git submodule update --init stmlib' in the eurorack checkout")
endif()

# The stock Warps DSP, built as on the Warps desktop test harness (-DTEST).
add_library(warps_dsp STATIC
  "${EURORACK_DIR}/warps/dsp/filter_bank.cc"
  "${EURORACK_DIR}/warps/dsp/modulator.cc"
  "${EURORACK_DIR}/warps/dsp/oscillator.cc"
  "${EURORACK_DIR}/warps/dsp/vocoder.cc"
  "${EURORACK_DIR}/warps/resources.cc"
  "${EURORACK_DIR}/stmlib/dsp/units.cc"
  "${EURORACK_DIR}/stmlib/utils/random.cc")
target_include_directories(warps_dsp PUBLIC "${EURORACK_DIR}")
# _USE_MATH_DEFINES: M_PI is not defined by default on Windows toolchains.
target_compile_definitions(warps_dsp PUBLIC TEST _USE_MATH_DEFINES)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  # Upstream code: silence warnings we are not going to fix there.
  target_compile_options(warps_dsp PRIVATE -w)
endif()

add_executable(render src/render.cc)
target_link_libraries(render PRIVATE warps_dsp)
if(WIN32)
  # The Microsoft C runtime deprecates fopen in favour of fopen_s.
  target_compile_definitions(render PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(render PRIVATE -Wall -Wextra)
endif()

# Desktop copy of the Warps bootloader's receiver, to check firmware WAVs
# before playing them into a module.
add_executable(qpsk_decode
  src/qpsk_decode.cc
  "${EURORACK_DIR}/stm_audio_bootloader/qpsk/demodulator.cc"
  "${EURORACK_DIR}/stm_audio_bootloader/qpsk/packet_decoder.cc")
target_include_directories(qpsk_decode PRIVATE "${EURORACK_DIR}" src)
target_compile_definitions(qpsk_decode PRIVATE TEST _USE_MATH_DEFINES)
if(WIN32)
  target_compile_definitions(qpsk_decode PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
