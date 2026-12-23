# Copyright (c) 2019-2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

if(HPX_WITH_EXAMPLES)
  add_hpx_pseudo_target(examples.components.component_storage)
  add_hpx_pseudo_dependencies(
    examples.components examples.components.component_storage
  )
  if(HPX_WITH_TESTS AND HPX_WITH_TESTS_EXAMPLES)
    add_hpx_pseudo_target(tests.examples.components.component_storage)
    add_hpx_pseudo_dependencies(
      tests.examples.components tests.examples.components.component_storage
    )
  endif()
else()
  return()
endif()

set(example_programs checkpoint_storage)

set(checkpoint_storage_FLAGS DEPENDENCIES component_storage_component)

# The storage is saved to a file on the other locality
set(checkpoint_storage_PARAMETERS LOCALITIES 2)

foreach(example_program ${example_programs})
  set(sources ${example_program}.cpp)

  source_group("Source Files" FILES ${sources})

  add_hpx_executable(
    ${example_program} INTERNAL_FLAGS
    SOURCES ${sources} ${${example_program}_FLAGS}
    FOLDER "Examples/Components/ComponentStorage"
  )

  add_hpx_example_target_dependencies(
    "components.component_storage" ${example_program}
  )

  if(HPX_WITH_TESTS AND HPX_WITH_TESTS_EXAMPLES)
    add_hpx_example_test(
      "components.component_storage" ${example_program}
      ${${example_program}_PARAMETERS}
    )
  endif()
endforeach()
