# Copyright (c) 2018 Christopher Hinz
# Copyright (c) 2014 Thomas Heller
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# Replace the "-NOTFOUND" by empty var in case the property is not found
macro(get_target_property var target property)
  _get_target_property(${var} ${target} ${property})
  list(FILTER ${var} EXCLUDE REGEX "-NOTFOUND$")
endmacro(get_target_property)

# https://github.com/boost-cmake/bcm/blob/master/share/bcm/cmake/BCMPkgConfig.cmake
# https://gitlab.kitware.com/cmake/cmake/issues/17984

set(_hpx_generate_package_utils_dir ${CMAKE_CURRENT_LIST_DIR})

# Recursively add the interface_include_dirs of the dependencies and link them
function(
  hpx_collect_usage_requirements
  target
  compile_definitions
  compile_options
  pic_option
  include_directories
  system_include_directories
  link_libraries
  link_options
  already_processed_targets
  is_component
)
  cmake_parse_arguments(collect "" "" "EXCLUDE" ${ARGN})

  if(${target} IN_LIST collect_EXCLUDE)
    return()
  endif()

  # Check if the target has already been processed
  list(FIND ${already_processed_targets} ${target} _found)
  if(NOT (${_found} EQUAL -1))
    return()
  endif()

  set(_already_processed_targets ${${already_processed_targets}} ${target})

  get_target_property(
    _target_compile_definitions ${target} INTERFACE_COMPILE_DEFINITIONS
  )
  get_target_property(
    _target_compile_options ${target} INTERFACE_COMPILE_OPTIONS
  )
  get_target_property(
    _target_pic_option ${target} INTERFACE_POSITION_INDEPENDENT_CODE
  )
  get_target_property(
    _target_include_directories ${target} INTERFACE_INCLUDE_DIRECTORIES
  )
  get_target_property(
    _target_system_include_directories ${target}
    INTERFACE_SYSTEM_INCLUDE_DIRECTORIES
  )
  get_target_property(_target_link_libraries ${target} INTERFACE_LINK_LIBRARIES)
  get_target_property(_target_link_options ${target} INTERFACE_LINK_OPTIONS)
  get_target_property(_target_type ${target} TYPE)

  if(NOT "${_target_type}" STREQUAL "INTERFACE_LIBRARY")
    get_target_property(_target_imported_location ${target} IMPORTED_LOCATION)
    list(APPEND _target_link_libraries ${_target_imported_location})
  endif()

  # If the target is a library link against it.
  if("${_target_type}" STREQUAL "STATIC_LIBRARY" OR "${_target_type}" STREQUAL
                                                    "SHARED_LIBRARY"
  )
    # Necessary cause TARGET_FILE doesn't find the target in the install dir
    if(${is_component})
      # We put the link directory and let the user specify -l<component>
      set(_libraries
          -L$<INSTALL_INTERFACE:${CMAKE_INSTALL_LIBDIR}>$<BUILD_INTERFACE:$<TARGET_FILE_DIR:${target}>>
      )
    else()
      get_property(
        whole_archive
        TARGET ${target}
        PROPERTY HPX_WHOLE_ARCHIVE
      )
      if(whole_archive)
        # The whole-archive option supplies the archive itself. Preserve its
        # installed library search path without a second library argument.
        set(_libraries "$<INSTALL_INTERFACE:-L${CMAKE_INSTALL_LIBDIR}>")
      else()
        set(_libraries
            $<INSTALL_INTERFACE:-L${CMAKE_INSTALL_LIBDIR};-l$<TARGET_FILE_BASE_NAME:$<TARGET_NAME:${target}>>>$<BUILD_INTERFACE:$<TARGET_FILE:${target}>>
        )
      endif()
    endif()
  else()
    set(_libraries "")
  endif()

  # In case of components no need to do the recursive search
  if(NOT ${is_component})
    foreach(dep IN LISTS _target_link_libraries)

      if(${dep} MATCHES "^\\$<LINK_ONLY:([^>]+)>$")
        # This a private link dependency. Do not inherit the target's usage
        # requirements.
        set(dep_target ${CMAKE_MATCH_1})
        if(TARGET ${dep_target})
          get_target_property(dep_type ${dep_target} TYPE)
          if("${dep_type}" STREQUAL "STATIC_LIBRARY" OR "${dep_type}" STREQUAL
                                                        "SHARED_LIBRARY"
          )
            # The file of the dependency, not of ${target}: that is an object
            # library if it is a module, which has no file. An imported library
            # isn't installed with HPX, so it is where it is found now.
            get_target_property(dep_imported ${dep_target} IMPORTED)
            if(dep_imported)
              set(_libraries ${_libraries} $<TARGET_FILE:${dep_target}>)
            else()
              set(_libraries
                  ${_libraries}
                  $<INSTALL_INTERFACE:${CMAKE_INSTALL_LIBDIR}/$<TARGET_FILE_NAME:$<TARGET_NAME:${dep_target}>>>$<BUILD_INTERFACE:$<TARGET_FILE:${dep_target}>>
              )
            endif()
          endif()
        elseif("${dep_target}" MATCHES "^-l")
          set(_libraries ${_libraries} ${dep_target})
        else()
          set(_libraries ${_libraries} -l${dep_target})
        endif()

      elseif(TARGET ${dep})
        # This is a public dependency. Follow the dependency graph and add the
        # target's usage requirements.
        if(NOT dep IN_LIST _already_processed_targets)
          # This is not put inside a function in order not to hide the
          # recursivity
          hpx_collect_usage_requirements(
            ${dep}
            dep_compile_definitions
            dep_compile_options
            dep_pic_option
            dep_include_directories
            dep_system_include_directories
            dep_link_libraries
            dep_link_options
            _already_processed_targets
            ${is_component}
            EXCLUDE ${collect_EXCLUDE}
          )
          list(APPEND _target_compile_definitions "${dep_compile_definitions}")
          list(APPEND _target_compile_options "${dep_compile_options}")
          list(APPEND _target_include_directories "${dep_include_directories}")
          list(APPEND _target_system_include_directories
               "${dep_system_include_directories}"
          )
          list(APPEND _libraries "${dep_link_libraries}")
          list(APPEND _target_link_options "${dep_link_options}")
          if(dep_pic_option)
            set(_target_pic_option ON)
          endif()
        endif()

      elseif(${dep} MATCHES "::@")
        # Skip targets beginning with ::@ as they come from object libraries
        # which do not need to be linked.
      elseif(${dep} MATCHES "\\$<TARGET_NAME_IF_EXISTS:")
        # Skip conditional targets like $<TARGET_NAME_IF_EXISTS:hpx> as they are
        # not useful for pkgconfig file generation.
      elseif(${dep} MATCHES "\\$<")
        # This is a plain generator expression. As we can not determine its type
        # at this point, just assume that it is an absolute path.
        set(_libraries ${_libraries} ${dep})

      elseif(${dep} MATCHES "^-l")
        # This is a library with a linker flag.
        set(_libraries ${_libraries} ${dep})

      else()
        # This is a plain path.
        if(IS_ABSOLUTE ${dep})
          set(_libraries ${_libraries} ${dep})
          # This is a link flag put as a link_libraries (to solve some cmake
          # problems)
        elseif(${dep} MATCHES "^-")
          set(_libraries ${_libraries} ${dep})
        else()
          set(_libraries ${_libraries} -l${dep})
        endif()

      endif()

    endforeach()
  endif()

  # Remove duplicates for include dir but not for link cause order is important
  list(REMOVE_DUPLICATES _target_include_directories)
  list(REMOVE_DUPLICATES _target_system_include_directories)

  set(${compile_definitions}
      ${_target_compile_definitions}
      PARENT_SCOPE
  )
  set(${compile_options}
      ${_target_compile_options}
      PARENT_SCOPE
  )
  set(${pic_option}
      "${_target_pic_option}"
      PARENT_SCOPE
  )
  set(${include_directories}
      ${_target_include_directories}
      PARENT_SCOPE
  )
  set(${system_include_directories}
      ${_target_system_include_directories}
      PARENT_SCOPE
  )
  set(${link_libraries}
      ${_libraries}
      PARENT_SCOPE
  )
  set(${link_options}
      ${_target_link_options}
      PARENT_SCOPE
  )
  set(${already_processed_targets}
      ${_already_processed_targets}
      PARENT_SCOPE
  )

