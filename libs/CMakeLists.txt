# Copyright (c) 2007-2026 Hartmut Kaiser
# Copyright (c)      2011 Bryce Lelbach
# Copyright (c)      2018 Nikunj Gupta
# Copyright (c) 2020 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

include(HPX_Message)
include(HPX_AddPseudoDependencies)
include(HPX_AddPseudoTarget)
include(HPX_CXXModules)
include(HPX_ConfigureIfChanged)

# ##############################################################################
# gather headers and sources

set(hpx_HEADERS)
set(hpx_SOURCES "${PROJECT_SOURCE_DIR}/libs/src/empty.cpp")
set(hpx_external_objects_SOURCES)

if(MSVC)
  # add natvis files to solution (supported starting VS2015)
  if(MSVC14)
    add_hpx_library_sources(
      hpx_natvis_files GLOB GLOBS "${PROJECT_SOURCE_DIR}/tools/VS/*.natvis"
    )
    list(APPEND hpx_external_OBJECTS ${hpx_natvis_files_SOURCES})
    source_group("Natvis Files" FILES ${hpx_natvis_files_SOURCES})
  endif()
endif()

set(hpx_external_SOURCES)
if("${HPX_PLATFORM_UC}" STREQUAL "ANDROID")
  list(APPEND hpx_external_SOURCES ${hpx_external_objects_SOURCES}
       "${Android_NDK_ROOT}/sources/android/cpufeatures/cpu-features.c"
  )
endif()

foreach(lib "hpx" "hpx_external" "hpx_generated")
  set(${lib}_SOURCES
      ${${lib}_SOURCES}
      CACHE INTERNAL "Sources for lib${lib}." FORCE
  )
  set(${lib}_HEADERS
      ${${lib}_HEADERS}
      CACHE INTERNAL "Headers for lib${lib}." FORCE
  )
endforeach()

# ##############################################################################
# make source groups
add_hpx_source_group(
  NAME hpx
  CLASS "Source Files"
  ROOT "${PROJECT_SOURCE_DIR}/libs/src"
  TARGETS ${hpx_SOURCES}
)

add_hpx_source_group(
  NAME hpx_generated
  CLASS "Source Files"
  ROOT "${PROJECT_BINARY_DIR}/libs"
)

add_hpx_source_group(
  NAME hpx
  CLASS "External Source Files"
  ROOT "${PROJECT_SOURCE_DIR}"
  TARGETS ${hpx_external_SOURCES}
)

if(NOT HPX_WITH_STATIC_LINKING)
  set(hpx_library_link_mode_core ${hpx_library_link_mode})
endif()

# ##############################################################################
# libhpx
add_library(
  hpx_full ${hpx_library_link_mode_core} ${hpx_SOURCES} ${hpx_external_SOURCES}
           ${hpx_external_OBJECTS} ${hpx_HEADERS}
)

if(HPX_WITH_PRECOMPILED_HEADERS)
  target_precompile_headers(hpx_full REUSE_FROM hpx_precompiled_headers)
endif()

target_link_libraries(
  hpx_full
  PUBLIC hpx_public_flags
  PRIVATE hpx_private_flags
)
target_link_libraries(hpx_full PUBLIC hpx_core)
target_link_libraries(hpx_full PUBLIC hpx_dependencies_boost)

# Set the basic search paths for the HPX headers
target_include_directories(
  hpx_full
  PUBLIC $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}>
         $<BUILD_INTERFACE:${PROJECT_BINARY_DIR}> $<INSTALL_INTERFACE:include>
)

