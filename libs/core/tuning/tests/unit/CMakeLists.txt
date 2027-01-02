# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

set(tests
    chunk_costs
    chunk_table
    fast_idle_runs
    host_fingerprint
    idle_settings
    json
    machine_description
    memory_rates
    microbenchmarks
    shared_rates
    statistics
    tuning_table
)

set(chunk_table_PARAMETERS THREADS_PER_LOCALITY 4)
# the measurement of shared rates on more than one worker
set(shared_rates_PARAMETERS THREADS_PER_LOCALITY 4)
# the mean time of the fast idle runs is checked against the cap, alone: the
# other tests of this module (memory_rates, shared_rates, microbenchmarks) make
# the runs several times as long as the cap while they run at the same time
set(fast_idle_runs_PARAMETERS RUN_SERIAL)

foreach(test ${tests})
  set(sources ${test}.cpp)

  source_group("Source Files" FILES ${sources})

  set(folder_name "Tests/Unit/Modules/Core/Tuning")

  add_hpx_executable(
    ${test}_test INTERNAL_FLAGS
    SOURCES ${sources} ${${test}_FLAGS}
    EXCLUDE_FROM_ALL
    FOLDER ${folder_name}
  )

  add_hpx_unit_test("modules.tuning" ${test} ${${test}_PARAMETERS})
endforeach()