endfunction(hpx_collect_usage_requirements)

# Isolate the build properties from the install ones
function(hpx_sanitize_usage_requirements property is_build)

  foreach(prop IN LISTS ${property})
    if(is_build)
      string(REPLACE "$<BUILD_INTERFACE:" "$<1:" prop "${prop}")
      string(REPLACE "$<INSTALL_INTERFACE:" "$<0:" prop "${prop}")
    else()
      string(REPLACE "$<BUILD_INTERFACE:" "$<0:" prop "${prop}")
      string(REPLACE "$<INSTALL_INTERFACE:-L$<TARGET_FILE_DIR:"
                     "$<1:-L$<TARGET_FILE_DIR:" prop "${prop}"
      )
      string(REPLACE "$<INSTALL_INTERFACE:-L/" "$<1:-L/" prop "${prop}")
      string(REPLACE "$<INSTALL_INTERFACE:-L" "$<1:-L${CMAKE_INSTALL_PREFIX}/"
                     prop "${prop}"
      )
      string(REPLACE "$<INSTALL_INTERFACE:" "$<1:${CMAKE_INSTALL_PREFIX}/" prop
                     "${prop}"
      )
    endif()
    set(_sanitized_property ${_sanitized_property} ${prop})
  endforeach()
  set(${property}
      ${_sanitized_property}
      PARENT_SCOPE
  )

