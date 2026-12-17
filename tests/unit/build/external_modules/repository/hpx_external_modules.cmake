# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# A repository with modules for HPX, for testing HPX_WITH_EXTERNAL_MODULES

hpx_add_external_modules(
  external_test
  MINIMUM_HPX_VERSION ${HPX_VERSION}
  CORE external_test
  FULL parcelport_external_test
  PACKAGE_INCLUDES HPX_SetupExternalTest
)

hpx_option(
  HPX_WITH_PARCELPORT_EXTERNAL_TEST BOOL
  "Enable the parcelport for testing external modules." ON
  CATEGORY "Parcelport"
)

if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_EXTERNAL_TEST)
  hpx_add_config_define(HPX_HAVE_PARCELPORT_EXTERNAL_TEST)
endif()

include(HPX_SetupExternalTest)
