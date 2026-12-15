# Copyright (c) 2025 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

include(HPX_Message)
include(${CMAKE_CURRENT_LIST_DIR}/FindOpenSHMEM.cmake)

macro(hpx_setup_openshmem)
  if(NOT TARGET OpenSHMEM::openshmem)

    # When this macro runs at HPX build time the OpenSHMEM location is detected
    # through pkg-config (oshmem-c/oshmem/oshmem-cxx) and the resulting values
    # are cached.  When it runs on a consumer (find_package(HPX)) the cached
    # values are reused as-is, so the consumer needs neither pkg-config nor the
    # oshmem module files themselves. HPX_OPENSHMEM_REQUIRE_UCX may have been
    # turned on after the detection: it runs again then, and reports an error if
    # there is no UCX.
    if(NOT HPX_OPENSHMEM_LIBRARIES
       OR (COMMAND hpx_add_config_define
           AND HPX_OPENSHMEM_REQUIRE_UCX
           AND NOT HPX_OPENSHMEM_UCX_FOUND)
    )

      find_openshmem()

      if(NOT OpenSHMEM_FOUND)
        hpx_error("OpenSHMEM was not found")
      endif()

      if(COMMAND hpx_add_config_define)
        hpx_add_config_define(HPX_HAVE_PARCELPORT_OPENSHMEM)
      endif()

      # `OSHMEM_LIBRARIES` is derived from the public `Libs` field only, so it
      # does not carry the UCX libraries that Open MPI keeps in `Libs.private`.
      # A shared link picks those up transitively through liboshmem.so's
      # DT_NEEDED entries; a static link does not, so append the explicitly
      # resolved UCX paths in that case.  The paths are absolute, so they cannot
      # be satisfied by a different UCX on the default search path. Use the full
      # paths: OSHMEM_LIBRARIES has only the names, without directories.
      set(_oshmem_link_libraries "${OSHMEM_LINK_LIBRARIES}")
      if(OpenSHMEM_UCX_LIBRARIES)
        list(APPEND _oshmem_link_libraries ${OpenSHMEM_UCX_LIBRARIES})
      endif()

      set(HPX_OPENSHMEM_LIBRARIES
          "${_oshmem_link_libraries}"
          CACHE INTERNAL "OpenSHMEM libraries" FORCE
      )
      set(HPX_OPENSHMEM_INCLUDE_DIRS
          "${OSHMEM_INCLUDE_DIRS}"
          CACHE INTERNAL "OpenSHMEM include directories" FORCE
      )
      set(HPX_OPENSHMEM_UCX_LIBRARIES
          "${OpenSHMEM_UCX_LIBRARIES}"
          CACHE INTERNAL "UCX libraries backing this OpenSHMEM installation"
                FORCE
      )
      set(HPX_OPENSHMEM_UCX_FOUND
          "${OpenSHMEM_UCX_FOUND}"
          CACHE INTERNAL "This OpenSHMEM installation uses UCX" FORCE
      )
    endif()

    add_library(OpenSHMEM::openshmem INTERFACE IMPORTED GLOBAL)
    set_target_properties(
      OpenSHMEM::openshmem
      PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${HPX_OPENSHMEM_INCLUDE_DIRS}"
                 INTERFACE_LINK_LIBRARIES "${HPX_OPENSHMEM_LIBRARIES}"
    )

    hpx_info("OpenSHMEM libraries: ${HPX_OPENSHMEM_LIBRARIES}")
    hpx_info("OpenSHMEM include dirs: ${HPX_OPENSHMEM_INCLUDE_DIRS}")
    hpx_info("OpenSHMEM UCX libraries: ${HPX_OPENSHMEM_UCX_LIBRARIES}")
  endif()
endmacro()