endfunction(hpx_sanitize_usage_requirements)

function(hpx_filter_language_flags cflag_list)
  set(_cflag_list "${${cflag_list}}")
  # We are always in CXX, so replace conditional values with the values
  # themselves
  string(REGEX REPLACE "\\$<\\$<COMPILE_LANGUAGE:CXX>:([^>]*)>?" "\\1"
                       _cflag_list "${_cflag_list}"
  )
  # Remove conditional values for other languages
  string(REGEX REPLACE "\\$<\\$<COMPILE_LANGUAGE:[^>]*>:([^>]*)>?" ""
                       _cflag_list "${_cflag_list}"
  )
  # $<COMPILE_LANG_AND_ID:...> (used e.g. by FindMPI and FindThreads to wrap
  # -pthread for CUDA) can only be evaluated for a binary target, not by
  # file(GENERATE), so evaluate it here for CXX and the current compiler
  string(REGEX MATCHALL "\\$<COMPILE_LANG_AND_ID:[^>]*>" _lang_and_id_exprs
               "${_cflag_list}"
  )
  list(REMOVE_DUPLICATES _lang_and_id_exprs)
  foreach(_expr IN LISTS _lang_and_id_exprs)
    string(REGEX REPLACE "^\\$<COMPILE_LANG_AND_ID:(.*)>$" "\\1" _args
                         "${_expr}"
    )
    string(REPLACE "," ";" _args "${_args}")
    list(POP_FRONT _args _lang)
    set(_value 0)
    if(_lang STREQUAL "CXX" AND CMAKE_CXX_COMPILER_ID IN_LIST _args)
      set(_value 1)
    endif()
    string(REPLACE "${_expr}" "${_value}" _cflag_list "${_cflag_list}")
  endforeach()

  set(${cflag_list}
      ${_cflag_list}
      PARENT_SCOPE
  )
endfunction(hpx_filter_language_flags)

