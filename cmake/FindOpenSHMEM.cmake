# Copyright (c) 2025 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

macro(find_openshmem)
  # Only Open MPI's OpenSHMEM is supported. The package is located through
  # pkg-config (pkg_check_modules uses PKG_CONFIG_PATH and the standard install
  # locations), i.e. via the oshmem-c.pc, oshmem.pc or oshmem-cxx.pc module
  # files. oshmem-c/oshmem are preferred because they carry the -loshmem link
  # flag.
  find_package(PkgConfig QUIET)
  if(NOT PKG_CONFIG_FOUND)
    hpx_error("pkg-config was not found; OpenSHMEM detection requires it")
  endif()

  set(_oshmem_pkg_names oshmem-c oshmem oshmem-cxx)
  foreach(_pkg ${_oshmem_pkg_names})
    pkg_check_modules(OSHMEM QUIET IMPORTED_TARGET GLOBAL ${_pkg})
    if(OSHMEM_FOUND)
      set(OpenSHMEM_PKG ${_pkg})
      break()
    endif()
  endforeach()

  set(OpenSHMEM_FOUND ${OSHMEM_FOUND})

  if(NOT OpenSHMEM_FOUND)
    hpx_error(
      "Could not find Open MPI OpenSHMEM. Tried: ${_oshmem_pkg_names}. "
      "Please set PKG_CONFIG_PATH to the directory containing the oshmem.pc "
      "module files."
    )
  endif()

  if(NOT (OSHMEM_LIBRARY_DIRS OR OSHMEM_LIBRARIES))
    hpx_error("Could not find OSHMEM_LIBRARIES/OSHMEM_LIBRARY_DIRS")
  endif()

  # pkg-config doesn't list directories the compiler searches anyway
  if(NOT OSHMEM_INCLUDE_DIRS)
    include(CheckIncludeFileCXX)
    check_include_file_cxx("shmem.h" HPX_OPENSHMEM_HAVE_SHMEM_H)
    if(NOT HPX_OPENSHMEM_HAVE_SHMEM_H)
      hpx_error(
        "Could not find shmem.h: OSHMEM_INCLUDE_DIRS is empty, and the header is "
        "not in the default include directories of the compiler"
      )
    endif()
  endif()

  # Open MPI's oshmem moves data through its `spml/ucx` component, so a
  # UCX-enabled Open MPI is required for the transport to work at all.  Static
  # builds of Open MPI list the UCX libraries in pkg-config's `Libs.private`
  # field; the pkg_check_modules call above exposes those through the generated
  # <prefix>_STATIC_* results, which are used here for inspection only.  The
  # link line derived from the static query is intentionally not used: it drags
  # in Open MPI's own private dependencies (libevent, hwloc, pmix) that would
  # clash with HPX's copies.
  set(OpenSHMEM_UCX_FOUND FALSE)
  set(OpenSHMEM_UCX_LIBRARIES "")
  set(OpenSHMEM_UCX_LIBRARY_DIRS "")

  # A static oshmem built with `--with-ucx=...` records -lucp -luct -lucs -lucm
  # in `Libs.private`.  Match the library names rather than directory names so
  # that a UCX installed in a non-standard location still matches.
  set(_oshmem_ucx_libs "")
  foreach(_lib IN LISTS OSHMEM_STATIC_LIBRARIES)
    if(_lib MATCHES "^(ucp|uct|ucs|ucm)$")
      list(APPEND _oshmem_ucx_libs "${_lib}")
    endif()
  endforeach()

  if(_oshmem_ucx_libs)
    set(OpenSHMEM_UCX_FOUND TRUE)

    # Resolve each flag to the same directory Open MPI recorded, so that the
    # linker cannot silently satisfy -lucp from a different UCX that happened to
    # sit on the default search path.
    foreach(_lib IN LISTS _oshmem_ucx_libs)
      set(_ucx_lib "")
      foreach(_dir IN LISTS OSHMEM_STATIC_LIBRARY_DIRS)
        foreach(_suffix ${CMAKE_SHARED_LIBRARY_SUFFIX}
                        ${CMAKE_STATIC_LIBRARY_SUFFIX}
        )
          if(NOT _ucx_lib AND EXISTS "${_dir}/lib${_lib}${_suffix}")
            set(_ucx_lib "${_dir}/lib${_lib}${_suffix}")
            list(APPEND OpenSHMEM_UCX_LIBRARY_DIRS "${_dir}")
          endif()
        endforeach()
        if(_ucx_lib)
          break()
        endif()
      endforeach()

      if(_ucx_lib)
        list(APPEND OpenSHMEM_UCX_LIBRARIES "${_ucx_lib}")
      else()
        # No matching file next to the other Open MPI libraries; fall back to
        # the plain -l flag and let the linker resolve it.
        list(APPEND OpenSHMEM_UCX_LIBRARIES "-l${_lib}")
      endif()
    endforeach()

    if(OpenSHMEM_UCX_LIBRARY_DIRS)
      list(REMOVE_DUPLICATES OpenSHMEM_UCX_LIBRARY_DIRS)
    endif()

    hpx_info("OpenSHMEM: UCX detected in Open MPI's private libraries: "
             "${OpenSHMEM_UCX_LIBRARIES}"
    )
  else()
    # Shared builds of Open MPI don't list UCX in their pkg-config files: either
    # liboshmem itself is linked to libucp, or the `spml/ucx` component is a
    # plugin in Open MPI's component directory (Open MPI 4, `--enable-mca-dso`).
    # OpenSHMEM_UCX_LIBRARIES stays empty, the loader finds UCX.
    foreach(_lib IN LISTS OSHMEM_LINK_LIBRARIES)
      if(OpenSHMEM_UCX_FOUND
         OR NOT _lib MATCHES "/liboshmem[^/]*$"
         OR NOT EXISTS "${_lib}"
      )
        continue()
      endif()

      # the names of the libraries a shared library needs are plain strings in
      # it
      file(
        STRINGS "${_lib}" _oshmem_needs_ucp
        REGEX "libucp\\."
        LIMIT_COUNT 1
      )

      # next to the library, or below openmpi/lib (the packages of Debian and
      # Ubuntu)
      get_filename_component(_dir "${_lib}" DIRECTORY)
      file(
        GLOB _oshmem_spml_ucx
        "${_dir}/openmpi*/mca_spml_ucx${CMAKE_SHARED_MODULE_SUFFIX}"
        "${_dir}/openmpi/lib/openmpi*/mca_spml_ucx${CMAKE_SHARED_MODULE_SUFFIX}"
      )

      if(_oshmem_needs_ucp OR _oshmem_spml_ucx)
        set(OpenSHMEM_UCX_FOUND TRUE)
        hpx_info("OpenSHMEM: ${_lib} uses UCX")
      endif()
    endforeach()
  endif()

  if(NOT OpenSHMEM_UCX_FOUND)
    set(_oshmem_ucx_hint
        "OpenSHMEM was found, but neither the private libraries of "
        "'${OpenSHMEM_PKG}.pc' nor liboshmem and its components refer to UCX.  "
        "Open MPI was most likely built without '--with-ucx', in which case "
        "it has no 'spml/ucx' component and OpenSHMEM data movement will not "
        "work as expected."
    )

    if(HPX_OPENSHMEM_REQUIRE_UCX)
      hpx_error("${_oshmem_ucx_hint}")
    else()
      hpx_warn("${_oshmem_ucx_hint}")
      hpx_warn(
        "Set '-DHPX_OPENSHMEM_REQUIRE_UCX=ON' to turn this into a hard error."
      )
    endif()
  endif()

  message(STATUS "Found OpenSHMEM (${OpenSHMEM_PKG}): ${OSHMEM_INCLUDE_DIRS}")
endmacro()
