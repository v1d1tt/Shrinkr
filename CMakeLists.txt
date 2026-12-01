cmake_minimum_required(VERSION 3.28)
project(shrinkr VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Strict warnings for our own code only (not for GoogleTest).
set(SHRINKR_WARNINGS -Wall -Wextra -Wpedantic -Wconversion -Werror)

# The core library: every algorithm lives here.
add_library(shrinkr_core
  core/src/crc32.cpp
  core/src/gzip.cpp
)
target_include_directories(shrinkr_core PUBLIC core/include)
target_compile_options(shrinkr_core PRIVATE ${SHRINKR_WARNINGS})

if(EMSCRIPTEN)
  # Browser build: shrinkr.mjs (ES module factory) + shrinkr.wasm.
  add_executable(shrinkr_wasm wasm/bindings.cpp)
  target_link_libraries(shrinkr_wasm PRIVATE shrinkr_core)
  target_compile_options(shrinkr_wasm PRIVATE ${SHRINKR_WARNINGS})
  set_target_properties(shrinkr_wasm PROPERTIES OUTPUT_NAME shrinkr SUFFIX ".mjs")
  target_link_options(shrinkr_wasm PRIVATE
    -sMODULARIZE=1
    -sEXPORT_ES6=1
    -sENVIRONMENT=worker,node
    -sALLOW_MEMORY_GROWTH=1
    -sFILESYSTEM=0
    -sEXPORTED_FUNCTIONS=_malloc,_free,_sh_gzip_create,_sh_gzip_update,_sh_gzip_finish,_sh_gzip_out_ptr,_sh_gzip_out_len,_sh_gzip_out_clear,_sh_gzip_crc,_sh_gzip_destroy
    -sEXPORTED_RUNTIME_METHODS=HEAPU8
  )
  return()
endif()

# Native command-line tool (tests, differential checks, later benchmarks).
add_executable(shrinkr-cli cli/main.cpp)
target_link_libraries(shrinkr-cli PRIVATE shrinkr_core)
target_compile_options(shrinkr-cli PRIVATE ${SHRINKR_WARNINGS})

option(SHRINKR_TESTS "Build the GoogleTest suite" ON)
if(SHRINKR_TESTS)
  include(FetchContent)
  FetchContent_Declare(googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.18.0.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(googletest)

  enable_testing()
  add_executable(shrinkr_tests
    core/tests/crc32_test.cpp
    core/tests/gzip_test.cpp
  )
  target_link_libraries(shrinkr_tests PRIVATE shrinkr_core GTest::gtest_main)
  target_compile_options(shrinkr_tests PRIVATE ${SHRINKR_WARNINGS})
  include(GoogleTest)
  gtest_discover_tests(shrinkr_tests)

  # Differential test: the system gunzip must open our output.
  add_test(NAME gunzip_opens_our_gz
    COMMAND ${CMAKE_COMMAND}
      -DCLI=$<TARGET_FILE:shrinkr-cli>
      -DWORK=${CMAKE_CURRENT_BINARY_DIR}/difftest
      -P ${CMAKE_CURRENT_SOURCE_DIR}/core/tests/gunzip_diff.cmake)
endif()
