add_executable(example_list example_list.cpp)
poolguard_exe_options(example_list)

if(POOLGUARD_BUILD_TESTS)
  add_test(NAME example.list COMMAND example_list)
endif()