target_link_libraries(hpx_full PUBLIC hpx_base_libraries)
set_target_properties(hpx_full PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(hpx_full PRIVATE HPX_COMPONENT_NAME=hpx HPX_EXPORTS)

# ##############################################################################
# libhpx
if(TARGET APEX::apex)
  # APEX won't get explicitly pulled into libhpx.so any more.  HOWEVER, we do
  # want to add the APEX link commands to all executables, so we use the
  # "INTERFACE" option for target_link_libraries. Because libhpx_apex is a
  # shared object library, we don't need to specify the whole archive.
  target_link_libraries(hpx_full INTERFACE APEX::apex)
endif()

if(TARGET Gperftools::gperftools)
  target_link_libraries(hpx_full PRIVATE Gperftools::gperftools)
endif()

if(TARGET Valgrind::valgrind)
  target_link_libraries(hpx_full PRIVATE Valgrind::valgrind)
endif()

if("${HPX_PLATFORM_UC}" STREQUAL "ANDROID")
  set_target_properties(
    hpx_full
    PROPERTIES CLEAN_DIRECT_OUTPUT 1
               OUTPUT_NAME hpx
               FOLDER "Core"
  )
else()
  set_target_properties(
    hpx_full
    PROPERTIES VERSION ${HPX_VERSION}
               SOVERSION ${HPX_SOVERSION}
               CLEAN_DIRECT_OUTPUT 1
               OUTPUT_NAME hpx
               FOLDER "Core"
  )
endif()

# ##############################################################################
# Exported targets
# ##############################################################################
set(_library_types
    "STATIC_LIBRARY;MODULE_LIBRARY;SHARED_LIBRARY;OBJECT_LIBRARY;INTERFACE_LIBRARY"
)
set(_is_executable "$<STREQUAL:$<TARGET_PROPERTY:TYPE>,EXECUTABLE>")
set(_is_library "$<IN_LIST:$<TARGET_PROPERTY:TYPE>,${_library_types}>")

add_library(hpx INTERFACE)
add_library(init INTERFACE)
add_library(wrap_main INTERFACE)
add_library(auto_wrap_main INTERFACE)

target_link_libraries(hpx INTERFACE hpx_full)

# hpx_interface and hpx_interface_wrap_main contain additional interface options
# to be passed to dependent targets. We create these as separate targets to
# easily filter out the generator expressions that can't be handled by the
# pkgconfig file generation.
add_library(hpx_interface INTERFACE)
target_link_libraries(
  hpx_interface INTERFACE $<${_is_executable}:HPXInternal::hpx_init>
)
target_compile_definitions(
  hpx_interface
  INTERFACE
    "$<${_is_executable}:HPX_APPLICATION_NAME_DEFAULT=$<TARGET_PROPERTY:NAME>>"
)
target_compile_definitions(
  hpx_interface
  INTERFACE "$<${_is_executable}:HPX_PREFIX_DEFAULT=\"${HPX_PREFIX}\">"
)
target_compile_definitions(
  hpx_interface INTERFACE "$<${_is_executable}:HPX_APPLICATION_EXPORTS>"
)
target_compile_definitions(
  hpx_interface INTERFACE "$<${_is_library}:HPX_LIBRARY_EXPORTS>"
)

add_library(hpx_interface_wrap_main INTERFACE)
target_link_libraries(
  hpx_interface_wrap_main INTERFACE $<${_is_executable}:HPXInternal::hpx_wrap>
)

target_link_libraries(wrap_main INTERFACE hpx_interface_wrap_main)
target_link_libraries(init INTERFACE HPXInternal::hpx_init)
target_link_libraries(hpx INTERFACE hpx_interface)

set(hpx_targets hpx wrap_main init plugin component)
set(hpx_internal_targets hpx_full hpx_interface hpx_interface_wrap_main)

add_library(hpx_interface_auto_wrap_main INTERFACE)
if(MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
  # The MSVC ABI has no weak symbols (also with clang), so instead we
  # force-include hpx/hpx_main.hpp into all C++ sources of the executable, which
  # redefines main() the same way as explicitly including the header would.
  if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU")
    set(_force_include "SHELL:-include hpx/hpx_main.hpp")
  else()
    set(_force_include "/FIhpx/hpx_main.hpp")
  endif()
  target_link_libraries(
    hpx_interface_auto_wrap_main INTERFACE hpx_interface_wrap_main
  )
  target_compile_options(
    hpx_interface_auto_wrap_main
    INTERFACE
      "$<$<AND:${_is_executable},$<COMPILE_LANGUAGE:CXX>>:${_force_include}>"
  )
  target_compile_definitions(
    hpx_interface_auto_wrap_main
    INTERFACE "$<${_is_executable}:HPX_AUTO_WRAP_MAIN_FORCE_INCLUDE>"
  )
else()
  target_link_libraries(
    hpx_interface_auto_wrap_main
    INTERFACE $<${_is_executable}:HPXInternal::hpx_auto_wrap>
  )
endif()
target_link_libraries(auto_wrap_main INTERFACE hpx_interface_auto_wrap_main)
set(hpx_targets ${hpx_targets} auto_wrap_main)
set(hpx_internal_targets ${hpx_internal_targets} hpx_interface_auto_wrap_main)

# HPX::component is to be linked privately to all HPX components
#
# NOTE: The _is_library guard only prevents simple mistakes of linking
# HPX::component to executables. It does not prevent linking it to libraries
# that are not components.
add_library(component INTERFACE)
target_compile_definitions(
  component
  INTERFACE
    "$<${_is_library}:HPX_COMPONENT_NAME_DEFAULT=hpx_$<TARGET_PROPERTY:NAME>>"
)
target_compile_definitions(
  component INTERFACE "$<${_is_library}:HPX_COMPONENT_EXPORTS>"
)

# HPX::plugin is to be linked privately to all HPX plugins NOTE: The _is_library
# guard only prevents simple mistakes of linking HPX::component to executables.
# It does not prevent linking it to libraries that are not components.
add_library(plugin INTERFACE)
target_compile_definitions(
  plugin
  INTERFACE
    "$<${_is_library}:HPX_PLUGIN_NAME_DEFAULT=hpx_$<TARGET_PROPERTY:NAME>>"
)

# cmake-format: off
install(
  TARGETS ${hpx_targets}
  EXPORT HPXTargets
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT runtime
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT runtime
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT runtime
)

install(
  TARGETS ${hpx_internal_targets}
  EXPORT HPXInternalTargets
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT runtime
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT runtime
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT runtime
)
# cmake-format: on

# install PDB if needed
if(MSVC AND NOT HPX_WITH_STATIC_LINKING)
  install(
    FILES $<TARGET_PDB_FILE:hpx_full>
    DESTINATION ${CMAKE_INSTALL_BINDIR}
    CONFIGURATIONS Debug RelWithDebInfo
    COMPONENT runtime
    OPTIONAL
  )
endif()

hpx_export_targets(${hpx_targets})
hpx_export_internal_targets(${hpx_internal_targets})

foreach(target ${hpx_targets})
  add_hpx_pseudo_dependencies(core ${target})
endforeach()

# add example pseudo targets needed for modules
if(HPX_WITH_EXAMPLES)
  add_hpx_pseudo_target(examples.modules)
  add_hpx_pseudo_dependencies(examples examples.modules)
endif()

# add test pseudo targets needed for modules
if(HPX_WITH_TESTS)
  if(HPX_WITH_TESTS_UNIT)
    add_hpx_pseudo_target(tests.unit.modules)
    add_hpx_pseudo_dependencies(tests.unit tests.unit.modules)
  endif()

  if(HPX_WITH_EXAMPLES AND HPX_WITH_TESTS_EXAMPLES)
    add_hpx_pseudo_target(tests.examples.modules)
    add_hpx_pseudo_dependencies(tests.examples tests.examples.modules)
  endif()

  if(HPX_WITH_TESTS_REGRESSIONS)
    add_hpx_pseudo_target(tests.regressions.modules)
    add_hpx_pseudo_dependencies(tests.regressions tests.regressions.modules)
  endif()

  if(HPX_WITH_TESTS_BENCHMARKS)
    add_hpx_pseudo_target(tests.performance.modules)
    add_hpx_pseudo_dependencies(tests.performance tests.performance.modules)
  endif()

  if(HPX_WITH_TESTS_HEADERS)
    add_hpx_pseudo_target(tests.headers.modules)
    add_hpx_pseudo_dependencies(tests.headers tests.headers.modules)
  endif()
endif()

hpx_info("")
hpx_info("Configuring modules:")

# Generate a file that lists all enabled modules for checks that might be
# optional based on the presence of a module or not
set(MODULE_ENABLED_MODULE_DEFINES)

# variables needed for config_strings_modules.hpp
set(CONFIG_STRINGS_MODULES_INCLUDES)
set(CONFIG_STRINGS_MODULES_ENTRIES)

set(HPX_LIBS
    core full
    CACHE INTERNAL "List of HPX libraries" FORCE
)

if(HPX_WITH_CXX_MODULES)
  # the standard header needs to be recreated from scratch
  unset(HPX_STANDARD_HEADERS CACHE)
  unset(HPX_ENABLED_CXX_MODULES CACHE)
endif()

foreach(lib ${HPX_LIBS})

  string(TOUPPER ${lib} uppercase_lib)
  if(HPX_WITH_CXX_MODULES)
    unset(HPX_${uppercase_lib}_ENABLED_CXX_MODULES CACHE)
  endif()

  # capitalize string
  string(SUBSTRING ${lib} 0 1 first_letter)
  string(TOUPPER ${first_letter} first_letter)
  string(REGEX REPLACE "^.(.*)" "${first_letter}\\1" cap_libname "${lib}")

  # NOTE: hpx_full (i.e. the target representing libhpx.so) is still created in
  # src/CMakeLists.txt. When all of hpx_full has been modularized the target
  # creation can move here as well.
  if(HPX_WITH_CXX_MODULES)
    add_library(hpx_${lib}_module STATIC)
    if(HPX_WITH_CXX_MODULE_STD AND (CMAKE_CXX_COMPILER_IMPORT_STD
                                    OR NOT CMAKE_VERSION VERSION_LESS "4.5")
    )
      set_target_properties(hpx_${lib}_module PROPERTIES CXX_MODULE_STD ON)
    endif()
    set_target_properties(
      hpx_${lib}_module PROPERTIES POSITION_INDEPENDENT_CODE ON
    )
    hpx_configure_module_producer(hpx_${lib}_module)

    target_link_libraries(
      hpx_${lib}_module
      PUBLIC hpx_${lib} hpx_public_flags
      PRIVATE hpx_private_flags
    )
    set_target_properties(hpx_${lib}_module PROPERTIES FOLDER "Core")

    add_hpx_source_group(
      NAME hpx_${lib}_module
      ROOT ${lib_module_basedir}
      CLASS "Source Files"
      TARGETS ${lib_module_file}
    )

    # prepare generation of module interface unit
    set(lib_module_basedir ${PROJECT_BINARY_DIR}/libs/${lib})
    set(lib_module_file
        "${lib_module_basedir}/hpx_${lib}${HPX_MODULE_INTERFACE_EXTENSION}"
    )
    set(modulename_upper "${uppercase_lib}")
  endif()

  if(${lib} STREQUAL "full")
    add_subdirectory(${lib})

    if(HPX_WITH_CXX_MODULES)
      hpx_configure_module_consumer(hpx_${lib} hpx_core_module_if)
      hpx_configure_module_consumer(hpx_${lib}_module hpx_core_module_if)
    endif()
  else()
    add_library(hpx_${lib} ${hpx_library_link_mode} src/empty.cpp)

    target_compile_definitions(hpx_${lib} PRIVATE HPX_${uppercase_lib}_EXPORTS)
    set_target_properties(hpx_${lib} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    set_target_properties(hpx_${lib} PROPERTIES FOLDER "Core")
    if(DEFINED HPX_LIBRARY_VERSION AND DEFINED HPX_SOVERSION)
      set_target_properties(
        hpx_${lib} PROPERTIES VERSION ${HPX_LIBRARY_VERSION} SOVERSION
                                                             ${HPX_SOVERSION}
      )
    endif()

    add_subdirectory(${lib})

    install(
      TARGETS hpx_${lib}
      EXPORT HPXInternalTargets
      LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT runtime
      ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT runtime
      RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT runtime
    )
    hpx_export_internal_targets(hpx_${lib})

    # install PDB if needed
    if(MSVC AND NOT HPX_WITH_STATIC_LINKING)
      install(
        FILES $<TARGET_PDB_FILE:hpx_${lib}>
        DESTINATION ${CMAKE_INSTALL_BINDIR}
        CONFIGURATIONS Debug RelWithDebInfo
        COMPONENT runtime
        OPTIONAL
      )
    endif()
  endif()

  if(HPX_WITH_CXX_MODULES)
    # generate list of headers to be #included by the module interface unit
    set(cxx_module_headers)
    foreach(cxx_module ${HPX_${uppercase_lib}_ENABLED_CXX_MODULES})
      set(cxx_module_headers
          "${cxx_module_headers}#include <hpx/modules/${cxx_module}.hpp>\n"
      )
    endforeach()

    hpx_configure_if_changed(
      INPUT "${HPX_SOURCE_DIR}/cmake/templates/hpx.ixx.in"
      OUTPUT ${lib_module_file}
      CONFIGURE_ARGS @ONLY
    )

    target_link_libraries(hpx INTERFACE hpx_${lib}_module_if)

    # cmake-format: off
    target_sources(
      hpx_${lib}_module PUBLIC
          FILE_SET hpx_${lib}_public_sources
              TYPE CXX_MODULES
              BASE_DIRS ${lib_module_basedir}
              FILES ${lib_module_file}
    )

    target_include_directories(hpx_${lib}_module PUBLIC
        $<BUILD_INTERFACE:${lib_module_basedir}>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_LIBDIR}/cmake/${HPX_PACKAGE_NAME}/${lib}>
    )

    # Clang emits DWARF-5 records while compiling the TracyClient library
    if(HPX_WITH_TRACY
       AND (NOT MSVC)
       AND (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
       AND (NOT (CMAKE_CXX_COMPILER_ID MATCHES "AppleClang"))
    )
      target_link_options(hpx_${lib} PRIVATE "-fuse-ld=lld")
    endif()

    install(
      TARGETS hpx_${lib}_module hpx_${lib}_module_if
      EXPORT HPXInternalTargets
      LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT runtime
      ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT runtime
      RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT runtime
      FILE_SET hpx_${lib}_public_sources
          DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/${HPX_PACKAGE_NAME}/${lib}
      CXX_MODULES_BMI
          DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/${HPX_PACKAGE_NAME}/${lib}
          COMPONENT runtime
    )
    hpx_export_internal_targets(hpx_${lib}_module hpx_${lib}_module_if)
    # cmake-format: on

  endif(HPX_WITH_CXX_MODULES)

  set(_hpx_${lib}_modules
      ${_hpx_${lib}_modules}
      PARENT_SCOPE
  )
endforeach()

if(HPX_WITH_CXX_MODULES)
  include(HPX_CollectStdHeaders)

  # Read names, guards, and macro-providing headers from standard_headers.inc
  hpx_get_standard_headers(_all_std_headers _std_header_guard_ _macro_headers)

  # Generate list of macro-providing headers for third_party_headers.hpp
  set(cxx_macro_standard_headers "")
  foreach(_macro_hdr ${_macro_headers})
    string(APPEND cxx_macro_standard_headers "#include <${_macro_hdr}>\n")
  endforeach()

  function(_hpx_append_std_header out_var std_header)
    if(NOT std_header STREQUAL "<version>")
      string(REGEX REPLACE "^<|>$" "" _clean_header "${std_header}")
      string(REGEX REPLACE "[^a-zA-Z0-9_]" "_" _var_suffix "${_clean_header}")
      set(_guard_var "_std_header_guard_${_var_suffix}")
      set(_text "${${out_var}}")
      if(DEFINED ${_guard_var})
        string(APPEND _text
               "#if ${${_guard_var}}\n# include ${std_header}\n#endif\n"
        )
      else()
        string(APPEND _text "#include ${std_header}\n")
      endif()
      set(${out_var}
          "${_text}"
          PARENT_SCOPE
      )
    endif()
  endfunction()

  # generate header file that #includes all required standard headers. Ensure
  # <version> is included first so feature-test macros are defined for guards.
  set(cxx_standard_headers "#include <version>\n")
  foreach(std_header ${HPX_STANDARD_HEADERS})
    _hpx_append_std_header(cxx_standard_headers "${std_header}")
  endforeach()

  # When using import std;, include the remaining headers from
  # standard_headers.inc before importing HPX modules so sources that include
  # headers not used in module interfaces (e.g. <regex>, <any>) do not hit
  # redefinitions after import HPX.Core;.
  set(cxx_extra_standard_headers "")
  foreach(std_header ${_all_std_headers})
    if(NOT std_header IN_LIST HPX_STANDARD_HEADERS AND NOT std_header STREQUAL
                                                       "<strstream>"
    )
      _hpx_append_std_header(cxx_extra_standard_headers "${std_header}")
    endif()
  endforeach()

  # Generate list of the headers that the modules have passed to add_hpx_module
  # as THIRD_PARTY_HEADERS. Code that only uses a module may not be able to find
  # them, it doesn't need them then.
  set(module_third_party_headers "")
  foreach(lib ${HPX_LIBS})
    string(TOUPPER ${lib} uppercase_lib)
    get_property(
      third_party_headers GLOBAL
      PROPERTY HPX_${uppercase_lib}_THIRD_PARTY_HEADERS
    )

    list(REMOVE_DUPLICATES third_party_headers)
    foreach(header ${third_party_headers})
      string(
        APPEND
        module_third_party_headers
        "#if defined(HPX_COMPILE_${uppercase_lib}_WITH_MODULES) || __has_include(<${header}>)\n"
        "#include <${header}>\n"
        "#endif\n"
      )
    endforeach()
  endforeach()

  hpx_configure_if_changed(
    INPUT "${HPX_SOURCE_DIR}/cmake/templates/std_headers.hpp.in"
    OUTPUT
      "${PROJECT_BINARY_DIR}/libs/core/config/include/hpx/config/std_headers.hpp"
    CONFIGURE_ARGS @ONLY
  )

  hpx_configure_if_changed(
    INPUT "${HPX_SOURCE_DIR}/cmake/templates/third_party_headers.hpp.in"
    OUTPUT
      "${PROJECT_BINARY_DIR}/libs/core/config/include/hpx/config/third_party_headers.hpp"
    CONFIGURE_ARGS @ONLY
  )
endif()

# add_hpx_module populates HPX_ENABLED_MODULES
foreach(module ${HPX_ENABLED_MODULES})
  string(TOUPPER ${module} uppercase_module)

  set(MODULE_ENABLED_MODULE_DEFINES
      "${MODULE_ENABLED_MODULE_DEFINES}#define HPX_HAVE_MODULE_${uppercase_module}\n"
  )
endforeach()

hpx_configure_if_changed(
  INPUT "${PROJECT_SOURCE_DIR}/cmake/templates/modules_enabled.hpp.in"
  OUTPUT
    "${PROJECT_BINARY_DIR}/libs/core/config/include/hpx/config/modules_enabled.hpp"
  CONFIGURE_ARGS @ONLY
)

if(MSVC AND HPX_COROUTINES_WITH_SWAP_CONTEXT_EMULATION)
  target_link_options(hpx_core PRIVATE "/EXPORT:switch_to_fiber")
endif()

if("EVE" IN_LIST HPX_DATAPAR_BACKENDS)
  target_link_libraries(hpx_core PUBLIC eve::eve)
endif()

if("SVE" IN_LIST HPX_DATAPAR_BACKENDS)
  target_link_libraries(hpx_core PUBLIC SVE::sve)
endif()

if("RVV" IN_LIST HPX_DATAPAR_BACKENDS)
  target_link_libraries(hpx_core PUBLIC RVV::rvv)
endif()

if(HPX_WITH_ITTNOTIFY)
  target_link_libraries(hpx_core PUBLIC Amplifier::amplifier)
endif()

if(HPX_WITH_TRACY)
  # Shared builds absorb TracyClient into hpx_core, so keep the target out of
  # the export. Static builds still need it at link time.
  if(HPX_WITH_STATIC_LINKING)
    target_link_libraries(hpx_core PUBLIC tracy::tracy)
  else()
    target_link_libraries(hpx_core PUBLIC $<BUILD_INTERFACE:tracy::tracy>)
  endif()
endif()

if(NOT HPX_WITH_DISTRIBUTED_RUNTIME AND TARGET APEX::apex)
  target_link_libraries(hpx_core INTERFACE APEX::apex)
endif()

if(TARGET STDEXEC::stdexec)
  target_link_libraries(hpx_core INTERFACE STDEXEC::stdexec)
endif()

if(HPX_WITH_PARCELPORT_GASNET AND GASNET_LIBRARY_DIRS)
  target_link_directories(hpx_core PUBLIC ${GASNET_LIBRARY_DIRS})
endif()

if(HPX_WITH_PARCELPORT_GASNET
   AND "${HPX_WITH_PARCELPORT_GASNET_CONDUIT}" STREQUAL "mpi"
   AND TARGET Mpi::mpi
)
  # the static GASNet mpi-conduit library needs libmpi, keep it even with
  # --as-needed; the flags exist for GNU-style linkers (all compilers on Linux,
  # not on macOS or with MSVC-style linkers)
  if(NOT APPLE AND NOT MSVC)
    target_link_libraries(
      hpx_core PUBLIC -Wl,--no-as-needed Mpi::mpi -Wl,--as-needed
    )
  else()
    target_link_libraries(hpx_core PUBLIC Mpi::mpi)
  endif()
endif()

if(HPX_WITH_MODULES_AS_STATIC_LIBRARIES OR HPX_WITH_STATIC_LINKING)
  target_link_libraries(hpx_core PUBLIC hpx_public_flags)
  target_link_libraries(hpx_core PUBLIC hpx_base_libraries)
  target_link_libraries(hpx_core PUBLIC hpx_dependencies_boost)
  target_link_libraries(hpx_core PUBLIC hpx_dependencies_allocator)
  target_link_libraries(hpx_core PUBLIC Hwloc::hwloc)
  target_link_libraries(hpx_core PUBLIC Asio::asio)

  if(HPX_FILESYSTEM_WITH_BOOST_FILESYSTEM_COMPATIBILITY)
    target_link_libraries(hpx_core PUBLIC Boost::filesystem)
  endif()
endif()

# We need to prevent depending on TBB, which is used as the implementation
# platform for parallel algorithms in stdlibc++
if(("${CMAKE_CXX_COMPILER_ID}" STREQUAL "GNU") OR ("${CMAKE_CXX_COMPILER_ID}"
                                                   STREQUAL "Clang")
)
  target_compile_definitions(
    hpx_public_flags INTERFACE _GLIBCXX_USE_TBB_PAR_BACKEND=0
  )
endif()
