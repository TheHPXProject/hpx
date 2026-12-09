//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::get_worker_thread_num() returns the global index of the worker (the
// offset of its pool plus its index in the pool), also on pools that don't
// start at the first worker. The pool "default" gets the first PU (offset 0),
// the pool "custom" the other PUs used (offset 1); this needs at least two
// worker threads.

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/thread.hpp>

#include <cstddef>
#include <cstdint>
#include <exception>
#include <set>
#include <string>

namespace ex = hpx::execution::experimental;

// the global indices of all workers seen, they must all differ
std::set<std::size_t> global_indices;

void check_pool(hpx::threads::thread_pool_base& pool)
{
    std::size_t const offset = pool.get_thread_offset();
    std::size_t const num_threads = pool.get_os_thread_count();

    for (std::size_t i = 0; i != num_threads; ++i)
    {
        // a bound task with a thread hint runs on worker i of the pool
        hpx::execution::parallel_executor exec(&pool,
            hpx::threads::thread_priority::bound,
            hpx::threads::thread_stacksize::default_,
            hpx::threads::thread_schedule_hint(static_cast<std::int16_t>(i)));

        std::size_t const global = hpx::async(exec, [&, i] {
            std::size_t const local = hpx::get_local_worker_thread_num();
            std::size_t const global = hpx::get_worker_thread_num();
            HPX_TEST_EQ(local, i);
            HPX_TEST_EQ(global, offset + i);

            // the PU of this worker (get_used_processing_unit takes the
            // index in the pool, get_pu_num the global index)
            auto const own_mask = pool.get_used_processing_unit(i, false);
            std::size_t const pu =
                hpx::resource::get_partitioner().get_pu_num(global);
            HPX_TEST(hpx::threads::test(own_mask, pu));

            // the sequenced_executor of this worker has the same PU
            try
            {
                auto const seq_mask = ex::get_processing_units_mask(
                    hpx::execution::sequenced_executor{});
                HPX_TEST(hpx::threads::equal(seq_mask, own_mask));
            }
            catch (std::exception const& e)
            {
                HPX_TEST_MSG(false, e.what());
            }
            return global;
        }).get();

        HPX_TEST(global_indices.insert(global).second);
    }
}

int hpx_main()
{
    auto& default_pool = hpx::resource::get_thread_pool("default");
    auto& custom_pool = hpx::resource::get_thread_pool("custom");

    HPX_TEST_LTE(std::size_t(1), default_pool.get_os_thread_count());
    HPX_TEST_LTE(std::size_t(1), custom_pool.get_os_thread_count());
    HPX_TEST_EQ(default_pool.get_thread_offset(), std::size_t(0));
    HPX_TEST_LT(std::size_t(0), custom_pool.get_thread_offset());

    check_pool(default_pool);
    check_pool(custom_pool);

    // one distinct global index for each worker of both pools
    HPX_TEST_EQ(global_indices.size(),
        default_pool.get_os_thread_count() + custom_pool.get_os_thread_count());

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    hpx::local::init_params init_args;
    init_args.rp_callback = [](hpx::resource::partitioner& rp,
                                hpx::program_options::variables_map const& vm) {
        rp.create_thread_pool(
            "custom", hpx::resource::scheduling_policy::local_priority_fifo);

        // The number of worker threads: get_number_requested_threads() is
        // the number of cores they need, which is smaller if several of them
        // share a core (e.g. --hpx:threads=2 --hpx:cores=1). Use the number
        // given with --hpx:threads, if any.
        std::size_t num_threads = rp.get_number_requested_threads();
        if (vm.count("hpx:threads") != 0)
        {
            std::string const threads = vm["hpx:threads"].as<std::string>();
            if (!threads.empty() &&
                threads.find_first_not_of("0123456789") == std::string::npos)
            {
                num_threads = std::stoul(threads);
            }
        }

        // the first PU stays with the default pool, the PUs of the other
        // worker threads go to the custom pool
        std::size_t num_pus = 0;
        for (auto const& d : rp.numa_domains())
        {
            for (auto const& c : d.cores())
            {
                for (auto const& p : c.pus())
                {
                    if (num_pus != 0 && num_pus < num_threads)
                    {
                        rp.add_resource(p, "custom");
                    }
                    ++num_pus;
                }
            }
        }
    };

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
