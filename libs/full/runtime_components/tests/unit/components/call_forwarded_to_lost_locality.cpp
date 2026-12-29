//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This test checks that a call completes with an error at its caller if the
// locality the call's object lives on is lost, also if another locality
// forwarded the call's parcel.
//
// The object is created with hpx::named_target: it lives on one locality (the
// victim), while the console manages its id. A locality that doesn't know
// where the object lives sends its calls to the console, which forwards them
// to the victim (AGAS routes the parcels). Once the victim is lost, sending a
// forwarded parcel fails on the console. Only the console knows about that
// failure: the caller sent its parcel to the console successfully. The
// console has to pass the error on to the call's continuation (its LCO on the
// caller), as the caller would do if its own send had failed. It used to
// report the error locally only, and the caller's futures never became ready.
//
// The test runs on the console and launches this executable twice more as
// worker localities connecting to it: the caller and the victim. The victim
// is killed (not disconnected: nobody has told the localities about the loss
// yet, as during the time it takes to detect a failure), and the caller then
// calls the object. All of its calls have to fail within a bound, with the
// error of a lost locality. Some of them are continued with then(): the
// continuations have to run, nothing waits for these calls. The console
// calls the object as well. It knows where the object lives and sends its
// calls there directly: they have to fail in the same way.
//
// A call the caller made before the victim was killed has reached the
// victim, which doesn't return from it. Nothing can tell that the call is
// lost until the victim is removed (hpx::force_disconnect, as failure
// detection does it once it notices the loss): the call has to fail then,
// with the error of a lost locality. Calls made after the removal, by the
// caller and by the console, have to fail as well (the caller may now tell
// the loss on its own). The console has to keep running and shut down as
// usual, termination detection mustn't wait for the lost calls.
//
// A second object, also on the victim and named by the console, loses its
// last references after the victim was killed, first on the caller, then on
// the console. The console then frees it: it sends the victim's runtime
// support a request to destroy the object, which fails as well. Nobody waits
// for that request, its failure must not end the console (it used to end it
// with an uncaught locality_was_disconnected).
//
// Last, a call is sent to a locality its object has migrated away from. That
// locality sends the parcel on through the one that manages the object's id,
// which is lost: this error has to reach the caller, too.
//
// The first part is done twice, once with node faults not tolerated (the
// console reports the failed sends as unhandled errors, as by default) and once
// with node faults tolerated (the console's parcel write handler takes the
// error). Either way the error has to reach the caller.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/process.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/distribution_policies.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace process = hpx::components::process;

// The environment variable that makes this executable run as a worker.
constexpr char const* worker_variable = "HPX_FORWARDED_CALL_TEST_WORKER";

// How long the steps of the test may take before they are considered hung.
constexpr std::chrono::seconds step_timeout(120);

// How long the caller waits for its calls to fail. Sending to a killed
// locality fails as soon as the connection breaks or a new one is refused,
// which takes much less than this.
constexpr std::chrono::seconds call_timeout(30);

// The number of calls the caller makes to the lost object.
constexpr int num_calls = 8;

///////////////////////////////////////////////////////////////////////////////
bool worker_is_running()
{
    return hpx::is_running();
}
HPX_PLAIN_ACTION(worker_is_running, worker_is_running_action)

///////////////////////////////////////////////////////////////////////////////
// An object that supports migration, as hpx::named_target requires.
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

    [[nodiscard]] int get_data() const
    {
        return data_;
    }

    // Doesn't return before the locality is killed (see call_in_flight): it
    // sleeps for step_timeout, longer than the steps of the test from its
    // start to the kill take
    int hold() const;

    HPX_DEFINE_COMPONENT_ACTION(test_server, get_data, get_data_action)
    HPX_DEFINE_COMPONENT_ACTION(test_server, hold, hold_action)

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

using get_data_action = test_server::get_data_action;
HPX_REGISTER_ACTION_DECLARATION(get_data_action)
HPX_REGISTER_ACTION(get_data_action)

using hold_action = test_server::hold_action;
HPX_REGISTER_ACTION_DECLARATION(hold_action)
HPX_REGISTER_ACTION(hold_action)

