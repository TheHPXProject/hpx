# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# The time limit of the tool's children (tools/tuners/child.cpp),
# tests.unit.tools.tuners.hpx_tune_child_timeout
add_hpx_executable(
  hpx_tune_child_timeout_test INTERNAL_FLAGS
  SOURCES child_timeout.cpp ../child.cpp
  NOLIBS EXCLUDE_FROM_ALL
  FOLDER "Tests/Unit/Tools/Tuners"
)

# as the tool: without wrapping main, the test doesn't start the runtime
target_link_libraries(hpx_tune_child_timeout_test PRIVATE HPX::hpx)

add_hpx_unit_test("tools.tuners" hpx_tune_child_timeout)
