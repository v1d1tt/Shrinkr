cmake_minimum_required(VERSION 3.28)
project(shrinkr VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Strict warnings for our own code only (not for GoogleTest).
set(SHRINKR_WARNINGS -Wall -Wextra -Wpedantic -Wconversion -Werror)

option(SHRINKR_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
if(SHRINKR_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

# The core library: every algorithm lives here.
add_library(shrinkr_core
  core/src/crc32.cpp
  core/src/deflate.cpp
  core/src/deflate_block.cpp
  core/src/deflate_max.cpp
  core/src/bwt.cpp
  core/src/rans.cpp
  core/src/sais.cpp
  core/src/shr.cpp
  core/src/gzip.cpp
  core/src/zip.cpp
  core/src/huffman.cpp
  core/src/inflate.cpp
  core/src/md5.cpp
  core/src/flac/decoder.cpp
  core/src/flac/encoder.cpp
  core/src/flac/lpc.cpp
  core/src/flac/wav.cpp
  core/src/mp4/reader.cpp
  core/src/mp4/writer.cpp
  core/src/image.cpp
  core/src/zlib.cpp
  core/src/png_read.cpp
  core/src/png_write.cpp
  core/src/quantize.cpp
  core/src/jpeg.cpp
  core/src/quality.cpp
)
target_include_directories(shrinkr_core PUBLIC core/include)
target_compile_options(shrinkr_core PRIVATE ${SHRINKR_WARNINGS})

if(EMSCRIPTEN)
  # The decoder reports bad input with C++ exceptions. Emscripten turns them
  # off by default (a throw aborts the module), so use native wasm
  # exceptions, at compile and at link time.
  target_compile_options(shrinkr_core PUBLIC -fwasm-exceptions)
  target_link_options(shrinkr_core PUBLIC -fwasm-exceptions)
  option(SHRINKR_WASM_SIMD "Compile with WebAssembly SIMD (-msimd128)" OFF)
  if(SHRINKR_WASM_SIMD)
    target_compile_options(shrinkr_core PRIVATE -msimd128)
  endif()
  # Browser build: shrinkr.mjs (ES module factory) + shrinkr.wasm.
  add_executable(shrinkr_wasm wasm/result.cpp wasm/bindings.cpp wasm/media_bindings.cpp wasm/image_bindings.cpp)
  target_link_libraries(shrinkr_wasm PRIVATE shrinkr_core)
  target_compile_options(shrinkr_wasm PRIVATE ${SHRINKR_WARNINGS})
  set_target_properties(shrinkr_wasm PROPERTIES OUTPUT_NAME shrinkr SUFFIX ".mjs")
  target_link_options(shrinkr_wasm PRIVATE
    -sMODULARIZE=1
    -sEXPORT_ES6=1
    -sENVIRONMENT=worker,node
    -sALLOW_MEMORY_GROWTH=1
    -sMAXIMUM_MEMORY=4GB
    -sFILESYSTEM=0
    -sEXPORTED_FUNCTIONS=_malloc,_free,_sh_gzip_create,_sh_gzip_update,_sh_gzip_finish,_sh_gzip_out_ptr,_sh_gzip_out_len,_sh_gzip_out_clear,_sh_gzip_crc,_sh_gzip_destroy,_sh_gunzip,_sh_gzip_max,_sh_shr,_sh_unshr,_sh_zip_create,_sh_zip_add,_sh_zip_finish,_sh_zip_destroy,_sh_unzip,_sh_crc32,_sh_crc32_bytewise
    -sEXPORTED_RUNTIME_METHODS=HEAPU8
  )
  return()
endif()

# Native command-line tool (tests, differential checks, later benchmarks).
add_executable(shrinkr-cli cli/main.cpp cli/media.cpp cli/image.cpp)
target_link_libraries(shrinkr-cli PRIVATE shrinkr_core)
target_compile_options(shrinkr-cli PRIVATE ${SHRINKR_WARNINGS})

# Benchmark against gzip -9, zopfli, bzip2 -9 and xz -9 (bench/bench.cpp).
add_executable(shrinkr-bench bench/bench.cpp)
target_link_libraries(shrinkr-bench PRIVATE shrinkr_core)
target_compile_options(shrinkr-bench PRIVATE ${SHRINKR_WARNINGS})

# Fuzz target for the decoders. With clang's libFuzzer (Linux CI) it is a
# real fuzzer; elsewhere it links a small random-mutation driver.
option(SHRINKR_FUZZ "Build the fuzz targets" OFF)
if(SHRINKR_FUZZ)
  include(CheckCXXSourceCompiles)
  set(CMAKE_REQUIRED_FLAGS -fsanitize=fuzzer)
  check_cxx_source_compiles("#include <cstdint>
    #include <cstddef>
    extern \"C\" int LLVMFuzzerTestOneInput(const uint8_t*, size_t) { return 0; }" SHRINKR_HAVE_LIBFUZZER)
  unset(CMAKE_REQUIRED_FLAGS)
  foreach(target inflate_fuzz shr_fuzz flac_fuzz mp4_fuzz png_fuzz zip_fuzz)
    if(SHRINKR_HAVE_LIBFUZZER)
      add_executable(${target} core/fuzz/${target}.cpp)
      target_compile_options(${target} PRIVATE -fsanitize=fuzzer)
      target_link_options(${target} PRIVATE -fsanitize=fuzzer)
    else()
      add_executable(${target} core/fuzz/${target}.cpp core/fuzz/standalone_main.cpp)
    endif()
    target_link_libraries(${target} PRIVATE shrinkr_core)
  endforeach()
endif()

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
  find_package(ZLIB REQUIRED)  # reference implementation for differential tests only
  add_executable(shrinkr_tests
    core/tests/bwt_test.cpp
    core/tests/crc32_test.cpp
    core/tests/deflate_max_test.cpp
    core/tests/gzip_test.cpp
    core/tests/zip_test.cpp
    core/tests/huffman_test.cpp
    core/tests/inflate_test.cpp
    core/tests/shr_test.cpp
    core/tests/zlib_diff_test.cpp
    core/tests/flac_test.cpp
    core/tests/mp4_test.cpp
    core/tests/png_test.cpp
    core/tests/quantize_test.cpp
    core/tests/jpeg_test.cpp
    core/tests/image_diff_test.cpp
  )
  # libpng and libjpeg(-turbo): reference decoders for the image tests only.
  find_package(PNG REQUIRED)
  find_package(JPEG REQUIRED)
  target_link_libraries(shrinkr_tests PRIVATE shrinkr_core GTest::gtest_main ZLIB::ZLIB PNG::PNG JPEG::JPEG)
  target_include_directories(shrinkr_tests PRIVATE core/src)  # internal headers (FLAC bit tools)
  target_compile_options(shrinkr_tests PRIVATE ${SHRINKR_WARNINGS})
  include(GoogleTest)
  gtest_discover_tests(shrinkr_tests)

  # Differential test: the system gunzip must open our output.
  add_test(NAME gunzip_opens_our_gz
    COMMAND ${CMAKE_COMMAND}
      -DCLI=$<TARGET_FILE:shrinkr-cli>
      -DWORK=${CMAKE_CURRENT_BINARY_DIR}/difftest
      -P ${CMAKE_CURRENT_SOURCE_DIR}/core/tests/gunzip_diff.cmake)

  # Differential test: unzip -t and Python's zipfile open our ZIP, and our
  # reader opens Python's.
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_test(NAME unzip_checks_our_zip
    COMMAND ${CMAKE_COMMAND}
      -DCLI=$<TARGET_FILE:shrinkr-cli>
      -DPYTHON=${Python3_EXECUTABLE}
      -DHELPER=${CMAKE_CURRENT_SOURCE_DIR}/core/tests/zip_py.py
      -DWORK=${CMAKE_CURRENT_BINARY_DIR}/zipdiff
      -P ${CMAKE_CURRENT_SOURCE_DIR}/core/tests/zip_diff.cmake)

  # Differential test: the reference flac tool accepts our FLAC, and ours
  # reads its FLAC.
  add_test(NAME flac_tool_checks_our_flac
    COMMAND ${CMAKE_COMMAND}
      -DCLI=$<TARGET_FILE:shrinkr-cli>
      -DWORK=${CMAKE_CURRENT_BINARY_DIR}/flacdiff
      -P ${CMAKE_CURRENT_SOURCE_DIR}/core/tests/flac_diff.cmake)

  # Differential test: FFmpeg decodes our fast-start remux to the same frames.
  add_test(NAME ffmpeg_checks_our_mp4
    COMMAND ${CMAKE_COMMAND}
      -DCLI=$<TARGET_FILE:shrinkr-cli>
      -DWORK=${CMAKE_CURRENT_BINARY_DIR}/mp4diff
      -P ${CMAKE_CURRENT_SOURCE_DIR}/core/tests/mp4_diff.cmake)
endif()
