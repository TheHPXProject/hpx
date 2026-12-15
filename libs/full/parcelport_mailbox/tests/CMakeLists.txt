# Copyright (c) 2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

if(HPX_WITH_TESTS)
  if(HPX_WITH_TESTS_UNIT)
    add_hpx_pseudo_target(tests.unit.modules.parcelport_mailbox)
    add_hpx_pseudo_dependencies(
      tests.unit.modules tests.unit.modules.parcelport_mailbox
    )
    add_subdirectory(unit)
  endif()

  if(HPX_WITH_TESTS_HEADERS)
    add_hpx_header_tests(
      modules.parcelport_mailbox
      HEADERS ${parcelport_mailbox_headers}
      HEADER_ROOT ${PROJECT_SOURCE_DIR}/include
      DEPENDENCIES hpx_parcelport_mailbox
    )
  endif()
endif()
