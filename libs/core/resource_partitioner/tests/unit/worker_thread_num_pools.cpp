//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::get_worker_thread_num() returns the global index of the worker (the
// offset of its pool plus its index in the pool), also on pools that don't
// start at the first worker. The pool "default" gets one PU (offset 0), the
// pool "custom" the next two (offset 1).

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
#include <vector>

namespace ex = hpx::execution::experimental;

// the global indices of all workers seen, they must all differ
std::set<std::size_t> global_indices;

void check_pool(std::string const& name, std::size_t const expected_offset)
{
    auto& pool = hpx::resource::get_thread_pool(name);
    std::size_t const offset = pool.get_thread_offset();
    std::size_t const num_threads = pool.get_os_thread_count();
    HPX_TEST_EQ(offset, expected_offset);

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
    check_pool("default", 0);
    check_pool("custom", 1);
    HPX_TEST_EQ(global_indices.size(), std::size_t(3));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.os_threads=3"};
    init_args.rp_callback = [](hpx::resource::partitioner& rp,
                                hpx::program_options::variables_map const&) {
        rp.create_thread_pool(
            "custom", hpx::resource::scheduling_policy::local_priority_fifo);

        // the first PU stays with the default pool, the next two go to the
        // custom pool
        std::size_t num_pus = 0;
        for (auto const& d : rp.numa_domains())
        {
            for (auto const& c : d.cores())
            {
                for (auto const& p : c.pus())
                {
                    if (num_pus == 1 || num_pus == 2)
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
