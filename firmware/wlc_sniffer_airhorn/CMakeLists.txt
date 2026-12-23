cmake_minimum_required(VERSION 3.16)
# Experimental GPL combined image; the stable Arduino sketch is not rewritten.
set(ENV{IDF_COMPONENT_MANAGER} "0")
if(NOT WLC_DEPS_DIR)
    message(FATAL_ERROR "Pass -DWLC_DEPS_DIR=<prepared Arduino/NimBLE/ESP-SDR directory>")
endif()
get_filename_component(WLC_DEPS_DIR "${WLC_DEPS_DIR}" ABSOLUTE)
execute_process(COMMAND git -C "$ENV{IDF_PATH}" rev-parse HEAD
    OUTPUT_VARIABLE idf_commit OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE idf_git_result)
if(NOT idf_git_result EQUAL 0 OR NOT idf_commit STREQUAL "b774170ff46c393eeb5e495ea37936038d3f4f4f")
    message(FATAL_ERROR "Use the pinned ESP-IDF v5.5.5 commit; Arduino 3.3.11 cannot use upstream's 6.2 SDK")
endif()
set(EXTRA_COMPONENT_DIRS "${WLC_DEPS_DIR}/arduino" "${WLC_DEPS_DIR}/esp-sdr/components/esp-dsp")
# Human release identity; the source revision remains diagnostic metadata.
string(TIMESTAMP WLC_BUILD_DATE "%Y-%m-%d" UTC)
string(TIMESTAMP WLC_BUILD_VERSION "%Y.%m.%d" UTC)
# A build host gets the tree without .git, so the publisher passes -DWLC_SOURCE_REVISION=<commit>.
if(NOT WLC_SOURCE_REVISION)
    execute_process(COMMAND git -C "${CMAKE_CURRENT_LIST_DIR}" rev-parse --short=12 HEAD
        OUTPUT_VARIABLE WLC_SOURCE_REVISION OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
endif()
if(NOT WLC_SOURCE_REVISION)
    set(WLC_SOURCE_REVISION "source-archive")
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# Arduino's asserts compile the build machine's folders into the image. A published image must not
# name them. The replacement is as long as the original, so nothing else in the image moves.
string(LENGTH "${WLC_DEPS_DIR}" deps_length)
math(EXPR deps_padding "${deps_length} - 4")
string(REPEAT "_" ${deps_padding} deps_padding)
idf_build_set_property(COMPILE_OPTIONS "-fmacro-prefix-map=${WLC_DEPS_DIR}=/src${deps_padding}" APPEND)
project(wlc_sniffer_sdr)
