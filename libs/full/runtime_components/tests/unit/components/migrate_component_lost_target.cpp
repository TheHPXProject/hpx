//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This test checks that an object stays usable where it was if the locality it
// is migrated to is lost after it has created the new instance, but before it
// has reported that to the locality the object is migrated from. The id of the
// object must still be bound to the old instance then: the id is rebound to
// the new instance only once the migration is committed, after the target
// locality has reported the new instance.
//
// The test runs on a single locality (the console, which creates the object,
// manages its id, and migrates it) and launches this executable a second time
// as a worker locality connecting to it. The object is migrated to the worker,
// which blocks after it has created the new instance (in on_migrated). The
// worker is killed and force-disconnected then. The migration has to fail, the
// id has to resolve to the console, and the object has to answer from there.
//
// Before that, the test checks that a new instance which is never bound to
// the id is destroyed: the worker fails after it has created it (on_migrated
// throws), the migration is not committed then.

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
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

namespace process = hpx::components::process;

// The environment variable that makes this executable run as the worker.
constexpr char const* worker_variable = "HPX_MIGRATION_TEST_WORKER";

// How long the steps of the test may take before they are considered hung.
constexpr std::chrono::seconds step_timeout(60);

///////////////////////////////////////////////////////////////////////////////
// The atomics below are flags and counters which publish no other data: the
// test polls them (or reads them after the corresponding call returned), so
// relaxed memory order is sufficient.

// Set on the worker to make the new instance of a migrated object block once
// it has been created, and set by that instance once it blocks.
std::atomic<bool> block_on_migrated(false);
std::atomic<bool> blocked_on_migrated(false);

