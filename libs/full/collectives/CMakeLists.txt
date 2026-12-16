# Copyright (c) 2019-2020 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

if(NOT HPX_WITH_DISTRIBUTED_RUNTIME)
  return()
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

set(collectives_shm_available OFF)
if(UNIX)
  include(CheckSymbolExists)
  include(CheckLibraryExists)
  check_symbol_exists(shm_open "sys/mman.h" HPX_COLLECTIVES_SHM_IN_LIBC)
  if(NOT HPX_COLLECTIVES_SHM_IN_LIBC)
    check_library_exists(rt shm_open "" HPX_COLLECTIVES_SHM_IN_RT)
  endif()
  if(HPX_COLLECTIVES_SHM_IN_LIBC OR HPX_COLLECTIVES_SHM_IN_RT)
    set(collectives_shm_available ON)
  endif()
endif()

hpx_option(
  HPX_COLLECTIVES_WITH_SHARED_MEMORY BOOL
  "Enable POSIX shared memory for direct collectives"
  ${collectives_shm_available}
  CATEGORY "Modules"
  MODULE COLLECTIVES
)

set(collectives_engine_headers
    hpx/collectives/detail/engine/collectives.hpp
    hpx/collectives/detail/engine/engine.hpp
    hpx/collectives/detail/engine/fwd.hpp
    hpx/collectives/detail/engine/mailbox.hpp
    hpx/collectives/detail/engine/message.hpp
    hpx/collectives/detail/engine/op_state.hpp
    hpx/collectives/detail/engine/schedule.hpp
    hpx/collectives/detail/engine/shm_broadcast_ops.hpp
    hpx/collectives/detail/engine/shm_exchange_ops.hpp
    hpx/collectives/detail/engine/shm_gather_ops.hpp
    hpx/collectives/detail/engine/shm_reduce_ops.hpp
    hpx/collectives/detail/engine/shm_scan_ops.hpp
    hpx/collectives/detail/engine/shm_slot.hpp
    hpx/collectives/detail/engine/shm_state.hpp
)

# Default location is $HPX_ROOT/libs/collectives/include
set(collectives_headers
    hpx/collectives.hpp
    hpx/collectives/all_gather.hpp
    hpx/collectives/all_reduce.hpp
    hpx/collectives/all_to_all.hpp
    hpx/collectives/argument_types.hpp
    hpx/collectives/barrier.hpp
    hpx/collectives/broadcast.hpp
    hpx/collectives/broadcast_direct.hpp
    hpx/collectives/channel_communicator.hpp
    hpx/collectives/create_communicator.hpp
    hpx/collectives/detail/channel_communicator.hpp
    hpx/collectives/detail/communicator.hpp
    ${collectives_engine_headers}
    hpx/collectives/detail/flattened_data.hpp
    hpx/collectives/detail/hierarchical_all_to_all_helpers.hpp
    hpx/collectives/detail/hierarchical_helpers.hpp
    hpx/collectives/detail/hierarchical_scan_helpers.hpp
    hpx/collectives/detail/latch.hpp
    hpx/collectives/detail/pairwise_all_to_all_helpers.hpp
    hpx/collectives/exclusive_scan.hpp
    hpx/collectives/fold.hpp
    hpx/collectives/gather.hpp
    hpx/collectives/inclusive_scan.hpp
    hpx/collectives/latch.hpp
    hpx/collectives/macros.hpp
    hpx/collectives/reduce.hpp
    hpx/collectives/reduce_direct.hpp
    hpx/collectives/scatter.hpp
    hpx/collectives/spmd_block.hpp
    hpx/collectives/detail/latch.hpp
)

set(collectives_macros_headers hpx/collectives/macros.hpp)

# Default location is $HPX_ROOT/libs/collectives/include_compatibility
# cmake-format: off
set(collectives_compat_headers
  hpx/lcos/barrier.hpp => hpx/barrier.hpp
  hpx/lcos/broadcast.hpp => hpx/include/lcos.hpp
  hpx/lcos/fold.hpp => hpx/include/lcos.hpp
  hpx/lcos/gather.hpp => hpx/include/lcos.hpp
  hpx/lcos/latch.hpp => hpx/latch.hpp
  hpx/lcos/reduce.hpp => hpx/include/lcos.hpp
  hpx/lcos/spmd_block.hpp => hpx/include/lcos.hpp
)

# cmake-format: on

# Default location is $HPX_ROOT/libs/collectives/src
set(collectives_sources
    all_gather.cpp
    all_reduce.cpp
    all_to_all.cpp
    barrier.cpp
    broadcast.cpp
    channel_communicator.cpp
    create_communicator.cpp
    detail/channel_communicator_server.cpp
    detail/engine/engine.cpp
    detail/engine/registry.cpp
    detail/engine/schedule.cpp
    detail/hierarchical_helpers.cpp
    exclusive_scan.cpp
    gather.cpp
    inclusive_scan.cpp
    latch.cpp
    reduce.cpp
    scatter.cpp
)

set(collectives_shm_libs)
set(HPX_COLLECTIVES_SHM_ENABLED OFF)
if(HPX_COLLECTIVES_WITH_SHARED_MEMORY AND collectives_shm_available)
  set(HPX_COLLECTIVES_SHM_ENABLED ON)
  hpx_add_config_define_namespace(
    DEFINE HPX_COLLECTIVES_HAVE_SHARED_MEMORY NAMESPACE COLLECTIVES
  )
  list(APPEND collectives_sources detail/engine/shm_progress.cpp
       detail/engine/shm_segment_posix.cpp
  )
  if(NOT HPX_COLLECTIVES_SHM_IN_LIBC)
    list(APPEND collectives_shm_libs rt)
  endif()
endif()

include(HPX_AddModule)
add_hpx_module(
  full collectives
  GLOBAL_HEADER_GEN ON
  GLOBAL_HEADER_MODULE_GEN ON
  SOURCES ${collectives_sources}
  HEADERS ${collectives_headers}
  MACRO_HEADERS ${collectives_macros_headers}
  EXCLUDE_FROM_GLOBAL_HEADER "hpx/collectives.hpp"
  ADD_TO_GLOBAL_HEADER
    ${collectives_engine_headers}
    "hpx/collectives/detail/flattened_data.hpp"
    "hpx/collectives/detail/hierarchical_all_to_all_helpers.hpp"
    "hpx/collectives/detail/hierarchical_helpers.hpp"
    "hpx/collectives/detail/hierarchical_scan_helpers.hpp"
    "hpx/collectives/detail/pairwise_all_to_all_helpers.hpp"
  COMPAT_HEADERS ${collectives_compat_headers}
  DEPENDENCIES hpx_core ${collectives_shm_libs}
  MODULE_DEPENDENCIES
    hpx_actions
    hpx_actions_base
    hpx_async_colocated
    hpx_async_distributed
    hpx_components
    hpx_components_base
    hpx_naming_base
    hpx_performance_counters
    hpx_runtime_components
    hpx_runtime_distributed
  CMAKE_SUBDIRS examples tests
)
