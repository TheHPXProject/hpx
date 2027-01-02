# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# Checks the errors that HPX_ExternalModules.cmake reports, without configuring
# all of HPX: each test configures the directory configure.

cmake_minimum_required(VERSION 3.18)
project(external_modules_errors NONE)

enable_testing()

# the tests write their repositories to this directory
set(repositories "${CMAKE_CURRENT_BINARY_DIR}/repositories")
file(REMOVE_RECURSE "${repositories}")

# Adds a repository with the modules core_<name> and full_<name>
function(add_repository name content)
  file(WRITE "${repositories}/${name}/hpx_external_modules.cmake" "${content}")
  foreach(lib core full)
    file(WRITE
         "${repositories}/${name}/libs/${lib}/${lib}_${name}/CMakeLists.txt"
         "message(STATUS \"added ${lib}_${name}\")\n"
    )
  endforeach()
endfunction()

# Configures with the given entries of HPX_WITH_EXTERNAL_MODULES. The output has
# to match the regular expression. Configuring has to fail, unless the
# expression ends with 'configured successfully' (see run_configure.cmake).
function(add_configure_test name expected)
  string(REPLACE ";" "$<SEMICOLON>" entries "${ARGN}")
  add_test(
    NAME ${name}
    COMMAND
      "${CMAKE_COMMAND}" "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/configure"
      "-DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/${name}"
      "-DGENERATOR=${CMAKE_GENERATOR}" "-DHPX_REPOSITORY=${HPX_REPOSITORY}"
      "-DHPX_WITH_EXTERNAL_MODULES=${entries}" "-DTEST_NAME=${name}"
      "-DEXPECTED=${expected}" -P
      "${CMAKE_CURRENT_SOURCE_DIR}/run_configure.cmake"
  )
endfunction()

add_repository(
  good "hpx_add_external_modules(good CORE core_good FULL full_good)"
)

add_configure_test(
  works "added core_good.*added full_good.*configured successfully"
  "${repositories}/good"
)

add_configure_test(nothing_listed "configured successfully")

# without the distributed runtime, the modules of the full library are left out
# (see configure/CMakeLists.txt)
add_configure_test(
  local_runtime
  "added core_good.*not added.*full_good.*configured successfully"
  "${repositories}/good"
)

set_tests_properties(
  local_runtime PROPERTIES FAIL_REGULAR_EXPRESSION "added full_good"
)

# a repository with modules for only one of the libraries doesn't have the
# directory of the other one
add_repository(
  only_core "hpx_add_external_modules(only_core CORE core_only_core)"
)

file(REMOVE_RECURSE "${repositories}/only_core/libs/full")
add_configure_test(
  only_core "added core_only_core.*configured successfully"
  "${repositories}/only_core"
)

add_repository(
  only_full "hpx_add_external_modules(only_full FULL full_only_full)"
)

file(REMOVE_RECURSE "${repositories}/only_full/libs/core")
add_configure_test(
  only_full "added full_only_full.*configured successfully"
  "${repositories}/only_full"
)

add_configure_test(
  only_core_and_only_full
  "added core_only_core.*added full_only_full.*configured successfully"
  "${repositories}/only_core" "${repositories}/only_full"
)

add_configure_test(
  missing_directory "doesn't exist" "${repositories}/not_there"
)

file(MAKE_DIRECTORY "${repositories}/empty")
add_configure_test(
  missing_file "there is no file hpx_external_modules.cmake"
  "${repositories}/empty"
)

add_repository(no_call "")
add_configure_test(
  no_call "has to call hpx_add_external_modules" "${repositories}/no_call"
)

add_repository(no_modules "hpx_add_external_modules(no_modules)")
add_configure_test(
  no_modules "no modules are listed" "${repositories}/no_modules"
)

add_repository(typo "hpx_add_external_modules(typo CORE core_tpyo)")
add_configure_test(
  missing_module "external module 'core_tpyo' of 'typo' doesn't exist"
  "${repositories}/typo"
)

add_repository(hpx_name "hpx_add_external_modules(hpx_name CORE futures)")
file(WRITE "${repositories}/hpx_name/libs/core/futures/CMakeLists.txt" "")
add_configure_test(
  name_of_hpx_module "has the name of one of HPX's own modules"
  "${repositories}/hpx_name"
)

add_repository(twice "hpx_add_external_modules(twice CORE core_good)")
file(WRITE "${repositories}/twice/libs/core/core_good/CMakeLists.txt" "")
add_configure_test(
  module_twice "external module 'core_good' exists twice"
  "${repositories}/good" "${repositories}/twice"
)

add_repository(
  too_new
  "hpx_add_external_modules(too_new CORE core_too_new MINIMUM_HPX_VERSION 99.0)"
)

add_configure_test(
  hpx_too_old "need HPX V99.0 or newer, this is V[0-9]+[.][0-9]+[.][0-9]+"
  "${repositories}/too_new"
)

add_repository(
  too_early "hpx_add_external_modules(too_early FULL full_too_early)
set(HPX_STATIC_PARCELPORT_PLUGINS parcelport_too_early CACHE INTERNAL \"\")"
)

add_configure_test(
  parcelport_too_early
  "changes HPX_STATIC_PARCELPORT_PLUGINS. This is too early"
  "${repositories}/too_early"
)

# see configure/CMakeLists.txt
add_configure_test(
  parcelport_too_late "HPX_STATIC_PARCELPORT_PLUGINS was changed too late"
)

add_repository(
  no_include
  "hpx_add_external_modules(no_include CORE core_no_include PACKAGE_INCLUDES not_there)"
)

add_configure_test(
  missing_package_include "there is no .*not_there.cmake"
  "${repositories}/no_include"
)

add_repository(
  cmake_name "hpx_add_external_modules(cmake_name CORE core_cmake_name)"
)

file(WRITE "${repositories}/cmake_name/cmake/HPX_Message.cmake" "")
add_configure_test(
  name_of_hpx_cmake_file "has the name of one of HPX's own files"
  "${repositories}/cmake_name"
)

add_configure_test(
  url_with_empty_tag "has no valid tag or commit"
  "https://localhost/hpx-modules.git#"
)

# fetch a repository from this machine
find_package(Git)
if(GIT_FOUND)
  add_repository(fetched "hpx_add_external_modules(fetched CORE core_fetched)")
  set(git "${GIT_EXECUTABLE}" -c user.name=test -c user.email=test@localhost)
  foreach(arguments "init;-q" "checkout;-q;-b;trunk" "add;."
                    "commit;-q;-m;test;--no-gpg-sign" "tag;--no-sign;v1"
  )

    execute_process(
      COMMAND ${git} ${arguments}
      WORKING_DIRECTORY "${repositories}/fetched"
      RESULT_VARIABLE result
    )

    if(NOT result EQUAL 0)
      message(FATAL_ERROR "git ${arguments} failed")
    endif()
  endforeach()

  add_configure_test(
    git_repository "added core_fetched.*configured successfully"
    "file://${repositories}/fetched#v1"
  )

  add_configure_test(
    git_repository_default_branch
    "default branch.*added core_fetched.*configured successfully"
    "file://${repositories}/fetched"
  )
endif()
