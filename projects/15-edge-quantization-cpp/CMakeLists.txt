cmake_minimum_required(VERSION 3.16)
project(edge_quantization_engine CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_options(-O3 -march=native -fopenmp-simd -Wall -Wextra)

add_executable(quant_engine src/main.cpp)

enable_testing()
add_executable(quant_tests tests/test_quant.cpp)
add_test(NAME quant COMMAND quant_tests)
