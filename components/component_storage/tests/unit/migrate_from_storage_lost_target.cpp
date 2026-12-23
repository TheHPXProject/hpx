//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This test checks that an object stored in a component storage survives the
// loss of the locality it is re-created on, if that locality is lost after it
// has created the new instance and reported it, but before the re-creation is
// committed. AGAS refuses to commit a migration to a lost locality. The
// stored data has to be kept then, as the id is still bound to the storage,
// and the migration has to be ended, so that the object can be re-created
// again.
//
// The test runs on a single locality (the console, which creates the object
// and the storage, and manages the object's id) and launches this executable
// a second time as a worker locality connecting to it. The object is moved to
// the storage and re-created from there on the worker. The console holds the
// re-creation back once the worker has reported the new instance (see
// hpx::components::testing::set_migration_commit_hook), kills and
// force-disconnects the worker, and lets the re-creation go on. The
// re-creation has to fail, the data has to be still stored, and a second
// re-creation on the console has to succeed.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/component_storage.hpp>
#include <hpx/include/process.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/agas.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace process = hpx::components::process;

// The environment variable that makes this executable run as the worker.
constexpr char const* worker_variable = "HPX_MIGRATION_TEST_WORKER";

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

void test_lost_before_commit(process::child& worker, hpx::id_type const& target)
{
    hpx::id_type const here = hpx::find_here();
    std::uint32_t const here_id = hpx::get_locality_id();

    hpx::components::component_storage const storage =
        hpx::new_<hpx::components::component_storage>(here);

    hpx::id_type const object =
        hpx::new_<test_server>(here, 42).get();    // NOLINT
    HPX_TEST_EQ(call_action()(object), here_id);

    // move the object into the storage
    HPX_TEST(hpx::components::migrate_to_storage<test_server>(
                 object, storage.get_id())
                 .get() == hpx::invalid_id);
    HPX_TEST_EQ(storage.size(hpx::launch::sync), static_cast<std::size_t>(1));

    // Hold the re-creation back once the worker has reported the new
    // instance, until the worker is lost. The hook owns the state it uses: a
    // copy of it taken by the runtime may still run after this function has
    // returned.
    struct hook_state
    {
        hpx::promise<void> reached_commit;
        hpx::latch worker_lost{1};

        // The first call for the object signals, a later one doesn't wait.
        // The flag publishes no other data, relaxed order is sufficient.
        std::atomic<bool> reached{false};
    };
    auto const state = std::make_shared<hook_state>();
    hpx::future<void> commit_reached = state->reached_commit.get_future();

    hpx::components::testing::set_migration_commit_hook(
        [state, object](hpx::id_type const& id) {
            if (id == object &&
                !state->reached.exchange(true, std::memory_order_relaxed))
            {
                state->reached_commit.set_value();
                state->worker_lost.wait();
            }
        });

    // Let the re-creation go on, on every way out of this function. Remove
    // the hook, later migrations are not held back.
    bool released = false;
    auto release_hook = [&]() {
        if (!released)
        {
            released = true;
            state->worker_lost.count_down(1);
            hpx::components::testing::set_migration_commit_hook({});
        }
    };
    auto const on_exit = hpx::experimental::scope_exit(release_hook);

    hpx::future<hpx::id_type> resurrected =
        hpx::components::migrate_from_storage<test_server>(object, target);

    bool const reached =
        commit_reached.wait_for(step_timeout) == hpx::future_status::ready;
    HPX_TEST(reached);
    if (!reached)
    {
        return;
    }

    // lose the target locality after it has created the new instance
    worker.terminate(hpx::launch::sync);
    HPX_TEST_EQ(hpx::force_disconnect(target), 0);

    // let the re-creation go on
    release_hook();

    // the re-creation fails, AGAS refuses the commit
    HPX_TEST(resurrected.wait_for(step_timeout) == hpx::future_status::ready);
    if (!resurrected.is_ready())
    {
        return;
    }

    hpx::error error = hpx::error::success;
    try
    {
        resurrected.get();
    }
    catch (hpx::exception const& e)
    {
        error = e.get_error();
    }
    HPX_TEST_EQ(error, hpx::error::invalid_status);

    // the data is still stored, the id is still bound to the storage
    HPX_TEST_EQ(storage.size(hpx::launch::sync), static_cast<std::size_t>(1));

    // The migration was ended, a second re-creation (here) doesn't wait for
    // it, and it succeeds.
    hpx::future<hpx::id_type> again =
        hpx::components::migrate_from_storage<test_server>(object, here);
    HPX_TEST(again.wait_for(step_timeout) == hpx::future_status::ready);
    if (!again.is_ready())
    {
        return;
    }

    bool answered = false;
    try
    {
        HPX_TEST(again.get() == object);
        HPX_TEST_EQ(call_action()(object), here_id);
        HPX_TEST_EQ(get_data_action()(object), 42);
        answered = true;
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_MSG(false, e.what());
    }
    HPX_TEST(answered);

    // the data was removed once the object was re-created
    HPX_TEST_EQ(storage.size(hpx::launch::sync), static_cast<std::size_t>(0));
}

int test_main(int, char**)
{
    // calls to a lost locality report an error instead of hanging
    hpx::get_config().tolerate_node_faults(true);

    auto [worker, target] = launch_worker();
    if (target)
    {
        test_lost_before_commit(worker, target);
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
