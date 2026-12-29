#  Copyright (c) 2014-2026 Hartmut Kaiser
#  Copyright (c) 2011 Thomas Heller
#
# SPDX-License-Identifier: BSL-1.0
#  Distributed under the Boost Software License, Version 1.0. (See accompanying
#  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

add_subdirectory(components)

set(tests
    action_invoke_no_more_than
    component_registers_itself_duplicate_name
    copy_component
    get_gid
    get_ptr
    inheritance_2_classes_abstract
    inheritance_2_classes_concrete
    inheritance_3_classes_1_abstract
    inheritance_3_classes_2_abstract
    inheritance_2_classes_concrete_simple
    inheritance_3_classes_2_concrete
    inheritance_3_classes_concrete
    local_new
    migrate_component
    migrate_polymorphic_component
    new_
)

if(HPX_WITH_CXX26_REFLECTION)
  set(tests ${tests} reflect_client_test reflect_action_distributed_test
            reflect_async_distributed_test
  )
  set(reflect_client_test_PARAMETERS LOCALITIES 2)
  set(reflect_action_distributed_test_PARAMETERS LOCALITIES 2)
  set(reflect_async_distributed_test_PARAMETERS LOCALITIES 2)
endif()

# components that register themselves are tested with hpx::async<&f>, which
# relies on the actions being registered automatically
if(HPX_WITH_AUTOMATIC_SERIALIZATION_REGISTRATION)
  set(tests ${tests} component_registers_itself)
  set(component_registers_itself_PARAMETERS LOCALITIES 2)

  # A component used from more than one DLL doesn't share its type id between
  # them on Windows, so the shared library case is tested elsewhere only.
  if(NOT WIN32)
    add_subdirectory(component_registers_itself_library)

    set(tests ${tests} component_registers_itself_shared_library)
    set(component_registers_itself_shared_library_PARAMETERS LOCALITIES 2)
    set(component_registers_itself_shared_library_FLAGS
        DEPENDENCIES component_registers_itself_library_component
    )
  endif()
endif()

set(action_invoke_no_more_than_PARAMETERS THREADS_PER_LOCALITY 4)
set(action_invoke_no_more_than_FLAGS DEPENDENCIES iostreams_component)

set(copy_component_PARAMETERS LOCALITIES 2 THREADS_PER_LOCALITY 2)

set(get_ptr_PARAMETERS LOCALITIES 2 THREADS_PER_LOCALITY 2)

set(migrate_component_PARAMETERS LOCALITIES 2 THREADS_PER_LOCALITY 2)
set(migrate_component_FLAGS DEPENDENCIES iostreams_component)

# Commits a migration of a local object to invalid addresses, one locality is
# enough.
set(tests ${tests} migrate_commit_invalid_binding)

# These tests need a second locality, which exists with networking only.
if(HPX_WITH_NETWORKING)
  set(tests
      ${tests} migrate_component_cached_address migrate_component_concurrently
      migrate_component_refused post_while_migrating
  )

  set(migrate_component_cached_address_PARAMETERS LOCALITIES 2
                                                  THREADS_PER_LOCALITY 2
  )
  set(migrate_component_concurrently_PARAMETERS LOCALITIES 2
                                                THREADS_PER_LOCALITY 2
  )
  set(migrate_component_refused_PARAMETERS LOCALITIES 2 THREADS_PER_LOCALITY 2)
  set(post_while_migrating_PARAMETERS LOCALITIES 2 THREADS_PER_LOCALITY 2)
endif()

set(migrate_polymorphic_component_PARAMETERS LOCALITIES 2 THREADS_PER_LOCALITY
                                             2
)
set(migrate_polymorphic_component_FLAGS DEPENDENCIES iostreams_component)

if(HPX_WITH_PARCELPORT_LCI)
  set(migrate_component_PARAMETERS ${migrate_component_PARAMETERS}
                                   NO_PARCELPORT_LCI
  )
  set(migrate_component_refused_PARAMETERS
      ${migrate_component_refused_PARAMETERS} NO_PARCELPORT_LCI
  )
  set(migrate_polymorphic_component_PARAMETERS
      ${migrate_polymorphic_component_PARAMETERS} NO_PARCELPORT_LCI
      NO_PARCELPORT_LCW
  )
endif()

set(inheritance_2_classes_abstract_FLAGS DEPENDENCIES iostreams_component)

set(inheritance_2_classes_concrete_FLAGS DEPENDENCIES iostreams_component)

set(inheritance_3_classes_1_abstract_FLAGS DEPENDENCIES iostreams_component)

set(inheritance_3_classes_2_abstract_FLAGS DEPENDENCIES iostreams_component)

set(inheritance_3_classes_concrete_FLAGS DEPENDENCIES iostreams_component)

set(inheritance_3_classes_2_concrete_FLAGS DEPENDENCIES iostreams_component)

set(new__PARAMETERS LOCALITIES 2)

