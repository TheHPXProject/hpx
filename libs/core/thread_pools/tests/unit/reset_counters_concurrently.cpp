//  Copyright (c) 2026 Janay Bhanushali
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Several threads outside the pool read and reset the same counter while the
// workers change it (#8549). Every executed thread has to be reported exactly
// once. Under ThreadSanitizer this also checks for data races.

#include <hpx/config.hpp>

#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/topology.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

    constexpr std::size_t bursts = 500;
    constexpr std::size_t tasks_per_burst = 64;
    constexpr std::int64_t tasks = bursts * tasks_per_burst;
    constexpr auto all = static_cast<std::size_t>(-1);

    std::int64_t test_resets(bool const per_worker)
    {
        auto& pool = hpx::resource::get_thread_pool("default");
        std::size_t const workers = pool.get_os_thread_count();

        std::atomic<std::int64_t> reported{0};
        std::atomic<bool> stop{false};
        std::atomic<int> readers{0};
        auto const read = [&] {
            for (bool first = true; !stop.load(std::memory_order_relaxed);
                first = false)
            {
                for (std::size_t w = 0; w != (per_worker ? workers : 1); ++w)
                {
                    std::int64_t const n =
                        pool.get_executed_threads(per_worker ? w : all, true);
                    HPX_TEST_LTE(std::int64_t(0), n);
                    reported += n;
                }
                if (first)
                    ++readers;
            }
        };

        pool.get_executed_threads(all, true);
        std::thread reader1(read);
        std::thread reader2(read);
        while (readers != 2)
            std::this_thread::yield();

        for (std::size_t b = 0; b != bursts; ++b)
        {
            std::vector<hpx::future<void>> burst;
            burst.reserve(tasks_per_burst);
            for (std::size_t t = 0; t != tasks_per_burst; ++t)
                burst.push_back(hpx::async([] {}));
            hpx::wait_all(burst);
        }

        stop.store(true, std::memory_order_relaxed);
        reader1.join();
        reader2.join();

        // a worker counts a thread only after its future became ready
        auto const deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        do
        {
            reported += pool.get_executed_threads(all, true);
        } while (
            reported < tasks && std::chrono::steady_clock::now() < deadline);
        return reported;
    }

    int hpx_main()
    {
        for (int i = 0; i != 3; ++i)
            for (bool per_worker : {true, false})
            {
                std::int64_t const n = test_resets(per_worker);
                std::cout << (per_worker ? "per worker " : "all        ") << n
                          << std::endl;
                HPX_TEST_LTE(tasks, n);
                // the runtime may run a few threads of its own
                HPX_TEST_LTE(n, tasks + 16);
            }
        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.os_threads=" +
        std::to_string((std::min) (4u, hpx::threads::hardware_concurrency()))};
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
