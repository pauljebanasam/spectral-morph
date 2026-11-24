cmake_minimum_required(VERSION 3.16)
project(crossvp_engine CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# When this file is add_subdirectory()'d from plugin/CMakeLists.txt we only want the crossvp library target,
# not the standalone test executables (and ${CMAKE_SOURCE_DIR} would then point at plugin/, not engine/).
option(CROSSVP_ENGINE_BUILD_TESTS "Build fft_test / golden_test (Phase 4 standalone workflow)" ON)

# Framework-free DSP library: one mono cross-synthesis engine per instance. FFTs via Apple Accelerate (vDSP).
add_library(crossvp STATIC
  src/Fft.cpp
  src/Vocoder.cpp
  src/Engine.cpp)
target_include_directories(crossvp PUBLIC include PRIVATE src)
target_compile_options(crossvp PRIVATE -Wall -Wextra -O2)
if(APPLE)
  target_link_libraries(crossvp PUBLIC "-framework Accelerate")
endif()

if(CROSSVP_ENGINE_BUILD_TESTS)
  add_executable(fft_test tests/fft_test.cpp)
  target_link_libraries(fft_test crossvp)
  target_include_directories(fft_test PRIVATE src)

  add_executable(golden_test tests/golden_test.cpp)
  target_link_libraries(golden_test crossvp)

  # Not wired into ctest: a benchmark, not a pass/fail check (spec.md section 6, "CPU stays reasonable").
  add_executable(cpu_bench tests/cpu_bench.cpp)
  target_link_libraries(cpu_bench crossvp)

  enable_testing()
  add_test(NAME fft COMMAND fft_test)
  add_test(NAME golden COMMAND golden_test ${CMAKE_SOURCE_DIR}/../model/golden)
endif()