void set_block_on_migrated()
{
    block_on_migrated.store(true, std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(set_block_on_migrated, set_block_on_migrated_action)

// Set on the worker to make the new instance of a migrated object fail once it
// has been created.
std::atomic<bool> throw_on_migrated(false);

// The message of the error the new instance fails with.
constexpr char const* failed_migration_message =
    "this locality fails to complete the migration";

void set_throw_on_migrated(bool const value)
{
    throw_on_migrated.store(value, std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(set_throw_on_migrated, set_throw_on_migrated_action)

bool is_blocked_on_migrated()
{
    return blocked_on_migrated.load(std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(is_blocked_on_migrated, is_blocked_on_migrated_action)

bool worker_is_running()
{
    return hpx::is_running();
}
HPX_PLAIN_ACTION(worker_is_running, worker_is_running_action)

// The number of test_server instances destroyed on this locality (the
// temporaries used while migrating an object are not counted).
std::atomic<int> destroyed_instances(0);

int get_destroyed_instances()
{
    return destroyed_instances.load(std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(get_destroyed_instances, get_destroyed_instances_action)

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
      , counted_(true)
    {
    }

    test_server(test_server const&) = delete;
    test_server& operator=(test_server const&) = delete;

    test_server(test_server&& rhs) noexcept
      : base_type(static_cast<base_type&&>(rhs))
      , data_(rhs.data_)
      , counted_(true)
    {
    }

    test_server& operator=(test_server&&) = delete;

    ~test_server()
    {
        if (counted_)
        {
            destroyed_instances.fetch_add(1, std::memory_order_relaxed);
        }
    }

    // This is invoked once the new instance of a migrated object has been
    // created, before the locality the object is migrated from learns about
    // it. Block here until this locality is killed. This is an OS-level sleep
    // as AGAS holds a lock while this is invoked.
    //
    // For the same reason the failure is a plain exception: creating an
    // hpx::exception collects information about the current thread, which
    // may suspend it. Builds verifying locks (HPX_WITH_VERIFY_LOCKS) terminate
    // the locality if a thread holding a lock is suspended.
    void on_migrated()
    {
        if (throw_on_migrated.load(std::memory_order_relaxed))
        {
            throw std::runtime_error(failed_migration_message);
        }

        if (block_on_migrated.load(std::memory_order_relaxed))
        {
            blocked_on_migrated.store(true, std::memory_order_relaxed);
            while (true)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
    }

    [[nodiscard]] std::uint32_t call() const
    {
        return hpx::get_locality_id();
    }

    [[nodiscard]] int get_data() const
    {
        return data_;
    }

    HPX_DEFINE_COMPONENT_ACTION(test_server, call, call_action)
    HPX_DEFINE_COMPONENT_ACTION(test_server, get_data, get_data_action)

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        // clang-format off
        ar & data_;
        // clang-format on
    }

private:
    int data_ = 0;

    // whether this is an instance of the component, not a temporary
    bool counted_ = false;
};

using server_type = hpx::components::component<test_server>;
HPX_REGISTER_COMPONENT(server_type, test_server)

using call_action = test_server::call_action;
HPX_REGISTER_ACTION_DECLARATION(call_action)
HPX_REGISTER_ACTION(call_action)

using get_data_action = test_server::get_data_action;
HPX_REGISTER_ACTION_DECLARATION(get_data_action)
HPX_REGISTER_ACTION(get_data_action)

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
    auto const deadline = std::chrono::steady_clock::now() + step_timeout;
    while (new_locality && !worker_is_running_action()(new_locality) &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    return std::make_pair(std::move(worker), new_locality);
}

// The target creates the new instance, but fails afterwards. The migration is
// not committed, the new instance is destroyed. Returns the object, the caller
// keeps it alive (the instances destroyed here are counted).
hpx::id_type test_failed_target(hpx::id_type const& target)
{
    hpx::id_type const here = hpx::find_here();
    std::uint32_t const here_id = hpx::get_locality_id();

    hpx::id_type const object =
        hpx::new_<test_server>(here, 42).get();    // NOLINT

    set_throw_on_migrated_action()(target, true);

    bool caught_exception = false;
    try
    {
        hpx::components::migrate<test_server>(object, target).get();
    }
    catch (std::exception const& e)
    {
        // the error the new instance has failed with
        caught_exception = true;
        HPX_TEST_MSG(std::string(e.what()).find(failed_migration_message) !=
                std::string::npos,
            e.what());
    }
    HPX_TEST(caught_exception);

    set_throw_on_migrated_action()(target, false);

    // the new instance on the target is destroyed (once the migration has
    // ended)
    auto const deadline = std::chrono::steady_clock::now() + step_timeout;
    int destroyed = 0;
    while ((destroyed = get_destroyed_instances_action()(target)) == 0 &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    HPX_TEST_EQ(destroyed, 1);

    // the old instance is still here and answers
    HPX_TEST_EQ(destroyed_instances.load(std::memory_order_relaxed), 0);
    if (destroyed_instances.load(std::memory_order_relaxed) != 0)
    {
        return object;
    }

    hpx::naming::address const addr =
        hpx::agas::resolve(hpx::launch::sync, object);
    HPX_TEST_EQ(hpx::naming::get_locality_id_from_gid(addr.locality_), here_id);
    HPX_TEST_EQ(call_action()(object), here_id);
    HPX_TEST_EQ(get_data_action()(object), 42);

    return object;
}

void test_lost_target(process::child& worker, hpx::id_type const& target)
{
    hpx::id_type const here = hpx::find_here();
    std::uint32_t const here_id = hpx::get_locality_id();

    hpx::id_type const object =
        hpx::new_<test_server>(here, 42).get();    // NOLINT
    HPX_TEST_EQ(call_action()(object), here_id);

    // the new instance blocks on the worker once it is created
    set_block_on_migrated_action()(target);

    hpx::future<hpx::id_type> migrated =
        hpx::components::migrate<test_server>(object, target);

    auto deadline = std::chrono::steady_clock::now() + step_timeout;
    bool blocked = false;
    while (!(blocked = is_blocked_on_migrated_action()(target)) &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    HPX_TEST(blocked);
    if (!blocked)
    {
        return;
    }

    // lose the target locality while it has the new instance
    worker.terminate(hpx::launch::sync);
    HPX_TEST_EQ(hpx::force_disconnect(target), 0);

    // the migration fails
    HPX_TEST(migrated.wait_for(step_timeout) == hpx::future_status::ready);
    if (!migrated.is_ready())
    {
        return;
    }
    HPX_TEST(migrated.has_exception());

    // The old instance was not destroyed. Don't touch it if it was, the calls
    // below would use a deleted instance.
    HPX_TEST_EQ(destroyed_instances.load(std::memory_order_relaxed), 0);
    if (destroyed_instances.load(std::memory_order_relaxed) != 0)
    {
        return;
    }

    // the id is still bound to the old instance
    hpx::naming::address const addr =
        hpx::agas::resolve(hpx::launch::sync, object);
    HPX_TEST_EQ(hpx::naming::get_locality_id_from_gid(addr.locality_), here_id);

    // the object answers from here
    bool answered = false;
    try
    {
        HPX_TEST_EQ(call_action()(object), here_id);
        HPX_TEST_EQ(get_data_action()(object), 42);
        answered = true;
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_MSG(false, e.what());
    }
    HPX_TEST(answered);

    // a further migration works (to the same locality, a no-op)
    HPX_TEST(
        hpx::components::migrate<test_server>(object, here).get() == object);
    HPX_TEST_EQ(call_action()(object), here_id);
}

int test_main(int, char**)
{
    // calls to a lost locality report an error instead of hanging
    hpx::get_config().tolerate_node_faults(true);

    auto [worker, target] = launch_worker();
    if (target)
    {
        [[maybe_unused]] hpx::id_type const object = test_failed_target(target);
        test_lost_target(worker, target);
    }

    return hpx::finalize();
}

// The worker locality keeps running until it is killed.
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
