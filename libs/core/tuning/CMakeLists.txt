# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

set(tuning_headers
    hpx/tuning/chunk_costs.hpp
    hpx/tuning/chunk_table.hpp
    hpx/tuning/host_fingerprint.hpp
    hpx/tuning/fast_idle_runs.hpp
    hpx/tuning/idle_settings.hpp
    hpx/tuning/ini_file.hpp
    hpx/tuning/json.hpp
    hpx/tuning/machine_description.hpp
    hpx/tuning/memory_rates.hpp
    hpx/tuning/microbenchmarks.hpp
    hpx/tuning/shared_rates.hpp
    hpx/tuning/statistics.hpp
    hpx/tuning/tuned_setting.hpp
    hpx/tuning/tuning_table.hpp
)

# cmake-format: off
set(tuning_compat_headers)
# cmake-format: on

set(tuning_sources
    chunk_costs.cpp
    chunk_table.cpp
    host_fingerprint.cpp
    fast_idle_runs.cpp
    idle_settings.cpp
    ini_file.cpp
    json.cpp
    machine_description.cpp
    memory_rates.cpp
    microbenchmarks.cpp
    shared_rates.cpp
    statistics.cpp
    tuning_table.cpp
)

include(HPX_AddModule)
add_hpx_module(
  core tuning
  GLOBAL_HEADER_GEN ON
  GLOBAL_HEADER_MODULE_GEN ON
  SOURCES ${tuning_sources}
  HEADERS ${tuning_headers}
  COMPAT_HEADERS ${tuning_compat_headers}
  MODULE_DEPENDENCIES
    hpx_algorithms
    hpx_config
    hpx_config_registry
    hpx_execution
    hpx_execution_base
    hpx_executors
    hpx_format
    hpx_functional
    hpx_futures
    hpx_ini
    hpx_synchronization
    hpx_thread_support
    hpx_threading
    hpx_threading_base
    hpx_topology
    hpx_version
  CMAKE_SUBDIRS examples tests
)
