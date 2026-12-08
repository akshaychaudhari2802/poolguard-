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
  # Under the tsan preset TSan would claim every SIGSEGV (exit 66); handle_segv=0 lets the default
  # action happen, so field tests see poolguard's handler chain to SIG_DFL. Ignored elsewhere.
  gtest_discover_tests(${name} DISCOVERY_TIMEOUT 120 ${_pg_gtest_args}
                       PROPERTIES ENVIRONMENT "TSAN_OPTIONS=handle_segv=0")
  set(POOLGUARD_UNIT_TESTS ${POOLGUARD_UNIT_TESTS} ${name} PARENT_SCOPE)
endfunction()

pg_test(test_smoke test_smoke.cpp test_main.cpp)
pg_test(test_upstream test_upstream.cpp test_main.cpp)
pg_test(test_stack test_stack.cpp test_main.cpp)
pg_test(test_registry test_registry.cpp test_main.cpp)
pg_test(test_pool test_pool.cpp test_main.cpp)
pg_test(test_arena test_arena.cpp test_main.cpp)
pg_test(test_slab test_slab.cpp test_main.cpp)
pg_test(test_adapters test_adapters.cpp test_main.cpp)
pg_test(test_synchronized test_synchronized.cpp test_main.cpp)
pg_test(test_realtime test_realtime.cpp test_main.cpp)
pg_test(test_c_api_misuse test_c_api_misuse.cpp test_main.cpp)
pg_test(test_hardened test_hardened.cpp test_main.cpp)
pg_test(test_hardened_sites test_hardened_sites.cpp sites_helpers.cpp test_main.cpp)
# Call sites must stay real calls (not tail calls) so each recorded site lies in the helper that
# made it; dladdr then names the helper.
if(NOT MSVC)
  target_compile_options(test_hardened_sites PRIVATE -fno-optimize-sibling-calls)
endif()
target_link_libraries(test_hardened_sites PRIVATE ${CMAKE_DL_LIBS})
pg_test(test_field test_field.cpp)   # has its own main: it enables field mode first

# Release only: replaces global operator new for the whole executable.
if(NOT _pg_checked AND CMAKE_BUILD_TYPE STREQUAL "Release")
  pg_test(test_realtime_no_heap test_realtime_no_heap.cpp test_main.cpp)
endif()

# The C API test is a plain C11 program.
add_executable(test_c_api test_c_api.c)
poolguard_exe_options(test_c_api)
set_target_properties(test_c_api PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
                                            LINKER_LANGUAGE CXX)
add_test(NAME test_c_api COMMAND test_c_api)

# The bug zoo: planted bugs that ASan + poolguard must catch (asan preset only).
if(_pg_asan)
  add_executable(zoo_tests zoo/zoo_main.cpp zoo/zoo_pool.cpp zoo/zoo_arena.cpp zoo/zoo_slab.cpp)
  poolguard_exe_options(zoo_tests)
  target_include_directories(zoo_tests PRIVATE ${PROJECT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(zoo_tests PRIVATE GTest::gtest)
  gtest_discover_tests(zoo_tests DISCOVERY_TIMEOUT 120 ${_pg_gtest_args}
    PROPERTIES ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0:halt_on_error=1")
endif()

# Valgrind preset: every unit-test executable again under memcheck, plus one planted bug.
if(_pg_valgrind)
  find_program(POOLGUARD_VALGRIND_EXE valgrind REQUIRED)
  foreach(_t ${POOLGUARD_UNIT_TESTS} test_c_api)
    # Death tests re-execute the binary natively; Sync.ManyThreads is covered by the tsan preset
    # (memcheck serialises threads and would take minutes).
    add_test(NAME valgrind.${_t}
      COMMAND ${POOLGUARD_VALGRIND_EXE} --error-exitcode=99 --leak-check=full --quiet
              $<TARGET_FILE:${_t}> --gtest_filter=-Sync.ManyThreads:Field.Threads:Field.RateIsRoughlyRight)
  endforeach()
  add_executable(zoo_valgrind_uaf zoo/zoo_valgrind_uaf.cpp)
  poolguard_exe_options(zoo_valgrind_uaf)
  add_test(NAME zoo_valgrind_uaf
    COMMAND ${POOLGUARD_VALGRIND_EXE} --error-exitcode=0 $<TARGET_FILE:zoo_valgrind_uaf>)
  set_tests_properties(zoo_valgrind_uaf PROPERTIES PASS_REGULAR_EXPRESSION "Invalid (read|write)")
endif()

# M11: a tiny external project can find_package(poolguard) against the install tree.
add_test(NAME consumer.find_package
  COMMAND ${CMAKE_COMMAND}
    -DPG_BUILD_DIR=${PROJECT_BINARY_DIR}
    -DPG_WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/consumer_work
    -DPG_CONSUMER_SRC=${CMAKE_CURRENT_SOURCE_DIR}/consumer
    -DPG_GENERATOR=${CMAKE_GENERATOR}
    -DPG_BUILD_TYPE=${CMAKE_BUILD_TYPE}
    -DPG_C_COMPILER=${CMAKE_C_COMPILER}
    -DPG_CXX_COMPILER=${CMAKE_CXX_COMPILER}
    "-DPG_CXX_FLAGS=${CMAKE_CXX_FLAGS}"
    "-DPG_EXE_LINKER_FLAGS=${CMAKE_EXE_LINKER_FLAGS}"
    -P ${CMAKE_CURRENT_SOURCE_DIR}/consumer/run_consumer.cmake)