///////////////////////////////////////////////////////////////////////////////
// On the victim: whether test_server::hold runs, so that the console knows
// the call is in flight before it kills the victim.
std::atomic<bool> holding(false);

int test_server::hold() const
{
    holding.store(true, std::memory_order_relaxed);
    hpx::this_thread::sleep_for(step_timeout);
    return data_;
}

bool is_holding()
{
    return holding.load(std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(is_holding, is_holding_action)

///////////////////////////////////////////////////////////////////////////////
// Runs on the caller: calls the object a number of times and returns how
// each call ended, "lost" for the error of a lost locality that came from the
// console. The caller has
// never resolved the object, so the calls go to the console, which manages
// the object's id, and the console forwards them. The calls are waited for
// with a timeout, so that a call that never completes makes the test fail
// instead of hang ("not ready").
//
// On the console (forwarded is false), the calls aren't forwarded: the
// console sends them to the victim itself, and their errors name the victim.
// Any error of a lost locality is "lost" then.
//
// Every second call is continued with then(): its result is that of the
// continuation, which has to run once the call failed.
std::string call_result(hpx::future<int> call,
    std::chrono::steady_clock::time_point const deadline,
    std::uint32_t const victim, bool const forwarded)
{
    if (call.wait_until(deadline) != hpx::future_status::ready)
    {
        return "not ready";
    }

    if (!call.has_exception())
    {
        return "value " + std::to_string(call.get());
    }

    // An error that came from the console can't name the lost locality
    // (see hpx::parcelset::with_lost_locality), neither the victim nor the
    // console. An error made here names the locality it is about: one
    // naming the victim would mean that this locality learned about the loss
    // and abandoned the call (see
    // parcelset::detail::abandon_outstanding_calls), the error of the
    // forwarded parcel didn't arrive then.
    std::exception_ptr const e = call.get_exception_ptr();
    if (hpx::parcelset::is_locality_lost_error(e) &&
        (!forwarded ||
            (!hpx::parcelset::is_locality_lost_error(e, victim) &&
                !hpx::parcelset::is_locality_lost_error(e,
                    hpx::naming::get_locality_id_from_id(
                        hpx::find_root_locality())))))
    {
        return "lost";
    }
    return "error " + hpx::get_error_what(e);
}

std::vector<std::string> call_lost_object(hpx::id_type const& object,
    std::uint32_t const victim, bool const forwarded)
{
    std::vector<hpx::future<int>> calls;
    calls.reserve(num_calls);
    for (int i = 0; i != num_calls; ++i)
    {
        hpx::future<int> call = hpx::async<get_data_action>(object);
        if (i % 2 != 0)
        {
            call = HPX_MOVE(call).then(
                [](hpx::future<int>&& f) { return f.get(); });
        }
        calls.push_back(HPX_MOVE(call));
    }

    std::vector<std::string> results;
    results.reserve(num_calls);

    auto const deadline = std::chrono::steady_clock::now() + call_timeout;
    for (hpx::future<int>& call : calls)
    {
        results.push_back(
            call_result(HPX_MOVE(call), deadline, victim, forwarded));
    }
    return results;
}
HPX_PLAIN_ACTION(call_lost_object, call_lost_object_action)

///////////////////////////////////////////////////////////////////////////////
// On the caller: a call before the victim is lost
int call_object(hpx::id_type const& object)
{
    return hpx::async<get_data_action>(object).get();
}
HPX_PLAIN_ACTION(call_object, call_object_action)

// On the caller: a reference to an object, held until drop_reference
hpx::id_type held_reference;

void hold_reference(hpx::id_type const& object)
{
    held_reference = object;
}
HPX_PLAIN_ACTION(hold_reference, hold_reference_action)

void drop_reference()
{
    held_reference = hpx::id_type();
}
HPX_PLAIN_ACTION(drop_reference, drop_reference_action)

///////////////////////////////////////////////////////////////////////////////
// On the caller: a call to the object that is in flight when the victim is
// killed (test_server::hold doesn't return). As the calls above, it goes
// through the console, which forwards it.
hpx::future<int> call_in_flight;

void start_call_in_flight(hpx::id_type const& object)
{
    call_in_flight = hpx::async<hold_action>(object);
}
HPX_PLAIN_ACTION(start_call_in_flight, start_call_in_flight_action)

// Returns how the call in flight ended. Once the victim is removed, the
// caller abandons it: the error names the victim then, any error of a lost
// locality is "lost".
std::string end_call_in_flight(std::uint32_t const victim)
{
    // taken out of the global: the future (and the id of its LCO) mustn't
    // outlive the runtime
    return call_result(hpx::future<int>(HPX_MOVE(call_in_flight)),
        std::chrono::steady_clock::now() + call_timeout, victim, false);
}
HPX_PLAIN_ACTION(end_call_in_flight, end_call_in_flight_action)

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

// The caller and the console call the object, which is lost: all calls have
// to fail with the error of a lost locality. forwarded: whether the caller's
// calls have to fail at the console (see call_result).
void test_lost_calls(hpx::id_type const& caller, hpx::id_type const& object,
    std::uint32_t const victim_id, bool const forwarded, char const* when)
{
    // The caller's calls go through this locality, which can't deliver them
    // anymore.
    hpx::future<std::vector<std::string>> results =
        hpx::async<call_lost_object_action>(
            caller, object, victim_id, forwarded);
    bool const ready =
        results.wait_for(step_timeout) == hpx::future_status::ready;
    HPX_TEST_MSG(ready, when);
    if (ready)
    {
        std::vector<std::string> const r = results.get();
        HPX_TEST_EQ(r.size(), static_cast<std::size_t>(num_calls));
        for (std::string const& result : r)
        {
            HPX_TEST_EQ_MSG(result, std::string("lost"),
                std::string("a call of the caller to a lost locality, ") +
                    when);
        }
    }

    // This locality's own calls go to the victim directly.
    for (std::string const& result : call_lost_object(object, victim_id, false))
    {
        HPX_TEST_EQ_MSG(result, std::string("lost"),
            std::string("a call of the console to a lost locality, ") + when);
    }
}

// Creates an object on a new victim locality, kills the victim and makes the
// caller call the object. All calls have to fail with the error of a lost
// locality.
void test_forwarded_calls(hpx::id_type const& caller, int const data)
{
    auto [victim, victim_locality] = launch_worker();
    if (!victim_locality)
    {
        return;
    }

    // The object lives on the victim, its id is managed here (the home of
    // hpx::named_target is the locality making the policy).
    hpx::id_type const object =
        hpx::new_<test_server>(hpx::named_target(victim_locality), data).get();
    hpx::naming::detail::set_dont_store_in_cache(object);
    HPX_TEST_EQ(hpx::async<get_data_action>(object).get(), data);

    // the object whose last reference is dropped once the victim is gone
    hpx::id_type dropped =
        hpx::new_<test_server>(hpx::named_target(victim_locality), data).get();
    HPX_TEST_EQ(hpx::async<get_data_action>(dropped).get(), data);

    // The caller holds a reference to it as well.
    hpx::sync<hold_reference_action>(caller, dropped);

    // The caller has called the object before: its calls go through the
    // console all the same. The address isn't cached for this id, so the
    // caller doesn't learn where the object lives.
    HPX_TEST_EQ(hpx::sync<call_object_action>(caller, object), data);

    // A call from the caller that is in flight at the kill: wait until it
    // runs on the victim.
    hpx::sync<start_call_in_flight_action>(caller, object);
    HPX_TEST(wait_until(
        [&] { return hpx::sync<is_holding_action>(victim_locality); }));

    // Kill the victim and wait until it has exited: terminate() returns once
    // the kill is requested, and until the victim has exited it may still
    // answer.
    hpx::future<int> exited = victim.wait_for_exit();
    victim.terminate(hpx::launch::sync);
    bool const gone =
        exited.wait_for(step_timeout) == hpx::future_status::ready &&
        !exited.has_exception();
    HPX_TEST(gone);

    std::uint32_t const victim_id =
        hpx::naming::get_locality_id_from_id(victim_locality);
    if (gone)
    {
        // nobody knows about the loss yet: the caller's calls fail at the
        // console
        test_lost_calls(caller, object, victim_id, true, "before the removal");

        // Drop the last references to the other object, the caller's first.
        // The console manages its id, so the console frees it once its
        // credits are returned, which garbage_collect makes happen now.
        // Destroying it on the victim fails, and nobody waits for that.
        hpx::sync<drop_reference_action>(caller);
        dropped = hpx::id_type();
        hpx::agas::garbage_collect();

        // Give the failing send the time to complete (the connect to the
        // victim is refused at once), then check that the console and the
        // caller still work.
        hpx::this_thread::sleep_for(std::chrono::seconds(2));
        HPX_TEST(worker_is_running_action()(caller));
    }

    // Remove the victim, as failure detection does once it notices the
    // loss. Now the caller knows that the victim is lost, and abandons the
    // call in flight. Removing the victim also keeps the shutdown from
    // waiting for it.
    HPX_TEST_EQ(hpx::force_disconnect(victim_locality), 0);

    hpx::future<std::string> in_flight =
        hpx::async<end_call_in_flight_action>(caller, victim_id);
    bool const ready =
        in_flight.wait_for(step_timeout) == hpx::future_status::ready;
    HPX_TEST(ready);
    if (ready)
    {
        HPX_TEST_EQ_MSG(in_flight.get(), std::string("lost"),
            "a call in flight to a lost locality");
    }

    // Calls after the removal fail as well. The caller may tell the loss on
    // its own now, any error of a lost locality will do.
    if (gone)
    {
        test_lost_calls(caller, object, victim_id, false, "after the removal");
        HPX_TEST(worker_is_running_action()(caller));
    }
}

// The parcel of a call reaches a locality its object has left. That locality
// sends it on through the one that manages the object's id, which is lost: the
// call has to fail. Only the locality the parcel was sent to knows about it.
void test_migrated_call(hpx::id_type const& previous, int const data)
{
    auto [home, home_locality] = launch_worker();
    if (!home_locality)
    {
        return;
    }

    // The object's id is managed by its home. It moves to the previous
    // locality, then here.
    hpx::id_type const created =
        hpx::new_<test_server>(home_locality, data).get();
    hpx::id_type const object =
        hpx::components::migrate<test_server>(created, previous).get();
    hpx::naming::address const old_address =
        hpx::agas::resolve(hpx::launch::sync, object);
    HPX_TEST_EQ(hpx::naming::get_locality_id_from_gid(old_address.locality_),
        hpx::naming::get_locality_id_from_id(previous));
    hpx::components::migrate<test_server>(object, hpx::find_here()).get();

    // calls the object where it was before
    auto const call_old_address = [&] {
        hpx::distributed::promise<int> p;
        hpx::future<int> f = p.get_future();
        hpx::detail::post_impl<get_data_action>(
            hpx::actions::typed_continuation<int>(p.get_id()), object,
            hpx::naming::address(old_address), hpx::launch::async);
        return f;
    };

    // the parcel is sent on to the object while its home is there
    hpx::future<int> call = call_old_address();
    HPX_TEST(call.wait_for(call_timeout) == hpx::future_status::ready);
    if (call.is_ready())
    {
        HPX_TEST_EQ(call.get(), data);
    }

    hpx::future<int> exited = home.wait_for_exit();
    home.terminate(hpx::launch::sync);
    bool const gone =
        exited.wait_for(step_timeout) == hpx::future_status::ready &&
        !exited.has_exception();
    HPX_TEST(gone);

    if (gone)
    {
        HPX_TEST_EQ(
            call_result(call_old_address(),
                std::chrono::steady_clock::now() + call_timeout,
                hpx::naming::get_locality_id_from_id(home_locality), false),
            std::string("lost"));
        HPX_TEST(worker_is_running_action()(previous));
    }

    HPX_TEST_EQ(hpx::force_disconnect(home_locality), 0);
}

int test_main(int, char**)
{
    auto [caller, caller_locality] = launch_worker();
    if (caller_locality)
    {
        // node faults not tolerated: the console reports the failed sends
        test_forwarded_calls(caller_locality, 42);

        // node faults tolerated: the console's parcel write handler takes
        // the errors of the failed sends
        hpx::get_config().tolerate_node_faults(true);
        test_forwarded_calls(caller_locality, 43);

        // a parcel that is sent on because its object has migrated
        test_migrated_call(caller_locality, 44);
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
