//  Copyright (c) 2026 Anna-Lena Roth
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verify that an object can be called after the locality it once lived on is
// gone. Another locality has cached the address of the object there. The object
// migrates back before that locality is removed, so all calls have to reach it.
// A call that is stuck on that locality has to end.
//
// The test runs on the console and launches this executable again as worker
// localities connecting to it: the caller, and those that are removed.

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
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#if !defined(HPX_WINDOWS)
#include <signal.h>
#include <unistd.h>
#endif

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

// How often notify was executed here
std::atomic<std::size_t> num_notifications(0);

// Set while slow_call runs, and to let it finish
std::atomic<bool> slow_call_runs(false);
std::atomic<bool> slow_call_may_end(false);

///////////////////////////////////////////////////////////////////////////////
struct test_server
  : hpx::components::migration_support<
        hpx::components::component_base<test_server>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<test_server>>;

    test_server() = default;

    // Components which are migrated need to be move constructible
    test_server(test_server const&) = delete;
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

    // nobody waits for this one
    void notify() const
    {
        ++num_notifications;
    }
    HPX_DEFINE_COMPONENT_ACTION(test_server, notify, notify_action)

    // These are sent once their argument is ready
    hpx::id_type call_later(hpx::shared_future<void> const&) const
    {
        return hpx::find_here();
    }
    HPX_DEFINE_COMPONENT_ACTION(test_server, call_later, call_later_action)

    void notify_later(hpx::shared_future<void> const&) const
    {
        ++num_notifications;
    }
    HPX_DEFINE_COMPONENT_ACTION(test_server, notify_later, notify_later_action)

    hpx::id_type slow_call() const
    {
        slow_call_runs = true;
        wait_until([] { return slow_call_may_end.load(); });
        slow_call_runs = false;
        return hpx::find_here();
    }
    HPX_DEFINE_COMPONENT_ACTION(test_server, slow_call, slow_call_action)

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

using notify_action = test_server::notify_action;
HPX_REGISTER_ACTION_DECLARATION(notify_action)
HPX_REGISTER_ACTION(notify_action)

using call_later_action = test_server::call_later_action;
HPX_REGISTER_ACTION_DECLARATION(call_later_action)
HPX_REGISTER_ACTION(call_later_action)

using notify_later_action = test_server::notify_later_action;
HPX_REGISTER_ACTION_DECLARATION(notify_later_action)
HPX_REGISTER_ACTION(notify_later_action)

using slow_call_action = test_server::slow_call_action;
HPX_REGISTER_ACTION_DECLARATION(slow_call_action)
HPX_REGISTER_ACTION(slow_call_action)

///////////////////////////////////////////////////////////////////////////////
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

// What failure detection does on the caller when it finds the crashed locality
void report_lost(std::uint32_t const locality_id)
{
    hpx::parcelset::detail::locality_lost(locality_id);
}
HPX_PLAIN_ACTION(report_lost, report_lost_action)

// On the caller: the lost locality has joined again
void report_rejoined(std::uint32_t const locality_id)
{
    hpx::parcelset::detail::locality_rejoined(locality_id, 1);
}
HPX_PLAIN_ACTION(report_rejoined, report_rejoined_action)

// On the caller: updates the cache like the locality that has routed a call,
// returns whether the address is in the cache then
bool update_address(hpx::id_type const& id, hpx::naming::address const& addr)
{
    hpx::agas::update_cache_entry(id.get_gid(), addr);

    hpx::naming::address cached;
    return hpx::agas::resolve_cached(id.get_gid(), cached) &&
        cached.locality_ == addr.locality_;
}
HPX_PLAIN_ACTION(update_address, update_address_action)

void test_departed_locality(hpx::id_type const& caller, bool const disconnect)
{
    auto [leaving, leaving_locality] = launch_worker();
    if (!leaving_locality)
    {
        return;
    }

    hpx::id_type const id = hpx::new_<test_server>(hpx::find_here()).get();

    hpx::components::migrate<test_server>(id, leaving_locality).get();
    hpx::naming::address const old_address =
        hpx::agas::resolve(hpx::launch::sync, id);
    HPX_TEST(call_until_cached_action()(caller, id));

    // Nobody tells the caller that the object leaves again.
    hpx::components::migrate<test_server>(id, hpx::find_here()).get();

    hpx::future<int> exited = leaving.wait_for_exit();
    leaving.terminate(hpx::launch::sync);
    HPX_TEST(exited.wait_for(step_timeout) == hpx::future_status::ready);
    if (disconnect)
    {
        HPX_TEST_EQ(hpx::force_disconnect(leaving_locality), 0);
    }
    else
    {
        report_lost_action()(
            caller, hpx::naming::get_locality_id_from_id(leaving_locality));
    }

    // the caller must not use the old address anymore
    HPX_TEST_EQ(call_object_action()(caller, id), hpx::find_here());
    HPX_TEST(!update_address_action()(caller, id, old_address));
    HPX_TEST_EQ(call_object_action()(caller, id), hpx::find_here());

    if (!disconnect)
    {
        // shutting down would wait for the crashed locality otherwise
        HPX_TEST_EQ(hpx::force_disconnect(leaving_locality), 0);
    }
}

