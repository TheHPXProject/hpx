# Copyright (c) 2026 Fabian C.
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

if(DEFINED INSTALL_BUILD_DIR)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" --install "${INSTALL_BUILD_DIR}" --config
            "${CONFIG}" RESULT_VARIABLE result
  )
  if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Installing test archives failed: ${result}")
  endif()
endif()

string(TOLOWER "${CONFIG}" config_lc)
execute_process(
  COMMAND
    "${CMAKE_COMMAND}" -E env "PKG_CONFIG_PATH=${PC_DIR}"
    "${PKG_CONFIG_EXECUTABLE}" --cflags --libs hpx_application_${config_lc}
  RESULT_VARIABLE result
  OUTPUT_VARIABLE flags
  OUTPUT_STRIP_TRAILING_WHITESPACE
)
if(NOT result STREQUAL "0")
  message(FATAL_ERROR "pkg-config failed: ${result}")
endif()
separate_arguments(flags UNIX_COMMAND "${flags}")
separate_arguments(compiler_args UNIX_COMMAND "${CXX_ARG1}")
execute_process(
  COMMAND "${CXX}" ${compiler_args} "${SOURCE}" -o "${OUTPUT}" ${flags}
  RESULT_VARIABLE result
)
if(NOT result STREQUAL "0")
  message(FATAL_ERROR "Linking with pkg-config flags failed: ${result}")
endif()
execute_process(COMMAND "${OUTPUT}" RESULT_VARIABLE result)
if(NOT result STREQUAL "0")
  message(FATAL_ERROR "Registration missing or duplicated: ${result}")
endif()
