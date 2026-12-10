include(FetchContent)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_Declare(googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG v1.15.2
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(googletest)
# GoogleTest is third-party code: treat its headers as system headers (no warnings) and never run
# clang-tidy on it.
foreach(_t gtest gtest_main)
  get_target_property(_inc ${_t} INTERFACE_INCLUDE_DIRECTORIES)
  set_target_properties(${_t} PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_inc}"
                                         CXX_CLANG_TIDY "")
endforeach()
include(GoogleTest)

set(POOLGUARD_UNIT_TESTS "")

# Under an emulator (cross-compiled ARM64 + qemu-user) a death test cannot re-exec the binary
# ("threadsafe" style) unless binfmt_misc is set up, so fork without exec instead.
set(_pg_gtest_args "")
if(CMAKE_CROSSCOMPILING)
  set(_pg_gtest_args EXTRA_ARGS --gtest_death_test_style=fast)
endif()

# pg_test(<name> <sources...>): one GoogleTest executable, discovered test by test.
function(pg_test name)
  add_executable(${name} ${ARGN})
  poolguard_exe_options(${name})
  target_include_directories(${name} PRIVATE ${PROJECT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(${name} PRIVATE GTest::gtest)
  gtest_discover_tests(${name} DISCOVERY_TIMEOUT 120 ${_pg_gtest_args})
  set(POOLGUARD_UNIT_TESTS ${POOLGUARD_UNIT_TESTS} ${name} PARENT_SCOPE)
endfunction()

pg_test(test_smoke test_smoke.cpp test_main.cpp)
pg_test(test_upstream test_upstream.cpp test_main.cpp)
pg_test(test_pool test_pool.cpp test_main.cpp)
pg_test(test_adapters test_adapters.cpp test_main.cpp)
pg_test(test_synchronized test_synchronized.cpp test_main.cpp)
pg_test(test_hardened test_hardened.cpp test_main.cpp)
pg_test(test_hardened_sites test_hardened_sites.cpp sites_helpers.cpp test_main.cpp)
# Call sites must stay real calls (not tail calls) so each recorded site lies in the helper that
# made it; dladdr then names the helper.
if(NOT MSVC)
  target_compile_options(test_hardened_sites PRIVATE -fno-optimize-sibling-calls)
endif()
target_link_libraries(test_hardened_sites PRIVATE ${CMAKE_DL_LIBS})

# M11: a tiny external project can find_package(poolguard) against the install tree.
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
