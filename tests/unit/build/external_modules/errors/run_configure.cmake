# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# Configures SOURCE_DIR, and checks the exit code and the output. CTest alone
# can't do this: it ignores the exit code if it looks for an expression.

execute_process(
  COMMAND
    "${CMAKE_COMMAND}" -S "${SOURCE_DIR}" -B "${BINARY_DIR}" -G "${GENERATOR}"
    "-DHPX_REPOSITORY=${HPX_REPOSITORY}"
    "-DHPX_WITH_EXTERNAL_MODULES=${HPX_WITH_EXTERNAL_MODULES}"
    "-DTEST_NAME=${TEST_NAME}"
  RESULT_VARIABLE result
  OUTPUT_VARIABLE output
  ERROR_VARIABLE output
)

message("${output}")

if(EXPECTED MATCHES "configured successfully$")
  if(NOT result EQUAL 0)
    message(FATAL_ERROR "Configuring failed (${result})")
  endif()
elseif(result EQUAL 0)
  message(FATAL_ERROR "Configuring should have failed")
endif()

# an error message may be wrapped anywhere between two words
string(REPLACE " " "[ \n]+" expression "${EXPECTED}")
if(NOT output MATCHES "${expression}")
  message(FATAL_ERROR "The output doesn't match '${EXPECTED}'")
endif()
