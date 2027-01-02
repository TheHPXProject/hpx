# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

add_hpx_executable(
  external_test_parcelport_test INTERNAL_FLAGS
  SOURCES external_test_parcelport.cpp
  EXCLUDE_FROM_ALL
  FOLDER "Tests/Unit/Modules/Full/ParcelportExternalTest"
)

# a runtime without networking doesn't create any parcelports
add_hpx_unit_test(
  "modules.parcelport_external_test" external_test_parcelport
  ARGS --hpx:ini=hpx.expect_connecting_localities=1
)
