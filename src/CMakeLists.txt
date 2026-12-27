cmake_minimum_required(VERSION 3.16)
project(aloop C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(ALOOP_SANITIZER_OF_TSan thread)
set(ALOOP_SANITIZER_OF_RTSan realtime)
if(DEFINED ALOOP_SANITIZER_OF_${CMAKE_BUILD_TYPE})
  set(ALOOP_SANITIZER ${ALOOP_SANITIZER_OF_${CMAKE_BUILD_TYPE}})
  if(ALOOP_SANITIZER STREQUAL "realtime")
    if(NOT (CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 20))
      message(FATAL_ERROR "the RTSan build type needs clang 20 or later for -fsanitize=realtime; configure with CXX=clang++-20")
    endif()
  endif()
  add_compile_options(-g -fno-omit-frame-pointer -fsanitize=${ALOOP_SANITIZER})
  add_link_options(-fsanitize=${ALOOP_SANITIZER})
endif()
add_compile_options(-O3 -Wall -fno-math-errno -fno-trapping-math)
set(ALOOP_X86_LEVEL "x86-64-v2" CACHE STRING "x86-64 micro-architecture level for x86 builds; empty keeps the compiler default")
if(NOT ALOOP_MCPU AND ALOOP_X86_LEVEL AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  add_compile_options(-march=${ALOOP_X86_LEVEL})
endif()
set(ALOOP_MCPU "" CACHE STRING "optional -mcpu for a single-board build; empty builds one binary that runs on every CPU of the architecture")
set(ALOOP_ARM_TUNE "cortex-a53" CACHE STRING "-mtune of the one aarch64 binary when ALOOP_MCPU is empty: schedules for the in-order Cortex-A53, the slowest core it runs on, and keeps the ARMv8.0 instruction set that the A53, A72 and A76 all run; empty keeps the compiler default")
set(ALOOP_IS_AARCH64 FALSE)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64")
  set(ALOOP_IS_AARCH64 TRUE)
endif()
if(ALOOP_MCPU)
  add_compile_options(-mcpu=${ALOOP_MCPU})
elseif(ALOOP_ARM_TUNE AND ALOOP_IS_AARCH64)
  add_compile_options(-mtune=${ALOOP_ARM_TUNE})
endif()
if(ALOOP_IS_AARCH64)
  include(CheckCXXCompilerFlag)
  check_cxx_compiler_flag(-mno-outline-atomics ALOOP_HAS_INLINE_ATOMICS_FLAG)
  if(ALOOP_HAS_INLINE_ATOMICS_FLAG)
    add_compile_options(-mno-outline-atomics)
  endif()
endif()

set(DSP_SOURCES
  dsp/audio_thread.cpp
  dsp/loop_engine.cpp
  dsp/sample_pool.cpp
  dsp/coded_drum_machine.c
  dsp/coded_kits.cpp
  host/lv2_host.cpp
  link/link_bridge.cpp
  link/grid_share.cpp
  control/telemetry.cpp
  control/midi.cpp
  control/apc_grid.cpp
  control/apc_leds.cpp
  control/midi_clock.cpp
  control/remote_control.cpp
  storage/usb_recorder.cpp
  storage/daw_projects.cpp
  storage/performance_store.cpp
  dsp/rt_arena.cpp
  display/status.cpp
  display/text_layout.cpp
  display/canvas.cpp
  display/gui.cpp
  display/drivers.cpp
  display/display.cpp
  main.cpp
)

include(${CMAKE_CURRENT_SOURCE_DIR}/faust_stages.cmake)
set(ALOOP_FAUST_VARIANT shipped CACHE STRING "Faust flag variant from src/faust_stages.cmake that the aloop_faust_stages target generates for the witnesses")
add_custom_target(aloop_faust_stages
  COMMAND ${CMAKE_COMMAND} -DALOOP_FAUST_OUT=${CMAKE_BINARY_DIR}/faust-stages -DALOOP_FAUST_VARIANT=${ALOOP_FAUST_VARIANT} -P ${CMAKE_CURRENT_SOURCE_DIR}/faust_stages.cmake
  VERBATIM)

find_package(PkgConfig REQUIRED)
pkg_check_modules(ALSA REQUIRED alsa)
pkg_check_modules(LILV lilv-0)

include(FetchContent)
FetchContent_Declare(abletonlink
  GIT_REPOSITORY https://github.com/Ableton/link.git
  GIT_TAG        Link-3.1.3
  GIT_SUBMODULES_RECURSE TRUE)
set(LINK_INCLUDE "")
FetchContent_GetProperties(abletonlink)
if(NOT abletonlink_POPULATED)
  FetchContent_Populate(abletonlink)
endif()
if(abletonlink_SOURCE_DIR)
  set(LINK_INCLUDE ${abletonlink_SOURCE_DIR}/include ${abletonlink_SOURCE_DIR}/modules/asio-standalone/asio/include)
endif()

set_source_files_properties(control/midi.cpp PROPERTIES COMPILE_OPTIONS "-Werror=frame-larger-than=49152")
add_executable(aloop ${DSP_SOURCES})
target_include_directories(aloop PRIVATE
  ${CMAKE_SOURCE_DIR}
  ${CMAKE_BINARY_DIR}
  ${CMAKE_SOURCE_DIR}/../effects/home/faust
  ${ALSA_INCLUDE_DIRS}
  ${LILV_INCLUDE_DIRS}
  ${LINK_INCLUDE}
)
if(LINK_INCLUDE)
  target_compile_definitions(aloop PRIVATE
    LINK_PLATFORM_LINUX=1
    ASIO_STANDALONE=1)
  target_compile_options(aloop PRIVATE -include ${CMAKE_SOURCE_DIR}/compat/musl_compat.h)
endif()
target_link_libraries(aloop PRIVATE ${ALSA_LIBRARIES} ${LILV_LIBRARIES} pthread dl z)
option(ALOOP_LTO "link-time optimisation across aloop's own sources, so calls between them can inline" ON)
if(ALOOP_LTO)
  include(CheckIPOSupported)
  check_ipo_supported(RESULT ALOOP_IPO_SUPPORTED LANGUAGES CXX)
  if(ALOOP_IPO_SUPPORTED)
    set_property(TARGET aloop PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
  endif()
endif()
set(ALOOP_PGO "" CACHE STRING "profile pass for the whole binary, Surge included: generate builds it instrumented, the aloop_pgo_train target trains it, use rebuilds it from that profile")
set(ALOOP_PGO_SECONDS 120 CACHE STRING "length in seconds of the KO rig jam that aloop_pgo_train plays")
set(ALOOP_PGO_PROFILE "" CACHE FILEPATH "profile archive written by aloop_pgo_train; ALOOP_PGO=use unpacks it into the build directory, so a rebuild of the same sources reads the same profile without training again")
set(ALOOP_PGO_GENERATE_FLAGS -fprofile-generate -fprofile-update=prefer-atomic)
set(ALOOP_PGO_USE_FLAGS -fprofile-use -fprofile-partial-training -fprofile-correction -Wno-missing-profile)
if(ALOOP_PGO AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  message(FATAL_ERROR "ALOOP_PGO uses GCC's profile flags; ${CMAKE_CXX_COMPILER_ID} is not GCC")
endif()
if(ALOOP_PGO STREQUAL "generate")
  target_compile_options(aloop PRIVATE ${ALOOP_PGO_GENERATE_FLAGS})
  target_link_options(aloop PRIVATE ${ALOOP_PGO_GENERATE_FLAGS})
elseif(ALOOP_PGO STREQUAL "use")
  if(ALOOP_PGO_PROFILE)
    execute_process(COMMAND ${CMAKE_COMMAND} -E tar xzf ${ALOOP_PGO_PROFILE} WORKING_DIRECTORY ${CMAKE_BINARY_DIR} RESULT_VARIABLE ALOOP_PGO_UNPACKED)
    if(NOT ALOOP_PGO_UNPACKED EQUAL 0)
      message(FATAL_ERROR "ALOOP_PGO_PROFILE ${ALOOP_PGO_PROFILE} could not be unpacked into ${CMAKE_BINARY_DIR}")
    endif()
  endif()
  target_compile_options(aloop PRIVATE ${ALOOP_PGO_USE_FLAGS})
elseif(ALOOP_PGO)
  message(FATAL_ERROR "ALOOP_PGO is generate, use or empty, not ${ALOOP_PGO}")
endif()

set(ALOOP_SURGE_SOURCE "" CACHE PATH "Surge XT source tree from tools/surge/fetch-surge.sh; when set, surge-common is built and linked as the keybed synth")
set(ALOOP_SURGE_PGO "" CACHE STRING "profile pass for the Surge tree alone: generate, train with surge_bench, then use; empty follows ALOOP_PGO")
if(ALOOP_SURGE_SOURCE)
  set(SURGE_SKIP_JUCE_FOR_RACK ON CACHE BOOL "" FORCE)
  set(SURGE_SKIP_LUA ON CACHE BOOL "" FORCE)
  set(SURGE_BUILD_TESTRUNNER OFF CACHE BOOL "" FORCE)
  set(SURGE_BUILD_XT OFF CACHE BOOL "" FORCE)
  set(SURGE_BUILD_FX OFF CACHE BOOL "" FORCE)
  set(SURGE_BUILD_CLAP OFF CACHE BOOL "" FORCE)
  set(SURGE_BUILD_LV2 OFF CACHE BOOL "" FORCE)
  set(SURGE_BUILD_PYTHON_BINDINGS OFF CACHE BOOL "" FORCE)
  set(ENABLE_LTO OFF CACHE BOOL "" FORCE)
  option(ALOOP_SURGE_SEND_EFFECTS_ONLY "build only the Surge effects aloop's send slots use, reverb2 and delay: Airwindows is skipped, spawn_effect (tools/surge/patches/send-effects-only.patch) makes no other type and the other effect sources leave surge-common" ON)
  if(ALOOP_SURGE_SEND_EFFECTS_ONLY)
    file(STRINGS ${ALOOP_SURGE_SOURCE}/src/common/dsp/Effect.cpp ALOOP_SURGE_SEND_EFFECTS_PATCHED REGEX "ALOOP_SURGE_SEND_EFFECTS_ONLY")
    if(NOT ALOOP_SURGE_SEND_EFFECTS_PATCHED)
      message(FATAL_ERROR "${ALOOP_SURGE_SOURCE} predates tools/surge/patches/send-effects-only.patch: run tools/surge/fetch-surge.sh again or configure with -DALOOP_SURGE_SEND_EFFECTS_ONLY=OFF")
    endif()
    set(SURGE_SKIP_AIRWINDOWS ON CACHE BOOL "" FORCE)
  endif()
  include(CheckIncludeFileCXX)
  check_include_file_cxx(execinfo.h ALOOP_HAVE_EXECINFO)
  if(NOT ALOOP_HAVE_EXECINFO)
    include_directories(BEFORE SYSTEM ${CMAKE_SOURCE_DIR}/../tools/surge/musl-shim)
  endif()
  get_directory_property(ALOOP_SAVED_OPTIONS COMPILE_OPTIONS)
  set(ALOOP_SURGE_OPTIONS ${ALOOP_SAVED_OPTIONS})
  list(REMOVE_ITEM ALOOP_SURGE_OPTIONS -Wall)
  set(ALOOP_SURGE_PASS ${ALOOP_PGO})
  if(ALOOP_SURGE_PGO)
    set(ALOOP_SURGE_PASS ${ALOOP_SURGE_PGO})
  endif()
  set(ALOOP_SURGE_PASS_FLAGS "")
  if(ALOOP_SURGE_PASS STREQUAL "generate")
    set(ALOOP_SURGE_PASS_FLAGS ${ALOOP_PGO_GENERATE_FLAGS} -Wno-error=stringop-overflow)
  elseif(ALOOP_SURGE_PASS STREQUAL "use")
    set(ALOOP_SURGE_PASS_FLAGS ${ALOOP_PGO_USE_FLAGS} -Wno-error=stringop-overflow -Wno-error=coverage-mismatch)
  endif()
  list(APPEND ALOOP_SURGE_OPTIONS ${ALOOP_SURGE_PASS_FLAGS})
  set_directory_properties(PROPERTIES COMPILE_OPTIONS "${ALOOP_SURGE_OPTIONS}")
  add_subdirectory(${ALOOP_SURGE_SOURCE} ${CMAKE_BINARY_DIR}/surge EXCLUDE_FROM_ALL)
  set_directory_properties(PROPERTIES COMPILE_OPTIONS "${ALOOP_SAVED_OPTIONS}")
  if(ALOOP_SURGE_SEND_EFFECTS_ONLY)
    target_compile_definitions(surge-common PRIVATE ALOOP_SURGE_SEND_EFFECTS_ONLY=1)
    get_target_property(ALOOP_SURGE_COMMON_SOURCES surge-common SOURCES)
    list(FILTER ALOOP_SURGE_COMMON_SOURCES EXCLUDE REGEX "dsp/effects/(airwindows/.*|chowdsp/(exciter|spring_reverb|tape)/.*|chowdsp/(CHOW|Exciter|Neuron|SpringReverb|Tape)Effect|(AudioInput|Bonsai|Combulator|Conditioner|Convolution|Distortion|Flanger|FloatyDelay|FrequencyShifter|GraphicEQ11Band|MSTool|Nimbus|ParametricEQ3Band|Phaser|Resonator|Reverb1|RingModulator|RotarySpeaker|Treemonster|Vocoder|WaveShaper)Effect)\\.cpp$")
    set_property(TARGET surge-common PROPERTY SOURCES ${ALOOP_SURGE_COMMON_SOURCES})
  endif()
  add_library(aloop_surge STATIC dsp/surge_synth.cpp)
  set_target_properties(aloop_surge PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
  target_include_directories(aloop_surge PRIVATE ${CMAKE_SOURCE_DIR})
  target_compile_options(aloop_surge PRIVATE -Wno-all ${ALOOP_SURGE_PASS_FLAGS})
  target_link_libraries(aloop_surge PUBLIC surge::surge-common)
  if(ALOOP_SURGE_PASS STREQUAL "generate")
    target_link_options(aloop_surge PUBLIC ${ALOOP_PGO_GENERATE_FLAGS})
  endif()
  target_link_libraries(aloop PRIVATE aloop_surge)
  target_compile_definitions(aloop PRIVATE ALOOP_HAVE_SURGE=1)
  add_executable(surge_bench EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/../tools/surge-bench/bench.cpp dsp/rt_arena.cpp)
  target_include_directories(surge_bench PRIVATE ${CMAKE_SOURCE_DIR})
  target_link_libraries(surge_bench PRIVATE aloop_surge pthread)
  add_executable(synth_audition EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/../tools/synth-audition/audition.cpp dsp/rt_arena.cpp dsp/loop_engine.cpp dsp/sample_pool.cpp)
  target_include_directories(synth_audition PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/dsp)
  target_link_libraries(synth_audition PRIVATE aloop_surge pthread)
  add_executable(patch_bench EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/../tools/patch-bench/play.cpp dsp/rt_arena.cpp)
  target_include_directories(patch_bench PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/dsp)
  target_link_libraries(patch_bench PRIVATE aloop_surge pthread)
  add_executable(surge_lookahead EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/../test/synth-lookahead/test.cpp dsp/rt_arena.cpp)
  target_include_directories(surge_lookahead PRIVATE ${CMAKE_SOURCE_DIR})
  target_link_libraries(surge_lookahead PRIVATE aloop_surge pthread)
  add_executable(synth_patch_sound EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/../test/synth-patch/sound.cpp dsp/rt_arena.cpp)
  target_include_directories(synth_patch_sound PRIVATE ${CMAKE_SOURCE_DIR})
  target_link_libraries(synth_patch_sound PRIVATE aloop_surge pthread)
else()
  target_sources(aloop PRIVATE dsp/surge_synth_stub.cpp)
endif()

set(ALOOP_PGO_TRAINERS aloop)
set(ALOOP_PGO_SURGE_BENCH "")
if(TARGET surge_bench)
  list(APPEND ALOOP_PGO_TRAINERS surge_bench)
  set(ALOOP_PGO_SURGE_BENCH $<TARGET_FILE:surge_bench>)
endif()
add_custom_target(aloop_pgo_train
  COMMAND sh ${CMAKE_SOURCE_DIR}/../tools/host-build/pgo-train.sh $<TARGET_FILE:aloop> ${CMAKE_BINARY_DIR} ${ALOOP_PGO_SECONDS} ${ALOOP_PGO_SURGE_BENCH}
  DEPENDS ${ALOOP_PGO_TRAINERS}
  USES_TERMINAL
  VERBATIM)
