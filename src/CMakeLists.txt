cmake_minimum_required(VERSION 3.16)
project(aloop CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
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
  host/lv2_host.cpp
  link/link_bridge.cpp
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

get_filename_component(ALOOP_REPO_DIR ${CMAKE_SOURCE_DIR}/.. ABSOLUTE)
set(ALOOP_FAUST_SCALAR -scal -mcd 0 -nvi -ct 0)
set(ALOOP_FAUST_VECTOR -vec -fun -dfs -vs 32 -nvi -ct 0)
find_program(FAUST_BIN faust)
set(ALOOP_FAUST_GENERATE_DEFAULT OFF)
if(FAUST_BIN AND NOT (EXISTS ${CMAKE_BINARY_DIR}/loop_pre.cpp AND EXISTS ${CMAKE_BINARY_DIR}/loop_post.cpp))
  set(ALOOP_FAUST_GENERATE_DEFAULT ON)
endif()
option(ALOOP_FAUST_GENERATE "generate every Faust stage with faust during the build; OFF takes the C++ that CI pre-generates into the build directory" ${ALOOP_FAUST_GENERATE_DEFAULT})
file(GLOB ALOOP_FAUST_SOURCES CONFIGURE_DEPENDS ${ALOOP_REPO_DIR}/dsp/*.dsp ${ALOOP_REPO_DIR}/effects/home/faust/*.dsp ${ALOOP_REPO_DIR}/effects/home/faust/*.lib ${ALOOP_REPO_DIR}/effects/home/faust/*.h)
set(ALOOP_FAUST_OUTPUTS "")
function(aloop_faust_stage output class dsp)
  set(generated ${CMAKE_BINARY_DIR}/${output})
  if(ALOOP_FAUST_GENERATE)
    if(NOT FAUST_BIN)
      message(FATAL_ERROR "ALOOP_FAUST_GENERATE is ON but faust was not found")
    endif()
    add_custom_command(
      OUTPUT ${generated}
      COMMAND ${FAUST_BIN} -lang cpp ${ARGN} -cn ${class} -I dsp -I effects/home/faust ${dsp} -o ${generated}
      COMMAND sh tools/faust-sites/remember-per-site.sh ${generated}
      WORKING_DIRECTORY ${ALOOP_REPO_DIR}
      DEPENDS ${ALOOP_FAUST_SOURCES} ${ALOOP_REPO_DIR}/tools/faust-sites/remember-per-site.sh
      COMMENT "Generating ${output} (${class}) from ${dsp}"
      VERBATIM)
  elseif(NOT EXISTS ${generated})
    message(FATAL_ERROR "${output} is not pre-generated in ${CMAKE_BINARY_DIR} and ALOOP_FAUST_GENERATE is OFF: pre-generate it or install faust")
  endif()
  set(ALOOP_FAUST_OUTPUTS ${ALOOP_FAUST_OUTPUTS} ${generated} PARENT_SCOPE)
endfunction()
aloop_faust_stage(loop_pre.cpp AloopPreDsp dsp/aloop_pre.dsp ${ALOOP_FAUST_SCALAR})
aloop_faust_stage(loop_post.cpp AloopPostDsp dsp/aloop_post.dsp ${ALOOP_FAUST_VECTOR})
add_custom_target(faust_loop DEPENDS ${ALOOP_FAUST_OUTPUTS})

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
add_dependencies(aloop faust_loop)
option(ALOOP_LTO "link-time optimisation across aloop's own sources, so calls between them can inline" ON)
if(ALOOP_LTO)
  include(CheckIPOSupported)
  check_ipo_supported(RESULT ALOOP_IPO_SUPPORTED LANGUAGES CXX)
  if(ALOOP_IPO_SUPPORTED)
    set_property(TARGET aloop PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
  endif()
endif()
set(ALOOP_PGO "" CACHE STRING "profile pass for aloop's own sources: generate builds an instrumented aloop, the aloop_pgo_train target plays the KO rig jam on it, use rebuilds aloop from that profile")
set(ALOOP_PGO_SECONDS 120 CACHE STRING "length in seconds of the jam that aloop_pgo_train plays")
if(ALOOP_PGO STREQUAL "generate")
  target_compile_options(aloop PRIVATE -fprofile-generate -fprofile-update=prefer-atomic)
  target_link_options(aloop PRIVATE -fprofile-generate -fprofile-update=prefer-atomic)
elseif(ALOOP_PGO STREQUAL "use")
  target_compile_options(aloop PRIVATE -fprofile-use -fprofile-partial-training -fprofile-correction -Wno-missing-profile)
endif()
add_custom_target(aloop_pgo_train
  COMMAND sh ${CMAKE_SOURCE_DIR}/../tools/host-build/pgo-train.sh $<TARGET_FILE:aloop> ${CMAKE_BINARY_DIR}/CMakeFiles/aloop.dir ${CMAKE_BINARY_DIR}/pgo-train ${ALOOP_PGO_SECONDS}
  DEPENDS aloop
  USES_TERMINAL
  VERBATIM)

set(ALOOP_SURGE_SOURCE "" CACHE PATH "Surge XT source tree from tools/surge/fetch-surge.sh; when set, surge-common is built and linked as the keybed synth")
set(ALOOP_SURGE_PGO "" CACHE STRING "profile pass for the Surge tree only: generate, train with surge_bench, then use")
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
  include(CheckIncludeFileCXX)
  check_include_file_cxx(execinfo.h ALOOP_HAVE_EXECINFO)
  if(NOT ALOOP_HAVE_EXECINFO)
    include_directories(BEFORE SYSTEM ${CMAKE_SOURCE_DIR}/../tools/surge/musl-shim)
  endif()
  get_directory_property(ALOOP_SAVED_OPTIONS COMPILE_OPTIONS)
  set(ALOOP_SURGE_OPTIONS ${ALOOP_SAVED_OPTIONS})
  list(REMOVE_ITEM ALOOP_SURGE_OPTIONS -Wall)
  if(ALOOP_SURGE_PGO STREQUAL "generate")
    list(APPEND ALOOP_SURGE_OPTIONS -fprofile-generate -Wno-error=stringop-overflow)
  elseif(ALOOP_SURGE_PGO STREQUAL "use")
    list(APPEND ALOOP_SURGE_OPTIONS -fprofile-use -Wno-missing-profile -Wno-error=stringop-overflow -Wno-error=coverage-mismatch)
  endif()
  set_directory_properties(PROPERTIES COMPILE_OPTIONS "${ALOOP_SURGE_OPTIONS}")
  add_subdirectory(${ALOOP_SURGE_SOURCE} ${CMAKE_BINARY_DIR}/surge EXCLUDE_FROM_ALL)
  set_directory_properties(PROPERTIES COMPILE_OPTIONS "${ALOOP_SAVED_OPTIONS}")
  add_library(aloop_surge STATIC dsp/surge_synth.cpp)
  set_target_properties(aloop_surge PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
  target_include_directories(aloop_surge PRIVATE ${CMAKE_SOURCE_DIR})
  target_compile_options(aloop_surge PRIVATE -Wno-all)
  target_link_libraries(aloop_surge PUBLIC surge::surge-common)
  if(ALOOP_SURGE_PGO STREQUAL "generate")
    target_link_options(aloop_surge PUBLIC -fprofile-generate)
  endif()
  target_link_libraries(aloop PRIVATE aloop_surge)
  target_compile_definitions(aloop PRIVATE ALOOP_HAVE_SURGE=1)
  add_executable(surge_bench EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/../tools/surge-bench/bench.cpp dsp/rt_arena.cpp)
  target_include_directories(surge_bench PRIVATE ${CMAKE_SOURCE_DIR})
  target_link_libraries(surge_bench PRIVATE aloop_surge pthread)
  add_executable(surge_lookahead EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/../test/synth-lookahead/test.cpp dsp/rt_arena.cpp)
  target_include_directories(surge_lookahead PRIVATE ${CMAKE_SOURCE_DIR})
  target_link_libraries(surge_lookahead PRIVATE aloop_surge pthread)
else()
  target_sources(aloop PRIVATE dsp/surge_synth_stub.cpp)
endif()
