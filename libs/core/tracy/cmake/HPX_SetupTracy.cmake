# Copyright (c) 2026 Hartmut Kaiser
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

include(HPX_AddDefinitions)

if(NOT TARGET tracy::tracy)
  if(FETCHCONTENT_SOURCE_DIR_TRACY)
    hpx_info(
      "Tracy will be used through CMake's FetchContent from FETCHCONTENT_SOURCE_DIR_TRACY=${FETCHCONTENT_SOURCE_DIR_TRACY}"
    )
  else()
    hpx_info(
      "Tracy will be fetched using CMake's FetchContent (HPX_WITH_TRACY_TAG=${HPX_WITH_TRACY_TAG})"
    )
  endif()

  include(FetchContent)
  fetchcontent_declare(
    tracy
    GIT_REPOSITORY https://github.com/wolfpld/tracy
    GIT_TAG ${HPX_WITH_TRACY_TAG}
    GIT_SHALLOW TRUE
  )

  # Set the correct build options for Tracy and make it available. 0.14 defaults
  # TRACY_ENABLE OFF; without forcing it on, a HPX build with HPX_WITH_TRACY=ON
  # compiles, links, and records nothing. TRACY_STATIC=ON keeps TracyClient a
  # static library even under BUILD_SHARED_LIBS=ON, so its link step does not
  # need HpxDbgHelp* to be resolvable outside hpx_tracy (LTO still picks OBJECT
  # visibility and is unaffected).
  set(TRACY_ENABLE
      ON
      CACHE BOOL "" FORCE
  )
  set(TRACY_FIBERS
      ON
      CACHE BOOL "" FORCE
  )
  set(TRACY_ON_DEMAND
      ON
      CACHE BOOL "" FORCE
  )
  set(TRACY_STATIC
      ON
      CACHE BOOL "" FORCE
  )
  if(HPX_WITH_TRACY_REMOTE_ACCESS)
    set(TRACY_ONLY_LOCALHOST
        OFF
        CACHE BOOL "" FORCE
    )
    set(TRACY_NO_BROADCAST
        OFF
        CACHE BOOL "" FORCE
    )
  else()
    set(TRACY_ONLY_LOCALHOST
        ON
        CACHE BOOL "" FORCE
    )
    set(TRACY_NO_BROADCAST
        ON
        CACHE BOOL "" FORCE
    )
  endif()

  fetchcontent_makeavailable(tracy)

  set(TRACY_ROOT ${tracy_SOURCE_DIR})

  # adjust more settings for the TracyClient target
  target_compile_definitions(
    TracyClient
    PUBLIC $<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>:TRACY_NO_VERIFY>
  )
  if(HPX_WITH_TRACY_VERBOSE)
    target_compile_definitions(
      TracyClient PUBLIC $<$<CONFIG:Debug>:TRACY_VERBOSE>
    )
  endif()
  # Serialise Tracy's DbgHelp calls against HPX's own via the wrappers in
  # hpx_debugging (dbghelp_lock.cpp). TracyClient is static (forced above).
  if(WIN32)
    target_compile_definitions(TracyClient PUBLIC TRACY_DBGHELP_LOCK=HpxDbgHelp)
  endif()
  # MinGW scans hpx_core before TracyClient. Force extraction of these wrappers
  # while scanning hpx_core, before TracyClient references them. Link options
  # propagate to installed consumers without introducing a target-level cycle.
  if(MINGW AND HPX_WITH_STATIC_LINKING)
    target_link_options(
      TracyClient INTERFACE "LINKER:--undefined=HpxDbgHelpInit"
      "LINKER:--undefined=HpxDbgHelpLock" "LINKER:--undefined=HpxDbgHelpUnlock"
    )
  endif()
  target_compile_features(TracyClient PRIVATE cxx_std_${HPX_CXX_STANDARD})

  # cmake-format: off
  set_target_properties(
    TracyClient PROPERTIES
        FOLDER "Core/Dependencies"
        POSITION_INDEPENDENT_CODE ON
  )
  # cmake-format: on

  add_library(tracy INTERFACE)
  target_include_directories(
    tracy SYSTEM INTERFACE $<BUILD_INTERFACE:${TRACY_ROOT}/public>
                           $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
  )

  # Static builds link TracyClient into consumers, so it must ship in the
  # install export. Shared installs export only the wrapper; both targets are
  # needed in the build-tree export.
  set(tracy_targets tracy)
  if(HPX_WITH_STATIC_LINKING)
    list(APPEND tracy_targets TracyClient)
    target_link_libraries(tracy INTERFACE TracyClient)
  else()
    target_link_libraries(tracy INTERFACE $<BUILD_INTERFACE:TracyClient>)
  endif()

  install(
    TARGETS ${tracy_targets}
    EXPORT HPXTracyTarget
    COMPONENT core
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  )

  # Only static builds ship Tracy's headers, next to the exported TracyClient.
  # libbacktrace is Tracy's bundled internal impl; its headers include a generic
  # config.h that would collide with any consumer's own build. Tracy's upstream
  # install(FILES) excludes it for the same reason.
  if(HPX_WITH_STATIC_LINKING)
    install(
      DIRECTORY ${TRACY_ROOT}/public/
      DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
      COMPONENT core
      FILES_MATCHING
      PATTERN "*.hpp"
      PATTERN "*.h"
      PATTERN "libbacktrace" EXCLUDE
    )
  endif()

  export(
    TARGETS tracy TracyClient
    NAMESPACE tracy::
    FILE "${CMAKE_BINARY_DIR}/lib/cmake/${HPX_PACKAGE_NAME}/HPXTracyTarget.cmake"
  )

  install(
    EXPORT HPXTracyTarget
    NAMESPACE tracy::
    FILE HPXTracyTarget.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/${HPX_PACKAGE_NAME}
    COMPONENT cmake
  )

  add_library(tracy::tracy ALIAS tracy)
else()
  hpx_info(
    "Using predefined tracy::tracy; HPX_WITH_TRACY_REMOTE_ACCESS does not control its listener"
  )
endif()