# Append the corresponding (-D, -I) flags for the compilation
function(
  hpx_construct_cflag_list
  compile_definitions
  compile_options
  pic_option
  include_directories
  sys_include_dirs
  cflag_list
)

  # Clang targeting the MSVC ABI rejects -fPIC.
  if(pic_option AND NOT (WIN32 AND NOT MINGW))
    set(_cflag_list "${_cflag_list} -fPIC")
  endif()
  set(_cflag_list
      "${_cflag_list} $<$<BOOL:${${compile_definitions}}>:-D$<JOIN:${${compile_definitions}}, -D>>"
  )
  set(_cflag_list "${_cflag_list} $<JOIN:${${compile_options}}, >")
  set(_cflag_list
      "${_cflag_list} $<$<BOOL:${${include_directories}}>:-I$<JOIN:${${include_directories}}, -I>>"
  )
  # NOTE: This uses -I and not -isystem in lack of a good way to filter out
  # compiler search paths.
  set(_cflag_list
      "${_cflag_list} $<$<BOOL:${${sys_include_dirs}}>:-I$<JOIN:${${sys_include_dirs}}, -I>>"
  )
  set(${cflag_list}
      ${_cflag_list}
      PARENT_SCOPE
  )

endfunction(hpx_construct_cflag_list)

function(hpx_construct_library_list link_libraries link_options library_list)
  foreach(library IN LISTS ${link_libraries})
    if(IS_ABSOLUTE ${library})
      get_filename_component(_library_path ${library} DIRECTORY)
      get_filename_component(_library_name ${library} NAME_WE)
      string(REPLACE "${CMAKE_SHARED_LIBRARY_PREFIX}" "" _library_name
                     ${_library_name}
      )
      set(_library_list
          "${_library_list} -L${_library_path} -l${_library_name}"
      )
    else()
      set(_library_list "${_library_list} ${library}")
    endif()
  endforeach()
  foreach(option IN LISTS ${link_options})
    # $<HOST_LINK:...> (used by FindMPI for the MPI wrapper's link flags) can
    # only be evaluated for a binary target, not by file(GENERATE)
    string(REPLACE "$<HOST_LINK:SHELL:" "$<1:" option "${option}")
    string(REPLACE "$<HOST_LINK:" "$<1:" option "${option}")
    string(REGEX REPLACE "\\$<TARGET_LINK:(.*)>" "\\1" option "${option}")
    set(_library_list "${_library_list} ${option}")
  endforeach()
  set(${library_list}
      ${_library_list}
      PARENT_SCOPE
  )
endfunction(hpx_construct_library_list)