// On the caller: a call that is on its way to the old address
hpx::future<hpx::id_type> pending_call;

void start_slow_call(hpx::id_type const& id)
{
    pending_call = hpx::async(slow_call_action(), id);
}
HPX_PLAIN_ACTION(start_slow_call, start_slow_call_action)

// Returns where the call was executed, or an invalid id if it has failed
hpx::id_type finish_call()
{
    hpx::future<hpx::id_type> f = HPX_MOVE(pending_call);
    if (f.wait_for(step_timeout) != hpx::future_status::ready ||
        f.has_exception())
    {
        return hpx::invalid_id;
    }
    return f.get();
}
HPX_PLAIN_ACTION(finish_call, finish_call_action)

// The old locality has forwarded the call before it is lost, the call isn't
// affected.
void test_forwarded_call(hpx::id_type const& caller, bool const disconnect)
{
    auto [leaving, leaving_locality] = launch_worker();
    if (!leaving_locality)
    {
        return;
    }

    hpx::id_type const id = hpx::new_<test_server>(hpx::find_here()).get();

    hpx::components::migrate<test_server>(id, leaving_locality).get();
    HPX_TEST(call_until_cached_action()(caller, id));
    hpx::components::migrate<test_server>(id, hpx::find_here()).get();

    slow_call_may_end = false;
    start_slow_call_action()(caller, id);
    HPX_TEST(wait_until([] { return slow_call_runs.load(); }));
    hpx::this_thread::sleep_for(std::chrono::seconds(1));

    hpx::future<int> exited = leaving.wait_for_exit();
    leaving.terminate(hpx::launch::sync);
    HPX_TEST(exited.wait_for(step_timeout) == hpx::future_status::ready);
    if (!disconnect)
    {
        report_lost_action()(
            caller, hpx::naming::get_locality_id_from_id(leaving_locality));
    }
    HPX_TEST_EQ(hpx::force_disconnect(leaving_locality), 0);

    // the call would be completed with an error in the meantime
    hpx::this_thread::sleep_for(std::chrono::seconds(1));
    slow_call_may_end = true;
    HPX_TEST_EQ(finish_call_action()(caller), hpx::find_here());
}

#if !defined(HPX_WINDOWS)
// Stops the process this runs in, it still has its connections
void freeze()
{
    ::kill(::getpid(), SIGSTOP);
}
HPX_PLAIN_ACTION(freeze, freeze_action)

void start_call(hpx::id_type const& id)
{
    pending_call = hpx::async(call_action(), id);
}
HPX_PLAIN_ACTION(start_call, start_call_action)

// Returns whether the call has ended, with or without an error
bool wait_for_call()
{
    hpx::future<hpx::id_type> f = HPX_MOVE(pending_call);
    return f.wait_for(step_timeout) == hpx::future_status::ready;
}
HPX_PLAIN_ACTION(wait_for_call, wait_for_call_action)

// The old locality doesn't respond anymore, it never forwards the call.
void test_pending_call(hpx::id_type const& caller, bool const disconnect)
{
    auto [frozen, frozen_locality] = launch_worker();
    if (!frozen_locality)
    {
        return;
    }

    hpx::id_type const id = hpx::new_<test_server>(hpx::find_here()).get();

    hpx::components::migrate<test_server>(id, frozen_locality).get();
    HPX_TEST(call_until_cached_action()(caller, id));
    hpx::components::migrate<test_server>(id, hpx::find_here()).get();

    hpx::post(freeze_action(), frozen_locality);
    hpx::this_thread::sleep_for(std::chrono::seconds(1));
    start_call_action()(caller, id);
    hpx::this_thread::sleep_for(std::chrono::seconds(1));

    // the caller learns where the object lives now, the call is stuck still
    HPX_TEST(update_address_action()(
        caller, id, hpx::agas::resolve(hpx::launch::sync, id)));

    if (disconnect)
    {
        HPX_TEST_EQ(hpx::force_disconnect(frozen_locality), 0);
    }
    else
    {
        report_lost_action()(
            caller, hpx::naming::get_locality_id_from_id(frozen_locality));
    }

    HPX_TEST(wait_for_call_action()(caller));
    HPX_TEST_EQ(call_object_action()(caller, id), hpx::find_here());

    frozen.terminate(hpx::launch::sync);
    if (!disconnect)
    {
        HPX_TEST_EQ(hpx::force_disconnect(frozen_locality), 0);
    }
}
#endif

