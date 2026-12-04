# Runs PG_EXE PG_ARGS and passes only if it was killed by a signal whose description matches
# PG_SIGNAL (default: a segmentation fault) and its output matches PG_REGEX.
if(NOT DEFINED PG_SIGNAL OR PG_SIGNAL STREQUAL "")
  set(PG_SIGNAL "Segmentation")
endif()
# PG_EMULATOR (optional) is the cross-compiling emulator command, e.g. "qemu-aarch64;-L;/usr/...".
execute_process(COMMAND ${PG_EMULATOR} "${PG_EXE}" ${PG_ARGS}
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
message(STATUS "exit: ${rc}\n--- stdout ---\n${out}\n--- stderr ---\n${err}")
if(NOT rc MATCHES "${PG_SIGNAL}")
  message(FATAL_ERROR "expected a crash matching '${PG_SIGNAL}', got exit status '${rc}'")
endif()
if(NOT "${out}${err}" MATCHES "${PG_REGEX}")
  message(FATAL_ERROR "output does not match: ${PG_REGEX}")
endif()
