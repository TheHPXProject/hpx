//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Localities on the same node run on different cores. Once a locality has left
// or was lost, one that connects later runs on its cores, not on those that
// others still use. Launches itself as connecting localities.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/process.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading.hpp>
#include <hpx/modules/topology.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace process = hpx::components::process;

// The environment variable that makes this executable run as a worker
constexpr char const* worker_variable = "HPX_RELEASED_CORES_TEST_WORKER";

// Whether the calling thread is bound to one processing unit. Not all systems
// can tell, and the tests may run without binding threads.
bool is_bound()
{
    return hpx::threads::count(
               hpx::threads::get_topology().get_cpubind_mask()) == 1;
}

// The processing unit that the only worker thread of a locality is bound to
std::size_t used_pu()
{
    return hpx::threads::find_first(
        hpx::threads::get_topology().get_cpubind_mask());
}
HPX_PLAIN_ACTION(used_pu, used_pu_action)

std::atomic<bool> leave_now(false);

void leave()
{
    leave_now.store(true, std::memory_order_release);
}
HPX_PLAIN_ACTION(leave, leave_action)

// Runs until it is asked to leave. A worker that is killed never gets there.
int worker_main(int, char**)
{
    while (!leave_now.load(std::memory_order_acquire))
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return hpx::disconnect();
}

struct worker
{
    process::child child;
    hpx::id_type id;
    std::size_t pu = 0;
};

worker launch_worker()
{
    worker w;
    w.child = process::launch_connecting_locality(
        hpx::util::get_executable_filename(), {"--hpx:threads=1"},
        {std::string(worker_variable) + "=1"});
    w.id = w.child.locality(hpx::launch::sync);
    w.pu = used_pu_action()(w.id);
    return w;
}

// Waits until the given locality isn't registered anymore
void wait_until_gone(hpx::id_type const& id)
{
    auto const is_registered = [&] {
        auto const localities = hpx::find_all_localities();
        return std::ranges::find(localities, id) != localities.end();
    };

    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (is_registered() && std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    HPX_TEST(!is_registered());
}

void send_away(worker& w)
{
    hpx::post(leave_action(), w.id);
    HPX_TEST_EQ(w.child.wait_for_exit(hpx::launch::sync), 0);
    wait_until_gone(w.id);
}

int test_main(int, char**)
{
    if (!is_bound())
    {
        std::cout << "The threads aren't bound to cores, skipping the test\n";
        return hpx::finalize();
    }
    std::size_t const here = used_pu();

    worker first = launch_worker();
    worker second = launch_worker();
    HPX_TEST_NEQ(first.pu, here);
    HPX_TEST_NEQ(second.pu, here);
    HPX_TEST_NEQ(second.pu, first.pu);

    // the first one leaves, the next one gets its core
    send_away(first);
    worker third = launch_worker();
    HPX_TEST_EQ(third.pu, first.pu);

#if defined(HPX_HAVE_FORCE_DISCONNECT)
    // the same if a locality is lost
    second.child.terminate(hpx::launch::sync);
    HPX_TEST_EQ(hpx::force_disconnect(second.id), 0);
    wait_until_gone(second.id);
    worker fourth = launch_worker();
    HPX_TEST_EQ(fourth.pu, second.pu);
    send_away(fourth);
#else
    send_away(second);
#endif
    send_away(third);

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    hpx::init_params init_args;

    if (std::getenv(worker_variable) != nullptr)
    {
        // connect to the running test as another locality
        init_args.mode = hpx::runtime_mode::connect;
        init_args.cfg = {"hpx.run_hpx_main!=1"};
        return hpx::init(&worker_main, argc, argv, init_args);
    }

    // one core for the test and two for the workers
    if (hpx::threads::get_topology().get_number_of_cores() < 3)
    {
        std::cout << "This test needs three cores, skipping it\n";
        return hpx::util::report_errors();
    }

    init_args.cfg = {"hpx.expect_connecting_localities!=1"};
    HPX_TEST_EQ_MSG(hpx::init(&test_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
#endif
