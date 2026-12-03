//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The chunk area of hpx_tune (--chunk): the minimal run time of a chunk that
// task_size_chunk_size uses for the loops of each executor, one section per
// executor and pool size (hpx.task_size_chunk_size.<executor>.<pool size>)
// and one per executor for the pool sizes not measured. The regions are
// timed in children of the tool (child.hpp), as they need the HPX runtime:
// several per pool size (--chunk-runs), whose median is used. The area runs
// after the idle area.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/tuning.hpp>

#include "area.hpp"

#include <cstddef>

namespace hpx_tune {

    // the chunk area's command line options (--chunk-pool-size,
    // --chunk-rule, --chunk-regions, --chunk-runs)
    hpx::program_options::options_description chunk_options();

    // Time the executors' regions for the pool sizes given on the command
    // line (or half a NUMA domain and the machine's whole domains, one
    // worker per core) and derive the minimal run time of a chunk of each
    // executor by the rule given.
    area_result tune_chunk(area_context const& context);

    // A child of the chunk area (hpx_tune --child=chunk ...): starts the HPX
    // runtime with the HPX options of its command line, times the regions
    // on all its workers and writes them for its parent; with
    // --chunk-verify it reads back each executor's minimal chunk time
    // instead (see verify_chunk).
    int chunk_child_main(int argc, char* argv[]);

    // hpx_tune --check=<file>: for each pool size the file has sections for
    // (or the default pool sizes), a child started with the file reads back
    // each executor's minimal chunk time (get_chunking_costs) and whether
    // task_size_chunk_size chunks a loop by it and by the executor's costs;
    // the check holds if every executor has the value the file gives it.
    verify_result verify_chunk(verify_context const& context);
}    // namespace hpx_tune
