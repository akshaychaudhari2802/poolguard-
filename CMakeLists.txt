cmake_minimum_required(VERSION 3.21)
project(poolguard VERSION 0.2.0 LANGUAGES CXX)

option(POOLGUARD_BUILD_TESTS "Build tests/" ${PROJECT_IS_TOP_LEVEL})
option(POOLGUARD_BUILD_BENCH "Build bench/ (fetches Google Benchmark)" OFF)
option(POOLGUARD_BUILD_EXAMPLES "Build examples/" ${PROJECT_IS_TOP_LEVEL})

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

add_library(poolguard src/status.cpp src/upstream.cpp src/hardening.cpp src/pool.cpp)
add_library(poolguard::poolguard ALIAS poolguard)
target_compile_features(poolguard PUBLIC cxx_std_17)
set_target_properties(poolguard PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(poolguard
  PUBLIC $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
         $<INSTALL_INTERFACE:include>
  PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(poolguard PUBLIC Threads::Threads PRIVATE poolguard_warnings)

# Test and example executables get -rdynamic on Linux so that backtrace_symbols_fd() prints
# function names in hardened-mode reports.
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
        FILES_MATCHING PATTERN "*.hpp")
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
