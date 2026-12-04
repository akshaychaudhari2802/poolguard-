# Installs the already-built poolguard into a scratch prefix, then configures, builds and runs
# tests/consumer against it with find_package(poolguard).
file(REMOVE_RECURSE "${PG_WORK_DIR}")
set(_prefix "${PG_WORK_DIR}/prefix")
execute_process(COMMAND ${CMAKE_COMMAND} --install "${PG_BUILD_DIR}" --prefix "${_prefix}"
                RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "install failed (${rc})")
endif()
execute_process(COMMAND ${CMAKE_COMMAND} -S "${PG_CONSUMER_SRC}" -B "${PG_WORK_DIR}/build"
                        -G "${PG_GENERATOR}" -DCMAKE_BUILD_TYPE=${PG_BUILD_TYPE}
                        -DCMAKE_C_COMPILER=${PG_C_COMPILER} -DCMAKE_CXX_COMPILER=${PG_CXX_COMPILER}
                        "-DCMAKE_CXX_FLAGS=${PG_CXX_FLAGS}"
                        "-DCMAKE_EXE_LINKER_FLAGS=${PG_EXE_LINKER_FLAGS}"
                        "-DCMAKE_PREFIX_PATH=${_prefix}"
                RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "consumer configure failed (${rc})")
endif()
execute_process(COMMAND ${CMAKE_COMMAND} --build "${PG_WORK_DIR}/build" RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "consumer build failed (${rc})")
endif()
execute_process(COMMAND "${PG_WORK_DIR}/build/consumer" RESULT_VARIABLE rc OUTPUT_VARIABLE out)
message(STATUS "${out}")
if(NOT rc EQUAL 0 OR NOT out MATCHES "consumer ok")
  message(FATAL_ERROR "consumer run failed (${rc})")
endif()
