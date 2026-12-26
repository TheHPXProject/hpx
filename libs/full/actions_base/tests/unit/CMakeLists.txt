# Copyright (c) 2026 Priyanshi Sharma
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests)

set(full_tests)

if(HPX_WITH_CXX26_REFLECTION)
  set(tests ${tests} reflect_component_action_test
            reflect_annotated_actions_test
  )
  # HPX_PLAIN_ACTION instantiates transfer_action to register the action, which
  # needs the rest of HPX
  set(full_tests ${full_tests} reflect_action_test)
endif()

foreach(test ${tests})
  set(sources ${test}.cpp)
  source_group("Source Files" FILES ${sources})

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL NOLIBS
    DEPENDENCIES hpx_core hpx_actions_base
    FOLDER "Tests/Unit/Modules/Full/ActionsBase"
  )

  add_hpx_unit_test("modules.actions_base" ${test} ${${test}_PARAMETERS})

  target_compile_definitions(${test}_test PRIVATE -DHPX_MODULE_STATIC_LINKING)
endforeach()

foreach(test ${full_tests})
  set(sources ${test}.cpp)
  source_group("Source Files" FILES ${sources})

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Unit/Modules/Full/ActionsBase"
  )

  add_hpx_unit_test("modules.actions_base" ${test} ${${test}_PARAMETERS})
endforeach()
