#  Copyright (c) 2014-2026 Hartmut Kaiser
#  Copyright (c) 2011 Thomas Heller
#
# SPDX-License-Identifier: BSL-1.0
#  Distributed under the Boost Software License, Version 1.0. (See accompanying
#  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests colocating_policy named_target_policy new_binpacking)

set(new_binpacking_PARAMETERS LOCALITIES 2)
set(colocating_policy_PARAMETERS LOCALITIES 2)
set(named_target_policy_PARAMETERS LOCALITIES 2)

if(HPX_WITH_NETWORKING AND HPX_WITH_FORCE_DISCONNECT)
  list(APPEND tests named_target_loss)
  set(named_target_loss_PARAMETERS LOCALITIES 3 THREADS_PER_LOCALITY 2)
endif()

if(HPX_WITH_NETWORKING)
  list(APPEND tests new_default_distribution)
  set(new_default_distribution_PARAMETERS LOCALITIES 5)
endif()

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  set(folder_name "Tests/Unit/Modules/Full/DistributionPolicies")

  # add example executable
  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER ${folder_name}
  )

  add_hpx_unit_test(
    "modules.distribution_policies" ${test} ${${test}_PARAMETERS} RUN_SERIAL
  )

endforeach()
