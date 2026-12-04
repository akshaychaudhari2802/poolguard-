include(FetchContent)
set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_GTEST_TESTS OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_WERROR OFF CACHE BOOL "" FORCE)
FetchContent_Declare(benchmark
  GIT_REPOSITORY https://github.com/google/benchmark.git
  GIT_TAG v1.9.1
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(benchmark)
get_target_property(_inc benchmark INTERFACE_INCLUDE_DIRECTORIES)
set_target_properties(benchmark PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_inc}"
                                           CXX_CLANG_TIDY "")

add_executable(bench_alloc bench_alloc.cpp)
target_link_libraries(bench_alloc PRIVATE poolguard::poolguard poolguard_warnings benchmark::benchmark)
target_include_directories(bench_alloc PRIVATE ${PROJECT_SOURCE_DIR}/tests)  # zoo/naive_pool.hpp
