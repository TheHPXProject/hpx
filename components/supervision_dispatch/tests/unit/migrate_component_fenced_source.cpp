//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This test checks that the migration of an object ends if the locality the
// object lives on crashes after it has started the migration, while it waits
// for the object to become unpinned, and only failure detection notices that.
// Nobody would end the migration otherwise, and all requests to resolve the
// object's id would wait forever on the locality managing the id.
//
// The test runs on a single locality (the console, which creates the object
// and manages its id) and launches this executable a second time as a worker
// locality connecting to it. Both take part in supervision. The object is
// migrated to the worker, an action that doesn't return is invoked on it there
// (which keeps it pinned), and its migration back to the console is started.
// The worker is killed then, without calling hpx::force_disconnect: failure
// detection on the console has to fence it. The resolution of the object's id
// has to return (with the old location), and the migration has to fail with
// locality_was_disconnected.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/process.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/agas.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace process = hpx::components::process;

// The environment variable that makes this executable run as the worker.
constexpr char const* worker_variable = "HPX_MIGRATION_TEST_WORKER";

// How long the steps of the test may take before they are considered hung.
// Failure detection needs several poll timeouts to fence the worker.
constexpr std::chrono::seconds step_timeout(60);

// Both sides use this timeout, as the worker's heartbeat depends on it.
constexpr std::chrono::milliseconds test_poll_timeout{2000};

///////////////////////////////////////////////////////////////////////////////
// The atomics below are flags and counters which publish no other data: the
// test polls them (or reads them after the corresponding call returned), so
// relaxed memory order is sufficient.

// Set by the action that keeps the object pinned on the worker once it runs.
std::atomic<bool> blocking(false);

bool is_blocking()
{
    return blocking.load(std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(is_blocking, is_blocking_action)

// Returns whether the worker can be joined.
bool worker_is_supervised()
{
    return hpx::is_running() && hpx::supervision::is_initialized();
}
HPX_PLAIN_ACTION(worker_is_supervised, worker_is_supervised_action)

///////////////////////////////////////////////////////////////////////////////
struct test_server
  : hpx::components::migration_support<
        hpx::components::component_base<test_server>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<test_server>>;

    test_server() = default;

    explicit test_server(int const data)
      : data_(data)
    {
    }

    test_server(test_server const&) = delete;
    test_server& operator=(test_server const&) = delete;

    test_server(test_server&& rhs) noexcept
      : base_type(static_cast<base_type&&>(rhs))
      , data_(rhs.data_)
    {
    }

    test_server& operator=(test_server&&) = delete;

    ~test_server() = default;

    // Keeps the object pinned (an action runs on it) until this locality is
    // killed.
    void block() const
    {
        blocking.store(true, std::memory_order_relaxed);
        while (true)
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }

    [[nodiscard]] std::uint32_t call() const
    {
        return hpx::get_locality_id();
    }

    HPX_DEFINE_COMPONENT_ACTION(test_server, block, block_action)
    HPX_DEFINE_COMPONENT_ACTION(test_server, call, call_action)

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        // clang-format off
        ar & data_;
        // clang-format on
    }

private:
    int data_ = 0;
};

using server_type = hpx::components::component<test_server>;
HPX_REGISTER_COMPONENT(server_type, test_server)

using block_action = test_server::block_action;
HPX_REGISTER_ACTION_DECLARATION(block_action)
HPX_REGISTER_ACTION(block_action)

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
        hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return true;
}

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

    // the worker has to take part in supervision before it can be joined
    HPX_TEST(new_locality && wait_until([&] {
        return worker_is_supervised_action()(new_locality);
    }));

    return std::make_pair(std::move(worker), new_locality);
}

void test_fenced_source(hpx::supervision::registry const& handle,
    process::child& worker, hpx::id_type const& source)
{
    hpx::id_type const here = hpx::find_here();
    std::uint32_t const source_id =
        hpx::naming::get_locality_id_from_id(source);

    // failure detection on this locality watches the worker from now on
    auto const peers =
        hpx::supervision::discover_and_join(handle, step_timeout);
    HPX_TEST(std::ranges::find(peers, source,
                 &hpx::supervision::discovered_peer::locality) != peers.end());

    // the console manages the id, the object lives on the worker
    hpx::id_type const object =
        hpx::new_<test_server>(here, 42).get();    // NOLINT
    HPX_TEST(
        hpx::components::migrate<test_server>(object, source).get() == object);
    HPX_TEST_EQ(call_action()(object), source_id);

    // keep the object pinned on the worker
    hpx::future<void> blocked = hpx::async<block_action>(object);
    bool const is_blocked =
        wait_until([&] { return is_blocking_action()(source); });
    HPX_TEST(is_blocked);
    if (!is_blocked)
    {
        return;
    }

    // Start migrating the object back. The worker begins the migration and
    // waits for the object to become unpinned.
    hpx::future<hpx::id_type> migrated =
        hpx::components::migrate<test_server>(object, here);

    // Wait until the migration has begun: the resolution of the id is held
    // back here then.
    auto resolve = [object]() {
        return hpx::agas::resolve(hpx::launch::sync, object);
    };

    hpx::future<hpx::naming::address> resolved;
    auto const deadline = std::chrono::steady_clock::now() + step_timeout;
    bool held_back = false;
    while (std::chrono::steady_clock::now() < deadline)
    {
        resolved = hpx::async(resolve);
        if (resolved.wait_for(std::chrono::milliseconds(200)) ==
            hpx::future_status::timeout)
        {
            held_back = true;
            break;
        }
        resolved.get();
    }
    HPX_TEST(held_back);
    if (!held_back)
    {
        return;
    }

    // Lose the locality while it waits for the object to become unpinned.
    // Only failure detection notices that.
    worker.terminate(hpx::launch::sync);

    // the held back resolution returns, with the old location
    HPX_TEST(resolved.wait_for(step_timeout) == hpx::future_status::ready);
    if (!resolved.is_ready())
    {
        return;
    }

    bool resolved_ok = false;
    try
    {
        hpx::naming::address const addr = resolved.get();
        HPX_TEST_EQ(
            hpx::naming::get_locality_id_from_gid(addr.locality_), source_id);
        resolved_ok = true;
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_MSG(false, e.what());
    }
    HPX_TEST(resolved_ok);

    // the migration fails
    HPX_TEST(migrated.wait_for(step_timeout) == hpx::future_status::ready);
    if (migrated.is_ready())
    {
        hpx::error error = hpx::error::success;
        try
        {
            migrated.get();
        }
        catch (hpx::exception const& e)
        {
            error = e.get_error();
        }
        HPX_TEST_EQ(error, hpx::error::locality_was_disconnected);
    }
}

int test_main(int, char**)
{
    // calls to a lost locality report an error instead of hanging
    hpx::get_config().tolerate_node_faults(true);

    hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(
        test_poll_timeout);
    hpx::supervision::registry const handle =
        hpx::supervision::init(hpx::launch::sync);

    auto [worker, source] = launch_worker();
    if (source)
    {
        test_fenced_source(handle, worker, source);

        // shutting down would wait for the crashed locality otherwise
        HPX_TEST_EQ(hpx::force_disconnect(source), 0);
    }

    hpx::supervision::finalize();
    return hpx::finalize();
}

// The worker locality takes part in supervision until it is killed.
int worker_main(int, char**)
{
    hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(
        test_poll_timeout);
    hpx::supervision::init(hpx::launch::sync);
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
