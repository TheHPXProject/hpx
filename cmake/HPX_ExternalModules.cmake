# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# Builds modules from outside of HPX's source tree as a part of HPX. Each of the
# repositories listed in HPX_WITH_EXTERNAL_MODULES has a file
# hpx_external_modules.cmake in its main directory, which calls
# hpx_add_external_modules and defines the options of its modules. The modules
# themselves are in libs/core and libs/full of that repository, as in HPX.

include(HPX_Message)

# ~~~
# hpx_add_external_modules(<name>
#     [MINIMUM_HPX_VERSION <version>]
#     [CORE <modules>]
#     [FULL <modules>]
#     [PACKAGE_INCLUDES <files>])
#
# Called by the file hpx_external_modules.cmake of a repository, it lists the
# modules to add to HPX.
#
# CORE, FULL        the modules in libs/core and libs/full of the repository, at
#                   least one of the two is needed. The modules in libs/full
#                   are left out if HPX_WITH_DISTRIBUTED_RUNTIME is OFF
# PACKAGE_INCLUDES  files (without .cmake) in the directory cmake of the
#                   repository that find_package(HPX) includes as well
#
# The directory cmake of the repository is added to CMAKE_MODULE_PATH, and it is
# installed with the CMake files of HPX.
# ~~~
function(hpx_add_external_modules name)
  cmake_parse_arguments(
    external "" "MINIMUM_HPX_VERSION" "CORE;FULL;PACKAGE_INCLUDES" ${ARGN}
  )

  # the directory of the file calling this function
  set(root "${CMAKE_CURRENT_LIST_DIR}")

  if(external_UNPARSED_ARGUMENTS)
    hpx_error(
      "hpx_add_external_modules(${name}): unknown arguments: ${external_UNPARSED_ARGUMENTS}"
    )
  endif()

  if(NOT external_CORE AND NOT external_FULL)
    hpx_error(
      "hpx_add_external_modules(${name}): no modules are listed, CORE or FULL is needed"
    )
  endif()

  if(external_MINIMUM_HPX_VERSION AND HPX_VERSION VERSION_LESS
                                      external_MINIMUM_HPX_VERSION
  )

    hpx_error(
      "The external modules '${name}' need HPX V${external_MINIMUM_HPX_VERSION} or newer, this is V${HPX_VERSION}"
    )
  endif()

  # a library that no modules are listed for is skipped
  foreach(lib core full)
    string(TOUPPER ${lib} lib_upper)
    foreach(module ${external_${lib_upper}})
      set(module_dir "${root}/libs/${lib}/${module}")
      if(NOT EXISTS "${module_dir}/CMakeLists.txt")
        hpx_error(
          "The external module '${module}' of '${name}' doesn't exist: there is no ${module_dir}/CMakeLists.txt"
        )
      endif()

      if(EXISTS "${HPX_SOURCE_DIR}/libs/core/${module}/CMakeLists.txt"
         OR EXISTS "${HPX_SOURCE_DIR}/libs/full/${module}/CMakeLists.txt"
      )

        hpx_error(
          "The external module '${module}' of '${name}' has the name of one of HPX's own modules"
        )
      endif()

      get_property(other_dir GLOBAL PROPERTY HPX_EXTERNAL_MODULE_DIR_${module})
      if(other_dir)
        hpx_error(
          "The external module '${module}' exists twice: in ${other_dir} and in ${module_dir}"
        )
      endif()

      set_property(
        GLOBAL PROPERTY HPX_EXTERNAL_MODULE_DIR_${module} "${module_dir}"
      )

      set_property(
        GLOBAL APPEND PROPERTY HPX_EXTERNAL_${lib_upper}_MODULES ${module}
      )
    endforeach()
  endforeach()

  # the CMake files are installed next to those of HPX
  file(
    GLOB_RECURSE cmake_files
    RELATIVE "${root}/cmake"
    "${root}/cmake/*"
  )

  foreach(file ${cmake_files})
    if(EXISTS "${HPX_SOURCE_DIR}/cmake/${file}")
      hpx_error(
        "The file cmake/${file} of the external modules '${name}' has the name of one of HPX's own files"
      )
    endif()

    get_property(other_files GLOBAL PROPERTY HPX_EXTERNAL_MODULES_CMAKE_FILES)
    if("${file}" IN_LIST other_files)
      hpx_error(
        "The file cmake/${file} of the external modules '${name}' exists in another external repository as well"
      )
    endif()

    set_property(
      GLOBAL APPEND PROPERTY HPX_EXTERNAL_MODULES_CMAKE_FILES "${file}"
    )
  endforeach()

  foreach(file ${external_PACKAGE_INCLUDES})
    if(NOT EXISTS "${root}/cmake/${file}.cmake")
      hpx_error(
        "PACKAGE_INCLUDES of the external modules '${name}': there is no ${root}/cmake/${file}.cmake"
      )
    endif()

    set_property(
      GLOBAL APPEND PROPERTY HPX_EXTERNAL_MODULES_PACKAGE_INCLUDES "${file}"
    )

    # the configuration of the build tree includes it from here
    set_property(
      GLOBAL APPEND PROPERTY HPX_EXTERNAL_MODULES_PACKAGE_INCLUDE_FILES
                             "${root}/cmake/${file}.cmake"
    )
  endforeach()

  if(cmake_files)
    set_property(
      GLOBAL APPEND PROPERTY HPX_EXTERNAL_MODULES_CMAKE_DIRS "${root}/cmake"
    )

    set(CMAKE_MODULE_PATH
        ${CMAKE_MODULE_PATH} "${root}/cmake"
        PARENT_SCOPE
    )

    install(
      DIRECTORY "${root}/cmake/"
      DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/${HPX_PACKAGE_NAME}
      COMPONENT core
      PATTERN "templates" EXCLUDE
      PATTERN ".git" EXCLUDE
    )
  endif()

  set_property(GLOBAL APPEND PROPERTY HPX_EXTERNAL_MODULES_ROOTS "${root}")
  hpx_info(
    "External modules '${name}' (${root}): ${external_CORE} ${external_FULL}"
  )
