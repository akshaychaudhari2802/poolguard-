add_executable(example_list example_list.cpp)
poolguard_exe_options(example_list)

add_executable(example_c example_c.c)
poolguard_exe_options(example_c)
set_target_properties(example_c PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
                                           LINKER_LANGUAGE CXX)

add_executable(hardened_demo hardened_demo.cpp)
poolguard_exe_options(hardened_demo)

add_executable(field_demo field_demo.cpp)
poolguard_exe_options(field_demo)
add_executable(provenance_demo provenance_demo.cpp)
poolguard_exe_options(provenance_demo)
# Tail calls remove the caller's frame from every backtrace (cancel_order ends by calling
# deallocate). Keeping sibling calls as real calls is the usual advice for readable crash stacks.
if(NOT MSVC)
  target_compile_options(field_demo PRIVATE -fno-optimize-sibling-calls -fno-omit-frame-pointer)
  target_compile_options(provenance_demo PRIVATE -fno-optimize-sibling-calls)
endif()

if(POOLGUARD_BUILD_TESTS)
  add_test(NAME example.list COMMAND example_list)
  add_test(NAME example.c COMMAND example_c)
  if(NOT _pg_checked)
    # Release, hardening off: a double free hands the same block to two owners.
    add_test(NAME hardened_demo.off COMMAND hardened_demo off)
    set_tests_properties(hardened_demo.off PROPERTIES
      PASS_REGULAR_EXPRESSION "the same block: one block, two owners")
    # Hardening on: one line at the second free, then a trap (SIGILL on x86-64, SIGTRAP on ARM64).
    add_test(NAME hardened_demo.on
      COMMAND ${CMAKE_COMMAND} -DPG_EXE=$<TARGET_FILE:hardened_demo> -DPG_ARGS=on
        "-DPG_EMULATOR=${CMAKE_CROSSCOMPILING_EMULATOR}" "-DPG_SIGNAL=Illegal|SIGILL|Trace|SIGTRAP"
        "-DPG_REGEX=freed a\n.*poolguard hardened: double free of 0x[0-9a-f]+ in pool 'orders'"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/run_expect_crash.cmake)
    # Call-site provenance (M13): the same one line without track_sites; with it, the three sites.
    # "One line": what follows the report is not an indented site line. It is nothing natively,
    # and qemu-user's own note about the trap under the ARM64 emulator.
    add_test(NAME provenance_demo.before
      COMMAND ${CMAKE_COMMAND} -DPG_EXE=$<TARGET_FILE:provenance_demo> -DPG_ARGS=before
        "-DPG_EMULATOR=${CMAKE_CROSSCOMPILING_EMULATOR}" "-DPG_SIGNAL=Illegal|SIGILL|Trace|SIGTRAP"
        "-DPG_REGEX=cancelled order 42\npoolguard hardened: double free of 0x[0-9a-f]+ in pool 'orders'\n([^ ]|$)"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/run_expect_crash.cmake)
    add_test(NAME provenance_demo.after
      COMMAND ${CMAKE_COMMAND} -DPG_EXE=$<TARGET_FILE:provenance_demo> -DPG_ARGS=after
        "-DPG_EMULATOR=${CMAKE_CROSSCOMPILING_EMULATOR}" "-DPG_SIGNAL=Illegal|SIGILL|Trace|SIGTRAP"
        "-DPG_REGEX=in pool 'orders'\n  allocated at:\n[^\n]*make_order[^\n]*\n  first freed at:\n[^\n]*cancel_order[^\n]*\n  freed again at:\n[^\n]*expire_order"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/run_expect_crash.cmake)
  endif()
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
