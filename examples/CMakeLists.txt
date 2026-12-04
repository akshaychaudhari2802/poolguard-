add_executable(example_list example_list.cpp)
poolguard_exe_options(example_list)

add_executable(example_c example_c.c)
poolguard_exe_options(example_c)
set_target_properties(example_c PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
                                           LINKER_LANGUAGE CXX)

add_executable(field_demo field_demo.cpp)
poolguard_exe_options(field_demo)
# Tail calls remove the caller's frame from every backtrace (cancel_order ends by calling
# deallocate). Keeping sibling calls as real calls is the usual advice for readable crash stacks.
if(NOT MSVC)
  target_compile_options(field_demo PRIVATE -fno-optimize-sibling-calls -fno-omit-frame-pointer)
endif()

if(POOLGUARD_BUILD_TESTS)
  add_test(NAME example.list COMMAND example_list)
  add_test(NAME example.c COMMAND example_c)
  if(_pg_field AND NOT _pg_asan)
    if(NOT _pg_checked)
      # Release, no sampling: the planted use-after-free silently corrupts the total.
      add_test(NAME field_demo.silent_corruption COMMAND field_demo 0)
      set_tests_properties(field_demo.silent_corruption PROPERTIES
        PASS_REGULAR_EXPRESSION "WRONG: silent corruption")
    endif()
    # With sampling: SIGSEGV at the bad access, with a report naming both call sites.
    add_test(NAME field_demo.caught
      COMMAND ${CMAKE_COMMAND} -DPG_EXE=$<TARGET_FILE:field_demo> -DPG_ARGS=1
        "-DPG_EMULATOR=${CMAKE_CROSSCOMPILING_EMULATOR}"
        "-DPG_REGEX=poolguard field: use-after-free at 0x[0-9a-f]+.*from pool 'orders'.*allocated at:.*make_order.*freed at:.*cancel_order.*crash with SIGSEGV"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/run_expect_crash.cmake)
  endif()
endif()
