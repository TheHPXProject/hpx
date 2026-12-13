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
#include <hpx/modules/tuning.hpp>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace tuning = hpx::tuning;

int hpx_main()
{
    std::size_t const pool =
        hpx::execution::experimental::processing_units_count(
            hpx::execution::parallel_executor());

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
        HPX_TEST(r.level == 3);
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
    // else 2 placements x 2 kernels x the distinct counts
    std::size_t const distinct = pool == 1 ? 1 : 2;
    HPX_TEST(rates.empty() || rates.size() == 4 * distinct);

    HPX_TEST(!tuning::shared_rate_from_line("rate 3 1 2").has_value());

    // an unknown placement is an error
    options.workers = {1};
    options.placements = {"elsewhere"};
    bool thrown = false;
    try
    {
        tuning::measure_shared_rates(options);
    }
    catch (std::invalid_argument const&)
    {
        thrown = true;
    }
    HPX_TEST(thrown || rates.empty());

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
