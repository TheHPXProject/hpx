# Copyright (c) 2025 Alexandros Papadakis
# Copyright (c) 2025 Panagiotis Syskakis
# HPX Contracts Module Regression Tests
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests)

if(HPX_WITH_CONTRACTS
   AND NOT HPX_WITH_CXX26_CONTRACTS
   AND NOT HPX_WITH_CONTRACTS_MODE STREQUAL "IGNORE"
)
  set(tests comment_handling_violation_9171)
endif()

foreach(test ${tests})
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${test}.cpp
    NOLIBS
    DEPENDENCIES hpx_core
    EXCLUDE_FROM_ALL
    FOLDER "Tests/Regressions/Modules/Core/Contracts/"
  )
  add_hpx_regression_test("modules.contracts" ${test} ${${test}_PARAMETERS})
endforeach()