# Configure the corresponding package config template for the specified
# ${template}
function(hpx_generate_pkgconfig_from_target target template is_build)
  cmake_parse_arguments(pkgconfig "" "" "EXCLUDE" ${ARGN})

  if(${is_build})
    set(OUTPUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/lib/pkgconfig/)
  else()
    # Parent_scope to use the same variable to install
    set(OUTPUT_DIR ${PROJECT_BINARY_DIR}${CMAKE_FILES_DIRECTORY}/)
    set(OUTPUT_DIR_PC
        ${OUTPUT_DIR}
        PARENT_SCOPE
    )
  endif()

  set(is_component FALSE)
  hpx_collect_usage_requirements(
    ${target}
    hpx_compile_definitions
    hpx_compile_options
    hpx_pic_option
    hpx_include_directories
    hpx_system_include_directories
    hpx_link_libraries
    hpx_link_options
    processed_targets
    ${is_component}
    EXCLUDE ${pkgconfig_EXCLUDE}
  )

  # Add all the components which aren't linked to hpx
  set(_component_list ${HPX_COMPONENTS})
  hpx_handle_component_dependencies(_component_list)
  set(is_component TRUE)
  foreach(component IN LISTS _component_list)
    hpx_collect_usage_requirements(
      ${component}
      dep_compile_definitions
      dep_compile_options
      dep_pic_option
      dep_include_directories
      dep_system_include_directories
      dep_link_libraries
      dep_link_options
      processed_targets
      ${is_component}
    )
    list(APPEND hpx_compile_definitions ${dep_compile_definitions})
    list(APPEND hpx_compile_options ${dep_compile_options})
    list(APPEND hpx_include_directories ${dep_include_directories})
    list(APPEND hpx_system_include_directories
         ${dep_system_include_directories}
    )
    list(APPEND hpx_link_libraries ${dep_link_libraries})
    list(APPEND hpx_link_options ${dep_link_options})
    if(${dep_pic_option})
      set(hpx_pic_option ON)
    endif()
  endforeach()

  # Whole-archive options are emitted before ordinary libraries by CMake.
  # Preserve that order in pkg-config, and use the installed archive path rather
  # than a build-tree target file for the installed .pc file.
  if(APPLE)
    string(CONCAT whole_archive_pattern
                  "^\\$<HOST_LINK:LINKER:SHELL:-force_load "
                  "\"\\$<TARGET_FILE:\\$<TARGET_NAME:([^>]+)>>\">$"
    )
  elseif(MSVC)
    string(CONCAT whole_archive_pattern
                  "^\\$<HOST_LINK:LINKER:SHELL:\"/WHOLEARCHIVE:"
                  "\\$<TARGET_FILE:\\$<TARGET_NAME:([^>]+)>>\">$"
    )
  elseif(WIN32 AND NOT MINGW)
    string(CONCAT whole_archive_pattern
                  "^\\$<HOST_LINK:SHELL:\"--for-linker=/WHOLEARCHIVE:"
                  "\\$<TARGET_FILE:\\$<TARGET_NAME:([^>]+)>>\">$"
    )
  else()
    string(
      CONCAT whole_archive_pattern
             "^\\$<HOST_LINK:SHELL:-Wl\\$<COMMA>--whole-archive "
             "\"\\$<TARGET_FILE:\\$<TARGET_NAME:([^>]+)>>\" "
             "-Wl\\$<COMMA>--no-whole-archive>$"
    )
  endif()
  set(whole_archive_modules)
  foreach(option IN LISTS hpx_link_options)
    if(option MATCHES "${whole_archive_pattern}")
      list(APPEND whole_archive_modules ${CMAKE_MATCH_1})
      list(REMOVE_ITEM hpx_link_options "${option}")
    endif()
  endforeach()
  list(REMOVE_DUPLICATES whole_archive_modules)
  set(whole_archive_libraries)
  foreach(module IN LISTS whole_archive_modules)
    string(CONCAT module_archive "$<INSTALL_INTERFACE:${CMAKE_INSTALL_LIBDIR}/"
                  "$<TARGET_FILE_NAME:$<TARGET_NAME:${module}>>>"
                  "$<BUILD_INTERFACE:$<TARGET_FILE:${module}>>"
    )
    # Remove ordinary occurrences collected from private link dependencies.
    # pkgconf can remove earlier occurrences of duplicate linker arguments.
    list(REMOVE_ITEM hpx_link_libraries "${module_archive}")
    if(APPLE)
      # Resolve the archive path directly; the install libdir may be absolute.
      if(is_build)
        set(module_archive "$<TARGET_FILE:${module}>")
      else()
        set(module_archive
            "${CMAKE_INSTALL_FULL_LIBDIR}/$<TARGET_FILE_NAME:${module}>"
        )
      endif()
      list(APPEND whole_archive_libraries
           "-Xlinker -force_load -Xlinker \"${module_archive}\""
      )
    elseif(WIN32 AND NOT MINGW)
      if(MSVC)
        list(APPEND whole_archive_libraries "-WHOLEARCHIVE:${module_archive}")
      else()
        list(APPEND whole_archive_libraries
             "--for-linker='/WHOLEARCHIVE:${module_archive}'"
        )
      endif()
    else()
      list(APPEND whole_archive_libraries "${module_archive}")
    endif()
  endforeach()
  if(whole_archive_libraries)
    if(APPLE)
      # Keep each -force_load and its path together in a response file. pkgconf
      # can otherwise remove repeated linker arguments.
      string(JOIN "\n" whole_archive_flags ${whole_archive_libraries})
      set(response_file "${template}_$<LOWER_CASE:$<CONFIG>>_whole_archive.rsp")
      file(
        GENERATE
        OUTPUT "${OUTPUT_DIR}/${response_file}"
        CONTENT "${whole_archive_flags}\n"
      )
      if(NOT is_build)
        set(response_files "${OUTPUT_DIR}/${response_file}")
        if(CMAKE_CONFIGURATION_TYPES)
          set(response_files)
          foreach(config_type IN LISTS CMAKE_CONFIGURATION_TYPES)
            string(TOLOWER "${config_type}" config_lower)
            list(APPEND response_files
                 "${OUTPUT_DIR}/${template}_${config_lower}_whole_archive.rsp"
            )
          endforeach()
        endif()
        install(
          FILES ${response_files}
          DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig
          COMPONENT pkgconfig
        )
      endif()
      list(PREPEND hpx_link_libraries "'@\${pcfiledir}/${response_file}'")
    elseif(WIN32 AND NOT MINGW)
      list(PREPEND hpx_link_libraries ${whole_archive_libraries})
    else()
      list(PREPEND hpx_link_libraries "-Wl,--whole-archive"
           ${whole_archive_libraries} "-Wl,--no-whole-archive"
      )
    endif()
  endif()

  # Filter between install and build interface
  hpx_sanitize_usage_requirements(hpx_compile_definitions ${is_build})
  hpx_sanitize_usage_requirements(hpx_compile_options ${is_build})
  hpx_sanitize_usage_requirements(hpx_include_directories ${is_build})
  hpx_sanitize_usage_requirements(hpx_system_include_directories ${is_build})
  hpx_sanitize_usage_requirements(hpx_link_libraries ${is_build})
  hpx_sanitize_usage_requirements(hpx_link_options ${is_build})

  hpx_construct_cflag_list(
    hpx_compile_definitions hpx_compile_options hpx_pic_option
    hpx_include_directories hpx_system_include_directories hpx_cflags_list
  )
  # Generator expressions that depend on language must be filtered out
  hpx_filter_language_flags(hpx_cflags_list)
  hpx_construct_library_list(
    hpx_link_libraries hpx_link_options hpx_library_list
  )

  get_property(is_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
  if(is_multi_config)
    # For multi-config generators, we generate a single template and use
    # configuration-specific file generation.
    configure_file(
      ${_hpx_generate_package_utils_dir}/templates/${template}.pc.in
      ${OUTPUT_DIR}${template}_configurable.pc.in @ONLY ESCAPE_QUOTES
    )

    set(config_types ${CMAKE_CONFIGURATION_TYPES})
    if(NOT config_types)
      set(config_types Debug Release RelWithDebInfo MinSizeRel)
    endif()

    set(default_config "")
    foreach(config_type ${config_types})
      string(TOLOWER ${config_type} config_lower)

      file(
        GENERATE
        OUTPUT ${OUTPUT_DIR}/${template}_${config_lower}.pc
        INPUT ${OUTPUT_DIR}${template}_configurable.pc.in
        CONDITION "$<CONFIG:${config_type}>"
      )

      # We track a default configuration (preferring Release) to generate the
      # legacy .pc file for backward compatibility.
      if(NOT default_config OR "${config_lower}" STREQUAL "release")
        if(NOT default_config OR NOT "${default_config}" STREQUAL "release")
          if("${config_lower}" MATCHES "rel")
            set(default_config ${config_type})
          endif()
        endif()
      endif()
    endforeach()

    if(default_config)
      file(
        GENERATE
        OUTPUT ${OUTPUT_DIR}/${template}.pc
        INPUT ${OUTPUT_DIR}${template}_configurable.pc.in
        CONDITION "$<CONFIG:${default_config}>"
      )
    endif()
  else()
    # Logic for single-config generators
    string(TOLOWER ${CMAKE_BUILD_TYPE} build_type)

    configure_file(
      ${_hpx_generate_package_utils_dir}/templates/${template}.pc.in
      ${OUTPUT_DIR}${template}_${build_type}.pc.in @ONLY ESCAPE_QUOTES
    )

    file(
      GENERATE
      OUTPUT ${OUTPUT_DIR}/${template}_${build_type}.pc
      INPUT ${OUTPUT_DIR}${template}_${build_type}.pc.in
    )

    if("${build_type}" MATCHES "rel")
      file(
        GENERATE
        OUTPUT ${OUTPUT_DIR}/${template}.pc
        INPUT ${OUTPUT_DIR}${template}_${build_type}.pc.in
      )
    endif()
  endif()

endfunction(hpx_generate_pkgconfig_from_target)