if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_TCP)
  set(tests ${tests} launch_process)

  set(folder_name "Tests/Unit/Modules/Full/Components")

  # add executable needed for launch_process_test
  add_hpx_executable(
    launched_process_test INTERNAL_FLAGS
    SOURCES launched_process.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER ${folder_name}
    COMPONENT_DEPENDENCIES launch_process_test_server
  )

  set(launch_process_FLAGS DEPENDENCIES iostreams_component process_component
                           launch_process_test_server_component
  )
  set(launch_process_PARAMETERS
      --launch=$<TARGET_FILE:launched_process_test>
      --hpx:expect-connecting-localities
      # Force use of the TCP parcelport
      --hpx:ini=hpx.parcel.tcp.priority=1000
      --hpx:ini=hpx.parcel.bootstrap=tcp
  )

  # the host a program is launched on needs a POSIX shell
  if(NOT WIN32)
    set(tests ${tests} launch_process_on_host)
    set(launch_process_on_host_FLAGS ${launch_process_FLAGS})
    set(launch_process_on_host_PARAMETERS TIMEOUT 300
                                          ${launch_process_PARAMETERS}
    )
  endif()
endif()

# The following tests launch themselves as a worker locality which they kill and
# force-disconnect while a migration is in progress.
if(HPX_WITH_SUPERVISION
   AND HPX_WITH_NETWORKING
   AND HPX_WITH_PARCELPORT_TCP
)
  set(tests
      ${tests} migrate_component_lost_before_commit migrate_component_lost_call
      migrate_component_lost_source migrate_component_lost_target
  )

  set(migrate_component_lost_target_FLAGS DEPENDENCIES process_component)
  set(migrate_component_lost_target_PARAMETERS
      THREADS_PER_LOCALITY 2 TIMEOUT 300
      # Force use of the TCP parcelport
      --hpx:ini=hpx.parcel.tcp.priority=1000 --hpx:ini=hpx.parcel.bootstrap=tcp
  )

  set(migrate_component_lost_before_commit_FLAGS
      ${migrate_component_lost_target_FLAGS}
  )
  set(migrate_component_lost_before_commit_PARAMETERS
      ${migrate_component_lost_target_PARAMETERS}
  )

  set(migrate_component_lost_call_FLAGS ${migrate_component_lost_target_FLAGS})
  set(migrate_component_lost_call_PARAMETERS
      ${migrate_component_lost_target_PARAMETERS}
  )

  set(migrate_component_lost_source_FLAGS
      ${migrate_component_lost_target_FLAGS}
  )
  set(migrate_component_lost_source_PARAMETERS
      ${migrate_component_lost_target_PARAMETERS}
  )

  # Calls to an object that has left a locality before that one was removed
  set(tests ${tests} migrate_component_departed_locality)

  set(migrate_component_departed_locality_FLAGS
      ${migrate_component_lost_target_FLAGS}
  )
  set(migrate_component_departed_locality_PARAMETERS
      ${migrate_component_lost_target_PARAMETERS}
  )

  # Calls whose parcels another locality forwards to a lost locality
  set(tests ${tests} call_forwarded_to_lost_locality)

  set(call_forwarded_to_lost_locality_FLAGS
      ${migrate_component_lost_target_FLAGS}
  )
  set(call_forwarded_to_lost_locality_PARAMETERS
      ${migrate_component_lost_target_PARAMETERS}
  )
endif()

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  set(folder_name "Tests/Unit/Modules/Full/Components")

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER ${folder_name}
  )

  add_hpx_unit_test(
    "modules.runtime_components" ${test} ${${test}_PARAMETERS} RUN_SERIAL
  )
endforeach()

if(HPX_WITH_NETWORKING AND HPX_WITH_PARCELPORT_TCP)
  add_hpx_pseudo_dependencies(
    tests.unit.modules.runtime_components.launch_process launched_process_test
  )
  if(NOT WIN32)
    add_hpx_pseudo_dependencies(
      tests.unit.modules.runtime_components.launch_process_on_host
      launched_process_test
    )
  endif()
endif()

if(HPX_WITH_COMPILE_ONLY_TESTS)
  set(compile_tests component_registered_elsewhere
                    component_registers_itself_registrar_defined
  )

  if(HPX_WITH_FAIL_COMPILE_TESTS)
    set(fail_compile_component_registered_elsewhere_FLAGS FAILURE_EXPECTED)
    set(fail_compile_component_registers_itself_registrar_missing_FLAGS
        FAILURE_EXPECTED
    )
    set(fail_compile_component_registers_itself_with_macro_FLAGS
        FAILURE_EXPECTED
    )
    set(compile_tests
        ${compile_tests} fail_compile_component_registered_elsewhere
        fail_compile_component_registers_itself_registrar_missing
        fail_compile_component_registers_itself_with_macro
    )
  endif()

  foreach(compile_test ${compile_tests})
    set(sources ${compile_test}.cpp)

    source_group("Source Files" FILES ${sources})

    add_hpx_unit_compile_test(
      "modules.runtime_components" ${compile_test}
      SOURCES ${sources} ${${compile_test}_FLAGS}
      FOLDER "Tests/Unit/Modules/Full/Components/CompileOnly"
    )
  endforeach()

  # Importing the HPX C++ module makes the registrar available everywhere, so a
  # component that registers itself always gets registered there. The check for
  # a missing registrar applies to the headers, so test it with those.
  if(HPX_WITH_FAIL_COMPILE_TESTS AND HPX_WITH_CXX_MODULES)
    target_compile_definitions(
      tests_unit_modules_runtime_components_fail_compile_component_registers_itself_registrar_missing
      PRIVATE HPX_HAVE_FORCE_NO_CXX_MODULES
    )
  endif()
endif()
