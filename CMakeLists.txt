cmake_minimum_required(VERSION 3.21)
project(poolguard VERSION 0.1.0 LANGUAGES C CXX)

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------
set(POOLGUARD_CHECKS "AUTO" CACHE STRING "Checked mode: AUTO, ON or OFF")
set_property(CACHE POOLGUARD_CHECKS PROPERTY STRINGS AUTO ON OFF)
set(POOLGUARD_SANITIZER "none" CACHE STRING "Sanitizer: none or address")
set_property(CACHE POOLGUARD_SANITIZER PROPERTY STRINGS none address)
option(POOLGUARD_VALGRIND "Valgrind client requests (checked mode, no ASan)" OFF)
option(POOLGUARD_BUILD_TESTS "Build tests/" ${PROJECT_IS_TOP_LEVEL})
option(POOLGUARD_BUILD_BENCH "Build bench/ (fetches Google Benchmark)" OFF)
option(POOLGUARD_BUILD_EXAMPLES "Build examples/" ${PROJECT_IS_TOP_LEVEL})

if(NOT POOLGUARD_CHECKS MATCHES "^(AUTO|ON|OFF)$")
  message(FATAL_ERROR "POOLGUARD_CHECKS must be AUTO, ON or OFF (got '${POOLGUARD_CHECKS}')")
endif()
if(NOT POOLGUARD_SANITIZER MATCHES "^(none|address)$")
  message(FATAL_ERROR "POOLGUARD_SANITIZER must be none or address")
endif()

# ---------------------------------------------------------------------------
# Resolving the modes (every file sees the same values through config.hpp)
# ---------------------------------------------------------------------------
set(_pg_asan 0)
if(POOLGUARD_SANITIZER STREQUAL "address")
  set(_pg_asan 1)
endif()
set(_pg_checked 0)
if(POOLGUARD_CHECKS STREQUAL "ON" OR
   (POOLGUARD_CHECKS STREQUAL "AUTO" AND (CMAKE_BUILD_TYPE STREQUAL "Debug" OR _pg_asan)))
  set(_pg_checked 1)
endif()
if(_pg_asan AND NOT _pg_checked)
  message(FATAL_ERROR "POOLGUARD_SANITIZER=address requires POOLGUARD_CHECKS ON or AUTO")
endif()
set(_pg_valgrind 0)
if(POOLGUARD_VALGRIND)
  if(_pg_asan OR NOT _pg_checked)
    message(FATAL_ERROR "POOLGUARD_VALGRIND needs checked mode and no address sanitizer")
  endif()
  find_path(POOLGUARD_VALGRIND_INCLUDE_DIR valgrind/memcheck.h)
  if(NOT POOLGUARD_VALGRIND_INCLUDE_DIR)
    message(FATAL_ERROR "POOLGUARD_VALGRIND=ON but valgrind/memcheck.h was not found "
                        "(install the valgrind development headers)")
  endif()
  set(_pg_valgrind 1)
endif()
option(POOLGUARD_FIELD "Field mode: sampled guard pages (Linux only)" ON)
set(_pg_field 0)
if(POOLGUARD_FIELD AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(_pg_field 1)
endif()
# Hardened release mode (M10): only the default of PoolOptions/SlabOptions::hardened. It does not
# change any class layout, and checked builds ignore it (they already check everything).
option(POOLGUARD_HARDENED "Default PoolOptions::hardened to true (catch bad frees in release)" OFF)
set(_pg_hardened 0)
if(POOLGUARD_HARDENED)
  set(_pg_hardened 1)
endif()
configure_file(include/poolguard/config.hpp.in
               ${PROJECT_BINARY_DIR}/include/poolguard/config.hpp @ONLY)
message(STATUS "poolguard: checked=${_pg_checked} asan=${_pg_asan} "
               "valgrind=${_pg_valgrind} field=${_pg_field} hardened-default=${_pg_hardened}")

# ---------------------------------------------------------------------------
# Warnings (INTERFACE target, linked PRIVATE everywhere)
# ---------------------------------------------------------------------------
add_library(poolguard_warnings INTERFACE)
if(MSVC)
  target_compile_options(poolguard_warnings INTERFACE /W4 /WX /permissive-)
else()
  target_compile_options(poolguard_warnings INTERFACE
    -Wall -Wextra -Wpedantic -Wshadow -Wformat=2 -Werror
    $<$<COMPILE_LANGUAGE:CXX>:-Wconversion -Wsign-conversion -Wold-style-cast
      -Wnon-virtual-dtor -Woverloaded-virtual -Wdouble-promotion>)
endif()

# ---------------------------------------------------------------------------
# The library
# ---------------------------------------------------------------------------
find_package(Threads REQUIRED)

add_library(poolguard
  src/status.cpp src/upstream.cpp src/hardening.cpp src/pool.cpp src/arena.cpp src/slab.cpp
  src/realtime.cpp src/c_api.cpp src/field.cpp src/guard/stack.cpp src/guard/registry.cpp
  src/guard/report.cpp src/guard/asan_hook.cpp src/guard/mode_check.cpp)
add_library(poolguard::poolguard ALIAS poolguard)
target_compile_features(poolguard PUBLIC cxx_std_17)
set_target_properties(poolguard PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(poolguard
  PUBLIC $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
         $<BUILD_INTERFACE:${PROJECT_BINARY_DIR}/include>
         $<INSTALL_INTERFACE:include>
  PRIVATE ${PROJECT_SOURCE_DIR}/src)
if(_pg_asan)
  target_compile_options(poolguard PUBLIC -fsanitize=address -fno-omit-frame-pointer)
  target_link_options(poolguard PUBLIC -fsanitize=address)
endif()
if(_pg_valgrind)
  target_include_directories(poolguard PRIVATE ${POOLGUARD_VALGRIND_INCLUDE_DIR})
endif()
target_link_libraries(poolguard PUBLIC Threads::Threads PRIVATE poolguard_warnings)

# Test and example executables get -rdynamic on Linux so that backtrace_symbols()
# prints function names (field mode captures stacks in every build mode).
function(poolguard_exe_options target)
  target_link_libraries(${target} PRIVATE poolguard::poolguard poolguard_warnings)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(${target} PRIVATE -rdynamic)
  endif()
endfunction()

# ---------------------------------------------------------------------------
# Install rules: find_package(poolguard) works against the install tree
# ---------------------------------------------------------------------------
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
install(TARGETS poolguard poolguard_warnings EXPORT poolguardTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
        FILES_MATCHING PATTERN "*.hpp" PATTERN "*.h")
install(FILES ${PROJECT_BINARY_DIR}/include/poolguard/config.hpp
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/poolguard)
install(EXPORT poolguardTargets NAMESPACE poolguard::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/poolguard)
configure_package_config_file(cmake/poolguardConfig.cmake.in
  ${PROJECT_BINARY_DIR}/poolguardConfig.cmake
  INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/poolguard)
write_basic_package_version_file(${PROJECT_BINARY_DIR}/poolguardConfigVersion.cmake
  COMPATIBILITY SameMinorVersion)
install(FILES ${PROJECT_BINARY_DIR}/poolguardConfig.cmake
              ${PROJECT_BINARY_DIR}/poolguardConfigVersion.cmake
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/poolguard)

# ---------------------------------------------------------------------------
# Tests, benchmarks, examples
# ---------------------------------------------------------------------------
if(POOLGUARD_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
if(POOLGUARD_BUILD_BENCH)
  add_subdirectory(bench)
endif()
if(POOLGUARD_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()
