# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

if(HPX_WITH_TESTS_UNIT)
  add_hpx_pseudo_target(tests.unit.components.sensors)

  add_hpx_pseudo_dependencies(
    tests.unit.components tests.unit.components.sensors
  )

  add_subdirectory(unit)
endif()

if(HPX_WITH_TESTS_HEADERS)
  add_hpx_header_tests(
    "components.sensors"
    HEADERS ${sensors_headers}
    HEADER_ROOT "${PROJECT_SOURCE_DIR}/include"
    COMPONENT_DEPENDENCIES sensors
  )
endif()
