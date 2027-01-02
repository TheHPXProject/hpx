//  Copyright (c) 2026 Arpit Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The runtime detaches the global barrier while it shuts down. A thread that
// uses the barrier at the same time, or later, must get an error (#9008).

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <string>
#include <vector>

// Returns false once the global barrier is detached.
bool synchronize()
{
    try
    {
        hpx::distributed::barrier::synchronize();
        return true;
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_EQ(e.get_error(), hpx::error::invalid_status);
    }
    return false;
}

void test_detach_while_synchronizing()
{
    std::size_t const num_tasks = 2 * hpx::get_num_worker_threads();
    std::atomic<std::size_t> started(0);

    std::vector<hpx::future<void>> tasks;
    tasks.reserve(num_tasks);
    for (std::size_t i = 0; i != num_tasks; ++i)
    {
        tasks.push_back(hpx::async([&] {
            HPX_TEST(synchronize());
            ++started;
            while (synchronize())
            {
                hpx::this_thread::yield();
            }
        }));
    }

    // the tasks are in their loops once all of them got here
    hpx::util::yield_while([&] { return started != num_tasks; });

    hpx::distributed::barrier::get_global_barrier().detach();

    hpx::wait_all(tasks);
    for (hpx::future<void>& f : tasks)
    {
        HPX_TEST(!f.has_exception());
    }
}

void test_synchronize_after_detach()
{
    HPX_TEST(!synchronize());

    hpx::future<void> f = hpx::distributed::barrier::get_global_barrier().wait(
        hpx::launch::async);
    HPX_TEST(f.has_exception());

    // the runtime detaches the barrier once more
    hpx::distributed::barrier::get_global_barrier().detach();
    HPX_TEST(!synchronize());
}

int hpx_main()
{
    test_detach_while_synchronizing();
    test_synchronize_after_detach();

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    hpx::init_params init_args;
    init_args.cfg = {"hpx.os_threads=4"};

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
#endif
