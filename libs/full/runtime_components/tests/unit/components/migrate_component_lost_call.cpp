//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This test checks that calls to an object that can be migrated complete with
// locality_was_disconnected if the locality the object lives on is lost
// before the result arrived. The id of such an object names the locality
// managing the id, not the one the object lives on: the calls have to follow
// the object. This applies to calls colocated with the object as well.
//
// The test runs on a single locality (the console, which creates the objects
// and manages their ids) and launches this executable a second time as a
// worker locality connecting to it. One object is migrated to the worker, and
// two calls that don't return are made there: an action on the object, and an
// action colocated with it. Another object stays on the console, an action
// that waits until it is told to return is invoked on it. The worker is
// killed and force-disconnected then. The calls to the worker have to fail
// with locality_was_disconnected, the call to the object on the console has
// to return its result.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/process.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_colocated.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/components.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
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
#include <memory>
#include <string>
#include <system_error>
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

// The number of calls that don't return which have started on this locality.
std::atomic<int> calls_started(0);

int get_calls_started()
{
    return calls_started.load(std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(get_calls_started, get_calls_started_action)

// Never returns, so the caller waits for a result that never arrives.
int wait_forever()
{
    calls_started.fetch_add(1, std::memory_order_relaxed);
    while (true)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}
HPX_PLAIN_ACTION(wait_forever, wait_forever_action)

// Used as a nested bind expression in a call with a migratable anchor.
struct bound_value
{
    constexpr int operator()() const noexcept
    {
        return 42;
    }
};

int echo_value(int value)
{
    return value;
}
HPX_PLAIN_ACTION(echo_value, echo_value_action)

bool worker_is_running()
{
    return hpx::is_running();
}
HPX_PLAIN_ACTION(worker_is_running, worker_is_running_action)

// Makes the calls to test_server::wait_until_released return.
std::atomic<bool> released(false);

///////////////////////////////////////////////////////////////////////////////
int wait_for_forwarded_release()
{
    calls_started.fetch_add(1, std::memory_order_relaxed);
    while (!released.load(std::memory_order_relaxed))
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    return 47;
}
HPX_PLAIN_ACTION(wait_for_forwarded_release, forwarded_action)

hpx::future<int> hold_colocated()
{
    calls_started.fetch_add(1, std::memory_order_relaxed);
    return hpx::async([] {
        while (!released.load(std::memory_order_relaxed))
            hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
        return 45;
    });
}
HPX_PLAIN_ACTION(hold_colocated, hold_colocated_action)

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

    // Never returns (the object stays pinned).
    [[nodiscard]] int block() const
    {
        return wait_forever();
    }

    // Returns once the test releases it.
    [[nodiscard]] int wait_until_released() const
    {
        calls_started.fetch_add(1, std::memory_order_relaxed);
        while (!released.load(std::memory_order_relaxed))
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return data_;
    }

    [[nodiscard]] int read_for_broadcast() const
    {
        return data_ == 52 ? wait_until_released() : data_;
    }
    HPX_DEFINE_COMPONENT_ACTION(
        test_server, read_for_broadcast, read_for_broadcast_action)
    HPX_DEFINE_COMPONENT_ACTION(test_server, block, block_action)
    HPX_DEFINE_COMPONENT_ACTION(
        test_server, wait_until_released, wait_until_released_action)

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

using read_for_broadcast_action = test_server::read_for_broadcast_action;
HPX_REGISTER_ACTION_DECLARATION(read_for_broadcast_action)
HPX_REGISTER_ACTION(read_for_broadcast_action)
HPX_REGISTER_BROADCAST_ACTION_DECLARATION(read_for_broadcast_action)
HPX_REGISTER_BROADCAST_ACTION(read_for_broadcast_action)

using block_action = test_server::block_action;
HPX_REGISTER_ACTION_DECLARATION(block_action)
HPX_REGISTER_ACTION(block_action)

using wait_until_released_action = test_server::wait_until_released_action;
HPX_REGISTER_ACTION_DECLARATION(wait_until_released_action)
HPX_REGISTER_ACTION(wait_until_released_action)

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

// Returns the error the given call failed with, success if it didn't fail.
hpx::error get_error(hpx::future<int>& f)
{
    try
    {
        f.get();
    }
    catch (hpx::exception const& e)
    {
        return e.get_error();
    }
    return hpx::error::success;
}

void test_lost_calls(process::child& worker, hpx::id_type const& target)
{
    hpx::id_type const here = hpx::find_here();

    // The console manages the ids. One object lives on the worker, the other
    // one here.
    hpx::id_type const remote =
        hpx::new_<test_server>(here, 42).get();    // NOLINT
    HPX_TEST(
        hpx::components::migrate<test_server>(remote, target).get() == remote);

    HPX_TEST_EQ(hpx::detail::async_colocated<echo_value_action>(
                    remote, hpx::bind(bound_value{}))
                    .get(),
        42);

    hpx::id_type const local =
        hpx::new_<test_server>(here, 43).get();    // NOLINT

    // Hold the second result open. The broadcast coordinator must allow
    // its first component to migrate once that component's own call ends.
    auto first = hpx::new_<test_server>(here, 51).get();
    auto second = hpx::new_<test_server>(here, 52).get();
    auto values =
        hpx::lcos::broadcast<read_for_broadcast_action>({first, second});
    HPX_TEST(wait_until([] { return calls_started.load() == 1; }));
    auto move_first = hpx::components::migrate<test_server>(first, target);
    HPX_TEST(move_first.wait_for(step_timeout) == hpx::future_status::ready);
    released.store(true);
    HPX_TEST(move_first.get() == first);
    HPX_TEST(values.get() == std::vector<int>({51, 52}));
    calls_started.store(0);
    released.store(false);

    // The outer action returns a pending future. The anchor must stay
    // pinned until that future is ready.
    auto anchor = hpx::new_<test_server>(here, 45).get();
    auto local_anchor = hpx::get_ptr<test_server>(hpx::launch::sync, anchor);
    auto const initial_pins = local_anchor->pin_count();
    auto colocated_result =
        hpx::async<hold_colocated_action>(hpx::colocated(anchor));
    HPX_TEST(wait_until([] { return calls_started.load() == 1; }));
    auto const status = colocated_result.wait_for(step_timeout);
    HPX_TEST(status == hpx::future_status::ready);
    if (status != hpx::future_status::ready)
        released.store(true);
    auto inner = colocated_result.get();
    HPX_TEST(!inner.is_ready());
    HPX_TEST(local_anchor->pin_count() > initial_pins);
    local_anchor.reset();
    auto migration = hpx::components::migrate<test_server>(anchor, target);
    released.store(true);
    HPX_TEST_EQ(inner.get(), 45);
    HPX_TEST(migration.get() == anchor);
    released.store(false);
    calls_started.store(0);

    // the calls waiting for the worker, and one waiting for this locality
    hpx::future<int> called = hpx::async<block_action>(remote);
    hpx::future<int> colocated =
        hpx::async<wait_forever_action>(hpx::colocated(remote));
    hpx::future<int> called_here =
        hpx::async<wait_until_released_action>(local);

    // all of them arrived, so sending them can't report an error anymore
    HPX_TEST(wait_until([&] {
        return get_calls_started_action()(target) == 2 &&
            calls_started.load(std::memory_order_relaxed) == 1;
    }));

    auto old_address = hpx::agas::resolve(hpx::launch::sync, anchor);
    // Deliver the pin request to the old host, as if its placement lookup
    // completed immediately before the anchor migrated back to the console.
    HPX_TEST(
        hpx::components::migrate<test_server>(anchor, here).get() == anchor);
    hpx::distributed::promise<int> forwarded_reply;
    auto forwarded = forwarded_reply.get_future();
    using forward_action =
        hpx::detail::pinned_colocated_action<forwarded_action>;
    hpx::post<forward_action>(target, anchor, HPX_MOVE(old_address),
        forwarded_action::arguments_type{},
        forwarded_action::continuation_type(forwarded_reply.get_id()));
    HPX_TEST(wait_until([] { return calls_started.load() == 2; }));

    // This anchor's AGAS service is on the worker.
    auto const worker_anchor = hpx::new_<test_server>(target, 46).get();
    HPX_TEST_EQ(hpx::naming::get_locality_id_from_id(worker_anchor),
        hpx::naming::get_locality_id_from_id(target));

    // lose the worker
    worker.terminate(hpx::launch::sync);
    // This promise is independent of outstanding-call abandonment. A failed
    // forwarding send must complete it even before the explicit disconnect.
    hpx::distributed::promise<int> failed_reply;
    auto failed = failed_reply.get_future();
    hpx::detail::pinned_colocated_invocation<forwarded_action>::post(target,
        anchor, {}, {},
        forwarded_action::continuation_type(failed_reply.get_id()));
    HPX_TEST(failed.wait_for(step_timeout) == hpx::future_status::ready);
    if (failed.is_ready())
        HPX_TEST(failed.has_exception());
    HPX_TEST_EQ(hpx::force_disconnect(target), 0);

    auto reply = std::make_shared<hpx::promise<std::error_code>>();
    auto callback = reply->get_future();
    auto refused =
        hpx::async_cb<get_calls_started_action>(hpx::colocated(worker_anchor),
            [reply](std::error_code const& ec, auto const&) {
                reply->set_value(ec);
            });
    HPX_TEST(callback.wait_for(step_timeout) == hpx::future_status::ready);
    if (callback.is_ready())
        HPX_TEST(callback.get() ==
            make_system_error_code(hpx::error::locality_was_disconnected));
    HPX_TEST(refused.wait_for(step_timeout) == hpx::future_status::ready);
    if (refused.is_ready())
        HPX_TEST_EQ(get_error(refused), hpx::error::locality_was_disconnected);

    // the calls to the worker fail
    for (hpx::future<int>* f : {&called, &colocated})
    {
        bool const ready =
            f->wait_for(step_timeout) == hpx::future_status::ready;
        HPX_TEST(ready);
        if (ready)
        {
            HPX_TEST_EQ(get_error(*f), hpx::error::locality_was_disconnected);
        }
    }

    // the call to the object living here is not affected
    HPX_TEST(!called_here.is_ready());
    HPX_TEST(!forwarded.is_ready());
    released.store(true, std::memory_order_relaxed);
    HPX_TEST(forwarded.wait_for(step_timeout) == hpx::future_status::ready);
    if (forwarded.is_ready())
        HPX_TEST_EQ(forwarded.get(), 47);
    HPX_TEST(called_here.wait_for(step_timeout) == hpx::future_status::ready);
    if (called_here.is_ready())
    {
        HPX_TEST_EQ(called_here.get(), 43);
    }
}

int test_main(int, char**)
{
    // calls to a lost locality report an error instead of hanging
    hpx::get_config().tolerate_node_faults(true);

    auto [worker, target] = launch_worker();
    if (target)
    {
        test_lost_calls(worker, target);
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
