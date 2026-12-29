//  Copyright (c) 2026 Anna-Lena Roth
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verify that an object can be called after the locality it once lived on is
// gone. Another locality has cached the address of the object there. The object
// migrates back before that locality is removed, so all calls have to reach it.
//
// The test runs on the console and launches this executable twice more as
// worker localities connecting to it: the caller, and the one that is removed.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/process.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/agas.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstdlib>
#include <string>
#include <unordered_set>
#include <utility>

namespace process = hpx::components::process;

// The environment variable that makes this executable run as a worker.
constexpr char const* worker_variable = "HPX_DEPARTED_LOCALITY_TEST_WORKER";

// How long the steps of the test may take before they are considered hung.
constexpr std::chrono::seconds step_timeout(60);

///////////////////////////////////////////////////////////////////////////////
bool worker_is_running()
{
    return hpx::is_running();
}
HPX_PLAIN_ACTION(worker_is_running, worker_is_running_action)

///////////////////////////////////////////////////////////////////////////////
struct test_server
  : hpx::components::migration_support<
        hpx::components::component_base<test_server>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<test_server>>;

    test_server() = default;

    // Components which are migrated need to be copy and move constructible
    test_server(test_server const& rhs) = default;
    test_server(test_server&&) noexcept {}

    test_server& operator=(test_server const&) = delete;
    test_server& operator=(test_server&&) = delete;

    ~test_server() = default;

    // returns the locality it was executed on
    hpx::id_type call() const
    {
        return hpx::find_here();
    }
    HPX_DEFINE_COMPONENT_ACTION(test_server, call, call_action)

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

using server_type = hpx::components::component<test_server>;
HPX_REGISTER_COMPONENT(server_type, test_server)

using call_action = test_server::call_action;
HPX_REGISTER_ACTION_DECLARATION(call_action)
HPX_REGISTER_ACTION(call_action)

///////////////////////////////////////////////////////////////////////////////
template <typename F>
bool wait_until(F&& f)
{
    auto const deadline = std::chrono::steady_clock::now() + step_timeout;
    while (!f())
    {
        if (std::chrono::steady_clock::now() >= deadline)
        {
            return false;
        }
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return true;
}

// On the caller: calls the object until its address is in the cache, returns
// whether that happened
bool call_until_cached(hpx::id_type const& id)
{
    return wait_until([&] {
        call_action()(id);

        // the locality that has routed the call updates the cache
        hpx::naming::address addr;
        return hpx::agas::resolve_cached(id.get_gid(), addr);
    });
}
HPX_PLAIN_ACTION(call_until_cached, call_until_cached_action)

// On the caller: returns where the object was called, or an invalid id if the
// call has failed or doesn't return
hpx::id_type call_object(hpx::id_type const& id)
{
    hpx::future<hpx::id_type> f = hpx::async(call_action(), id);
    if (f.wait_for(step_timeout) != hpx::future_status::ready ||
        f.has_exception())
    {
        return hpx::invalid_id;
    }
    return f.get();
}
HPX_PLAIN_ACTION(call_object, call_object_action)

///////////////////////////////////////////////////////////////////////////////
// Launches this executable as a worker locality, returns the process and the
// id of the new locality.
std::pair<process::child, hpx::id_type> launch_worker()
{
    std::unordered_set<hpx::id_type> before;
    for (hpx::id_type const& id : hpx::find_all_localities())
    {
        before.insert(id);
    }

    process::child worker = process::launch_connecting_locality(
        hpx::util::get_executable_filename(), {"--hpx:threads=2"},
        {std::string(worker_variable) + "=1"}, 1);
    worker.wait();
    HPX_TEST(worker);

    hpx::id_type new_locality;
    for (hpx::id_type const& id : hpx::find_all_localities())
    {
        if (!before.contains(id))
        {
            new_locality = id;
            break;
        }
    }
    HPX_TEST(new_locality);

    // the startup latch is released before the runtime runs
    HPX_TEST(new_locality &&
        wait_until([&] { return worker_is_running_action()(new_locality); }));

    return std::make_pair(std::move(worker), new_locality);
}

int test_main(int, char**)
{
    auto [caller, caller_locality] = launch_worker();
    auto [leaving, leaving_locality] = launch_worker();
    if (caller_locality && leaving_locality)
    {
        hpx::id_type const id = hpx::new_<test_server>(hpx::find_here()).get();

        hpx::components::migrate<test_server>(id, leaving_locality).get();
        HPX_TEST(call_until_cached_action()(caller_locality, id));

        // Nobody tells the caller that the object leaves again.
        hpx::components::migrate<test_server>(id, hpx::find_here()).get();

        hpx::future<int> exited = leaving.wait_for_exit();
        leaving.terminate(hpx::launch::sync);
        HPX_TEST(exited.wait_for(step_timeout) == hpx::future_status::ready);
        HPX_TEST_EQ(hpx::force_disconnect(leaving_locality), 0);

        HPX_TEST_EQ(
            call_object_action()(caller_locality, id), hpx::find_here());
        HPX_TEST_EQ(
            call_object_action()(caller_locality, id), hpx::find_here());
    }
    return hpx::finalize();
}

// A worker locality keeps running until it is killed or the console shuts
// down.
int worker_main(int, char**)
{
    return 0;
}

int main(int argc, char* argv[])
{
    hpx::init_params init_args;

    if (std::getenv(worker_variable) != nullptr)
    {
        // connect to the running test as another locality
        init_args.mode = hpx::runtime_mode::connect;
        return hpx::init(&worker_main, argc, argv, init_args);
    }

    init_args.cfg = {"hpx.expect_connecting_localities!=1"};
    HPX_TEST_EQ_MSG(hpx::init(&test_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
#endif
