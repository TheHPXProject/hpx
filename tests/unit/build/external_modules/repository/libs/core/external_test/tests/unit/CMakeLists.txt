# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

add_hpx_executable(
  external_test_answer_test INTERNAL_FLAGS
  SOURCES external_test_answer.cpp
  EXCLUDE_FROM_ALL
  FOLDER "Tests/Unit/Modules/Core/ExternalTest"
)

add_hpx_unit_test("modules.external_test" external_test_answer)
