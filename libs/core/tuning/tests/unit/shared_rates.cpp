//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The rates the first workers of the default pool get together: a small
// measurement runs, its results are well formed, and they survive a line of
// text (a child of hpx_tune and its parent).

#include <hpx/init.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/modules/tuning.hpp>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace tuning = hpx::tuning;

namespace {

    // options it doesn't know are errors, on any machine (checked before
    // the measurement looks at the workers)
    void check_rejected()
    {
        auto const rejected = [](tuning::shared_rate_options o) {
            o.workers = {1};
            try
            {
                tuning::measure_shared_rates(o);
            }
            catch (std::invalid_argument const&)
            {
                return true;
            }
            return false;
        };
        tuning::shared_rate_options bad;
        bad.placements = {"elsewhere"};
        HPX_TEST(rejected(bad));
        bad = {};
        bad.kernels = {"in-place"};
        HPX_TEST(rejected(bad));
        bad = {};
        bad.levels = {2};
        HPX_TEST(rejected(bad));
        bad = {};
        bad.chunks_per_core = 0;
        HPX_TEST(rejected(bad));
        bad.chunks_per_core = 4097;
        HPX_TEST(rejected(bad));
    }
}    // namespace

int hpx_main()
{
    std::size_t const pool =
        hpx::execution::experimental::processing_units_count(
            hpx::execution::parallel_executor());

    // Where the platform doesn't report the bindings of threads (macOS
    // doesn't bind them), the measurement can't tell where a worker is: it
    // throws std::runtime_error, as documented, and so does asking for the
    // worker counts.
    auto const& topo = hpx::threads::create_topology();
    if (hpx::threads::count(topo.get_cpubind_mask()) == 0)
    {
        auto const throws = [](auto&& f) {
            try
            {
                f();
            }
            catch (std::runtime_error const&)
            {
                return true;
            }
            return false;
        };
        HPX_TEST(throws([] { tuning::measure_shared_rates({}); }));
        HPX_TEST(throws([] { tuning::shared_rate_worker_counts(); }));
        check_rejected();
        return hpx::local::finalize();
    }

    // the default worker counts: from one worker to all of them, increasing
    std::vector<std::size_t> const counts = tuning::shared_rate_worker_counts();
    HPX_TEST(!counts.empty());
    HPX_TEST_EQ(counts.front(), std::size_t(1));
    HPX_TEST_EQ(counts.back(), pool);
    HPX_TEST(std::is_sorted(counts.begin(), counts.end()));

    // a small measurement: both placements and kernels, one and all workers
    tuning::shared_rate_options options;
    options.workers = pool == 1 ? std::vector<std::size_t>{1} :
                                  std::vector<std::size_t>{1, pool};
    options.levels = {3};
    options.repeats = 3;
    std::vector<tuning::shared_rate> const rates =
        tuning::measure_shared_rates(options);
    for (tuning::shared_rate const& r : rates)
    {
        HPX_TEST(r.placement == "region" || r.placement == "own");
        HPX_TEST(r.kernel == "copy" || r.kernel == "in_place");
        HPX_TEST(r.workers == 1 || r.workers == pool);
        HPX_TEST(r.cache_domains >= 1 && r.cache_domains <= r.workers);
        HPX_TEST(r.numa_domains >= 1);
        HPX_TEST(r.bytes_per_worker > 0);
        HPX_TEST_EQ(r.rate.count, std::size_t(3));
        HPX_TEST(r.rate.median > 0.0);
        HPX_TEST(r.rate.min <= r.rate.median && r.rate.median <= r.rate.max);

        // the line and back
        std::optional<tuning::shared_rate> const back =
            tuning::shared_rate_from_line(tuning::to_line(r));
        HPX_TEST(back.has_value());
        if (back)
        {
            HPX_TEST(back->kernel == r.kernel && back->level == r.level &&
                back->placement == r.placement && back->workers == r.workers &&
                back->bytes_per_worker == r.bytes_per_worker &&
                back->rate.median == r.rate.median);
        }
    }

    // a machine without a shared cache level measures nothing at it;
    // else 2 placements x 2 kernels x the distinct counts, at that level:
    // the level of the caches of the processing unit pool worker 0 is
    // bound to (which needn't be processing unit 0)
    std::size_t worker0_pu = std::size_t(-1);
    {
        // static: with the default dynamic schedule another worker may steal
        // the index of worker 0, which then runs none
        namespace ex = hpx::execution::experimental;
        ex::suspending_fork_join_executor const exec(
            hpx::threads::thread_priority::default_,
            hpx::threads::thread_stacksize::small_,
            ex::suspending_fork_join_executor::loop_schedule::static_);
        hpx::parallel::execution::bulk_sync_execute(
            exec,
            [&](std::size_t) {
                if (hpx::get_local_worker_thread_num() == 0)
                {
                    worker0_pu =
                        hpx::threads::find_first(topo.get_cpubind_mask());
                }
            },
            pool);
    }
    HPX_TEST(worker0_pu != std::size_t(-1));
    std::vector<tuning::cache_level> worker0_caches;
    for (int level = 1; level <= 5; ++level)
    {
        hpx::threads::cache_info const info =
            topo.get_cache_info(worker0_pu, level);
        if (info.size != 0)
        {
            worker0_caches.push_back(
                {level, info.size, info.line_size, info.cores, info.pus});
        }
    }
    int const shared = tuning::shared_cache_level(worker0_caches).level;
    std::size_t const distinct = pool == 1 ? 1 : 2;
    HPX_TEST_EQ(rates.size(), shared == 0 ? 0 : 4 * distinct);
    for (tuning::shared_rate const& r : rates)
        HPX_TEST_EQ(r.level, shared);

    HPX_TEST(!tuning::shared_rate_from_line("rate 3 1 2").has_value());
    if (!rates.empty())
    {
        HPX_TEST(!tuning::shared_rate_from_line(
            tuning::to_line(rates.front()) + " junk")
                .has_value());
        HPX_TEST(
            tuning::shared_rate_from_line(tuning::to_line(rates.front()) + "  ")
                .has_value());
    }

    check_rejected();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