endfunction()

# Sets the given variable to the directory of an entry of
# HPX_WITH_EXTERNAL_MODULES. An entry is a directory, or the URL of a git
# repository. The URL may be followed by '#' and a tag or a commit, without it
# the default branch of the repository is used.
function(hpx_get_external_modules_dir entry dir_variable)
  if("${entry}" MATCHES "://" OR "${entry}" MATCHES "^[^/]+@[^/]+:")
    if("${entry}" MATCHES "^([^#]+)#([^#]+)$")
      set(url "${CMAKE_MATCH_1}")
      set(tag "${CMAKE_MATCH_2}")
      set(tag_info "${tag}")
    elseif(NOT "${entry}" MATCHES "#")
      set(url "${entry}")
      # 'HEAD' alone would stay at the commit that was fetched first
      set(tag "origin/HEAD")
      set(tag_info
          "no tag or commit given, using the latest commit of the default branch"
      )
    else()
      hpx_error(
        "HPX_WITH_EXTERNAL_MODULES: '${entry}' has no valid tag or commit after the '#'"
      )
    endif()

    get_filename_component(name "${url}" NAME)
    string(REGEX REPLACE "\\.git$" "" name "${name}")
    string(MAKE_C_IDENTIFIER "${name}" name)
    string(TOLOWER "hpx_external_${name}" name)

    get_property(other_entry GLOBAL PROPERTY HPX_EXTERNAL_MODULES_URL_${name})
    if(other_entry)
      hpx_error(
        "HPX_WITH_EXTERNAL_MODULES: '${other_entry}' and '${entry}' have the same name"
      )
    endif()

    set_property(GLOBAL PROPERTY HPX_EXTERNAL_MODULES_URL_${name} "${entry}")

    hpx_info("Fetching external modules: ${url} (${tag_info})")

    include(FetchContent)
    # HPX adds the modules itself. SOURCE_SUBDIR points at a path that doesn't
    # exist, so that FetchContent_MakeAvailable doesn't add a CMakeLists.txt in
    # the main directory. An installed package can't replace the sources (see
    # HPX_SetupEve.cmake).
    set(FETCHCONTENT_TRY_FIND_PACKAGE_MODE NEVER)
    fetchcontent_declare(
      ${name}
      GIT_REPOSITORY "${url}"
      GIT_TAG "${tag}"
      SOURCE_SUBDIR _hpx_skip_cmakelists
    )

    fetchcontent_makeavailable(${name})
    set(dir "${${name}_SOURCE_DIR}")
  else()
    get_filename_component(dir "${entry}" ABSOLUTE BASE_DIR "${HPX_SOURCE_DIR}")
    if(NOT IS_DIRECTORY "${dir}")
      hpx_error("HPX_WITH_EXTERNAL_MODULES: the directory ${dir} doesn't exist")
    endif()
  endif()

  if(NOT EXISTS "${dir}/hpx_external_modules.cmake")
    hpx_error(
      "HPX_WITH_EXTERNAL_MODULES: there is no file hpx_external_modules.cmake in ${dir}"
    )
  endif()

  set(${dir_variable}
      "${dir}"
      PARENT_SCOPE
  )
endfunction()

# Checks what the file hpx_external_modules.cmake in the given directory did
function(hpx_check_external_modules dir)
  get_property(roots GLOBAL PROPERTY HPX_EXTERNAL_MODULES_ROOTS)
  if(NOT "${dir}" IN_LIST roots)
    hpx_error(
      "${dir}/hpx_external_modules.cmake has to call hpx_add_external_modules"
    )
  endif()

  # HPX clears these lists before it adds the modules.
  foreach(list HPX_STATIC_PARCELPORT_PLUGINS HPX_STATIC_DEVICE_CONDUIT_PLUGINS)
    if(${list})
      hpx_error(
        "${dir}/hpx_external_modules.cmake changes ${list}. This is too early, the CMakeLists.txt of the module has to do it"
      )
    endif()
  endforeach()
endfunction()

# Adds the external modules of the given library (core or full), and appends
# their names to the given list. Called once HPX's own modules were added. As
# for HPX's own modules, those of the full library need the distributed runtime.
macro(hpx_add_external_module_directories lib module_list)
  string(TOUPPER ${lib} _hpx_external_lib)
  get_property(
    _hpx_external_modules GLOBAL
    PROPERTY HPX_EXTERNAL_${_hpx_external_lib}_MODULES
  )

  if("${lib}" STREQUAL "full"
     AND NOT HPX_WITH_DISTRIBUTED_RUNTIME
     AND _hpx_external_modules
  )

    hpx_info(
      "External modules not added, as HPX_WITH_DISTRIBUTED_RUNTIME=OFF: ${_hpx_external_modules}"
    )

    set(_hpx_external_modules)
  endif()

  list(APPEND ${module_list} ${_hpx_external_modules})
  foreach(_hpx_external_module ${_hpx_external_modules})
    get_property(
      _hpx_external_dir GLOBAL
      PROPERTY HPX_EXTERNAL_MODULE_DIR_${_hpx_external_module}
    )

    add_subdirectory(
      "${_hpx_external_dir}"
      "${HPX_BINARY_DIR}/libs/${lib}/${_hpx_external_module}"
    )
  endforeach()
endmacro()
