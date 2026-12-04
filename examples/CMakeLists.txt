add_executable(example_list example_list.cpp)
poolguard_exe_options(example_list)

add_executable(example_c example_c.c)
poolguard_exe_options(example_c)
set_target_properties(example_c PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
                                           LINKER_LANGUAGE CXX)

if(POOLGUARD_BUILD_TESTS)
  add_test(NAME example.list COMMAND example_list)
  add_test(NAME example.c COMMAND example_c)
endif()
