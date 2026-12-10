include(FetchContent)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
FetchContent_Declare(googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG v1.15.2
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(googletest)
# GoogleTest is third-party code: treat its headers as system headers (no warnings) and never run
# clang-tidy on it.
get_target_property(_inc gtest INTERFACE_INCLUDE_DIRECTORIES)
set_target_properties(gtest PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_inc}"
                                       CXX_CLANG_TIDY "")
include(GoogleTest)

add_executable(poolguard_tests
  test_main.cpp test_pool.cpp test_adapters.cpp test_hardened.cpp sites_helpers.cpp)
poolguard_exe_options(poolguard_tests)
target_include_directories(poolguard_tests PRIVATE ${PROJECT_SOURCE_DIR}/src)  # poison.hpp
target_link_libraries(poolguard_tests PRIVATE GTest::gtest ${CMAKE_DL_LIBS})  # dladdr
# The helpers' pool calls must stay real calls, not tail calls, so that each recorded call site
# lies inside the helper that made it.
set_source_files_properties(sites_helpers.cpp PROPERTIES COMPILE_OPTIONS -fno-optimize-sibling-calls)
# Under an emulator (ARM64 + qemu-user) a death test cannot re-run the binary, so it forks instead.
if(CMAKE_CROSSCOMPILING)
  gtest_discover_tests(poolguard_tests DISCOVERY_TIMEOUT 120
                       EXTRA_ARGS --gtest_death_test_style=fast)
else()
  gtest_discover_tests(poolguard_tests DISCOVERY_TIMEOUT 120)
endif()

# A tiny external project can find_package(poolguard) against the install tree.
add_test(NAME consumer.find_package
  COMMAND ${CMAKE_COMMAND}
    -DPG_BUILD_DIR=${PROJECT_BINARY_DIR}
    -DPG_WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/consumer_work
    -DPG_CONSUMER_SRC=${CMAKE_CURRENT_SOURCE_DIR}/consumer
    -DPG_GENERATOR=${CMAKE_GENERATOR}
    -DPG_BUILD_TYPE=${CMAKE_BUILD_TYPE}
    -DPG_CXX_COMPILER=${CMAKE_CXX_COMPILER}
    "-DPG_CXX_FLAGS=${CMAKE_CXX_FLAGS}"
    "-DPG_EXE_LINKER_FLAGS=${CMAKE_EXE_LINKER_FLAGS}"
    -P ${CMAKE_CURRENT_SOURCE_DIR}/consumer/run_consumer.cmake)