// Addresses on a locality that has joined again are stored as before.
void test_rejoined_locality(hpx::id_type const& caller)
{
    auto [rejoined, rejoined_locality] = launch_worker();
    if (!rejoined_locality)
    {
        return;
    }

    hpx::id_type const id = hpx::new_<test_server>(hpx::find_here()).get();
    hpx::components::migrate<test_server>(id, rejoined_locality).get();
    hpx::naming::address const address =
        hpx::agas::resolve(hpx::launch::sync, id);

    std::uint32_t const locality_id =
        hpx::naming::get_locality_id_from_id(rejoined_locality);
    report_lost_action()(caller, locality_id);
    HPX_TEST(!update_address_action()(caller, id, address));

    report_rejoined_action()(caller, locality_id);
    HPX_TEST(call_until_cached_action()(caller, id));
    HPX_TEST_EQ(call_object_action()(caller, id), rejoined_locality);
}

// Leaves the others as soon as the action is done
void leave()
{
    hpx::post([] { hpx::disconnect(); });
}
HPX_PLAIN_ACTION(leave, leave_action)

// On the caller: calls all objects, returns how many calls have succeeded
std::size_t call_objects(std::vector<hpx::id_type> const& ids, bool notify)
{
    std::vector<hpx::future<hpx::id_type>> calls;
    for (hpx::id_type const& id : ids)
    {
        calls.push_back(hpx::async(call_action(), id));
        if (notify)
        {
            hpx::post(notify_action(), id);

            // some of the calls are sent while the locality leaves
            if (calls.size() % 10 == 0)
            {
                hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
    }

    std::size_t succeeded = 0;
    for (hpx::future<hpx::id_type>& f : calls)
    {
        if (f.wait_for(step_timeout) == hpx::future_status::ready &&
            !f.has_exception())
        {
            ++succeeded;
        }
    }
    return succeeded;
}
HPX_PLAIN_ACTION(call_objects, call_objects_action)

void migrate_all(
    std::vector<hpx::id_type> const& ids, hpx::id_type const& target)
{
    std::vector<hpx::future<hpx::id_type>> migrated;
    for (hpx::id_type const& id : ids)
    {
        migrated.push_back(hpx::components::migrate<test_server>(id, target));
    }
    for (hpx::future<hpx::id_type>& f : migrated)
    {
        f.get();
    }
}

// A locality gives its objects away and leaves, while they are still called
// using their old addresses. No call may get lost.
void test_leaving_locality(hpx::id_type const& caller)
{
    auto [leaving, leaving_locality] = launch_worker();
    if (!leaving_locality)
    {
        return;
    }

    std::vector<hpx::id_type> ids(200);
    for (hpx::id_type& id : ids)
    {
        id = hpx::new_<test_server>(hpx::find_here()).get();
    }

    migrate_all(ids, leaving_locality);
    HPX_TEST_EQ(call_objects_action()(caller, ids, false), ids.size());
    HPX_TEST(call_until_cached_action()(caller, ids.back()));
    migrate_all(ids, hpx::find_here());
    num_notifications = 0;

    hpx::future<int> exited = leaving.wait_for_exit();
    hpx::future<std::size_t> succeeded =
        hpx::async(call_objects_action(), caller, ids, true);
    hpx::post(leave_action(), leaving_locality);

    HPX_TEST_EQ(succeeded.get(), ids.size());
    HPX_TEST(wait_until([&] { return num_notifications == ids.size(); }));
    HPX_TEST(exited.wait_for(step_timeout) == hpx::future_status::ready);
}

// On the caller: the calls are sent once their argument is ready
void start_delayed_calls(hpx::id_type const& id)
{
    hpx::shared_future<void> const later = hpx::async(
        [] { hpx::this_thread::sleep_for(std::chrono::seconds(1)); });

    pending_call = hpx::async(call_later_action(), id, later);
    hpx::post(notify_later_action(), id, later);
}
HPX_PLAIN_ACTION(start_delayed_calls, start_delayed_calls_action)

// The calls are sent while the locality leaves or after it has left, they must
// not go there anymore.
void test_delayed_calls(hpx::id_type const& caller)
{
    auto [leaving, leaving_locality] = launch_worker();
    if (!leaving_locality)
    {
        return;
    }

    hpx::id_type const id = hpx::new_<test_server>(hpx::find_here()).get();

    hpx::components::migrate<test_server>(id, leaving_locality).get();
    HPX_TEST(call_until_cached_action()(caller, id));
    hpx::components::migrate<test_server>(id, hpx::find_here()).get();
    num_notifications = 0;

    hpx::future<int> exited = leaving.wait_for_exit();
    start_delayed_calls_action()(caller, id);
    hpx::post(leave_action(), leaving_locality);

    HPX_TEST_EQ(finish_call_action()(caller), hpx::find_here());
    HPX_TEST(wait_until([] { return num_notifications == 1; }));
    HPX_TEST(exited.wait_for(step_timeout) == hpx::future_status::ready);
}

// On the caller: the calls wait for their argument
std::atomic<bool> argument_ready(false);

void start_waiting_calls(hpx::id_type const& id)
{
    argument_ready = false;
    hpx::shared_future<void> const argument =
        hpx::async([] { wait_until([] { return argument_ready.load(); }); });

    pending_call = hpx::async(call_later_action(), id, argument);
    hpx::post(notify_later_action(), id, argument);
}
HPX_PLAIN_ACTION(start_waiting_calls, start_waiting_calls_action)

hpx::id_type finish_waiting_calls()
{
    argument_ready = true;
    return finish_call();
}
HPX_PLAIN_ACTION(finish_waiting_calls, finish_waiting_calls_action)

// The locality has left before the argument of the calls is ready, they must
// not be sent there anymore.
void test_waiting_calls(hpx::id_type const& caller)
{
    auto [leaving, leaving_locality] = launch_worker();
    if (!leaving_locality)
    {
        return;
    }

    hpx::id_type const id = hpx::new_<test_server>(hpx::find_here()).get();

    hpx::components::migrate<test_server>(id, leaving_locality).get();
    HPX_TEST(call_until_cached_action()(caller, id));
    start_waiting_calls_action()(caller, id);
    hpx::components::migrate<test_server>(id, hpx::find_here()).get();
    num_notifications = 0;

    hpx::future<int> exited = leaving.wait_for_exit();
    hpx::post(leave_action(), leaving_locality);
    HPX_TEST(exited.wait_for(step_timeout) == hpx::future_status::ready);

    HPX_TEST_EQ(finish_waiting_calls_action()(caller), hpx::find_here());
    HPX_TEST(wait_until([] { return num_notifications == 1; }));
}

// The locality is lost before the argument of the calls is ready. The caller
// that waits for the result gets an error, the other call must arrive.
void test_waiting_calls_lost(hpx::id_type const& caller, bool const disconnect)
{
    auto [lost, lost_locality] = launch_worker();
    if (!lost_locality)
    {
        return;
    }

    hpx::id_type const id = hpx::new_<test_server>(hpx::find_here()).get();

    hpx::components::migrate<test_server>(id, lost_locality).get();
    HPX_TEST(call_until_cached_action()(caller, id));
    start_waiting_calls_action()(caller, id);
    hpx::components::migrate<test_server>(id, hpx::find_here()).get();
    num_notifications = 0;

    hpx::future<int> exited = lost.wait_for_exit();
    lost.terminate(hpx::launch::sync);
    HPX_TEST(exited.wait_for(step_timeout) == hpx::future_status::ready);
    if (disconnect)
    {
        HPX_TEST_EQ(hpx::force_disconnect(lost_locality), 0);
    }
    else
    {
        report_lost_action()(
            caller, hpx::naming::get_locality_id_from_id(lost_locality));
    }

    HPX_TEST_EQ(finish_waiting_calls_action()(caller), hpx::invalid_id);
    HPX_TEST(wait_until([] { return num_notifications == 1; }));

    if (!disconnect)
    {
        HPX_TEST_EQ(hpx::force_disconnect(lost_locality), 0);
    }
}

// Two localities leave at the same time: the calls that have arrived from the
// one that is gone first still count.
void test_count_after_removal()
{
    constexpr std::uint32_t gone = 1000;

    hpx::parcelset::parcelhandler& ph =
        hpx::get_runtime_distributed().get_parcel_handler();
    ph.object_parcel_received(gone);
    ph.remove_from_connection_cache(
        hpx::naming::get_gid_from_locality_id(gone), {});

    HPX_TEST_EQ(
        ph.wait_for_object_parcels({{gone, 1}}, std::chrono::milliseconds(100)),
        std::uint64_t(0));
}

int test_main(int, char**)
{
    test_count_after_removal();

    auto [caller, caller_locality] = launch_worker();
    if (caller_locality)
    {
        test_departed_locality(caller_locality, true);
        test_departed_locality(caller_locality, false);
        test_forwarded_call(caller_locality, true);
        test_forwarded_call(caller_locality, false);
        test_rejoined_locality(caller_locality);
        for (int i = 0; i != 3; ++i)
        {
            test_leaving_locality(caller_locality);
        }
        test_delayed_calls(caller_locality);
        test_waiting_calls(caller_locality);
        test_waiting_calls_lost(caller_locality, true);
        test_waiting_calls_lost(caller_locality, false);
#if !defined(HPX_WINDOWS)
        test_pending_call(caller_locality, true);
        test_pending_call(caller_locality, false);
#endif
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
