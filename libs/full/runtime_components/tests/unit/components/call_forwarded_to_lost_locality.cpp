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
// error of a lost locality. The console has to keep running and shut down
// as usual.
//
// A second object, also on the victim and named by the console, loses its
// last reference after the victim was killed. The console then frees it: it
// sends the victim's runtime support a request to destroy the object, which
// fails as well. Nobody waits for that request, its failure must not end the
// console (it used to end it with an uncaught locality_was_disconnected).
//
// This is done twice, once with node faults not tolerated (the console reports
// the failed sends as unhandled errors, as by default) and once with node
// faults tolerated (the console's parcel write handler takes the error).
// Either way the error has to reach the caller.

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

using get_data_action = test_server::get_data_action;
HPX_REGISTER_ACTION_DECLARATION(get_data_action)
HPX_REGISTER_ACTION(get_data_action)

///////////////////////////////////////////////////////////////////////////////
// Runs on the caller: calls the object a number of times and returns how
// each call ended, "lost" for the error of a lost locality that came from the
// console. The caller has
// never resolved the object, so the calls go to the console, which manages
// the object's id, and the console forwards them. The calls are waited for
// with a timeout, so that a call that never completes makes the test fail
// instead of hang ("not ready").
std::vector<std::string> call_lost_object(
    hpx::id_type const& object, std::uint32_t const victim)
{
    std::vector<hpx::future<int>> calls;
    calls.reserve(num_calls);
    for (int i = 0; i != num_calls; ++i)
    {
        calls.push_back(hpx::async<get_data_action>(object));
    }

    std::vector<std::string> results;
    results.reserve(num_calls);

    auto const deadline = std::chrono::steady_clock::now() + call_timeout;
    for (hpx::future<int>& call : calls)
    {
        if (call.wait_until(deadline) != hpx::future_status::ready)
        {
            results.emplace_back("not ready");
            continue;
        }

        if (!call.has_exception())
        {
            results.push_back("value " + std::to_string(call.get()));
            continue;
        }

        // An error that came from the console can't name the lost locality
        // (see hpx::parcelset::with_lost_locality), neither the victim nor
        // the console. An error made here names the locality it is about:
        // one naming the victim would mean that this locality learned about
        // the loss and abandoned the call (see
        // parcelset::detail::abandon_outstanding_calls), the error of the
        // forwarded parcel didn't arrive then.
        std::exception_ptr const e = call.get_exception_ptr();
        if (hpx::parcelset::is_locality_lost_error(e) &&
            !hpx::parcelset::is_locality_lost_error(e, victim) &&
            !hpx::parcelset::is_locality_lost_error(e,
                hpx::naming::get_locality_id_from_id(
                    hpx::find_root_locality())))
        {
            results.emplace_back("lost");
        }
        else
        {
            results.push_back("error " + hpx::get_error_what(e));
        }
    }
    return results;
}
HPX_PLAIN_ACTION(call_lost_object, call_lost_object_action)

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
    HPX_TEST_EQ(hpx::async<get_data_action>(object).get(), data);

    // the object whose last reference is dropped once the victim is gone
    hpx::id_type dropped =
        hpx::new_<test_server>(hpx::named_target(victim_locality), data).get();
    HPX_TEST_EQ(hpx::async<get_data_action>(dropped).get(), data);

    // Kill the victim and wait until it has exited: terminate() returns once
    // the kill is requested, and until the victim has exited it may still
    // answer.
    hpx::future<int> exited = victim.wait_for_exit();
    victim.terminate(hpx::launch::sync);
    bool const gone =
        exited.wait_for(step_timeout) == hpx::future_status::ready &&
        !exited.has_exception();
    HPX_TEST(gone);

    if (gone)
    {
        // The caller's calls go through this locality, which can't deliver
        // them anymore.
        hpx::future<std::vector<std::string>> results =
            hpx::async<call_lost_object_action>(caller, object,
                hpx::naming::get_locality_id_from_id(victim_locality));
        bool const ready =
            results.wait_for(step_timeout) == hpx::future_status::ready;
        HPX_TEST(ready);
        if (ready)
        {
            std::vector<std::string> const r = results.get();
            HPX_TEST_EQ(r.size(), static_cast<std::size_t>(num_calls));
            for (std::string const& result : r)
            {
                HPX_TEST_EQ_MSG(result, std::string("lost"),
                    "a call forwarded to a lost locality");
            }
        }

        // Drop the last reference to the other object. The console manages
        // its id, so the console frees it once its credits are returned,
        // which garbage_collect makes happen now. Destroying it on the
        // victim fails, and nobody waits for that.
        dropped = hpx::id_type();
        hpx::agas::garbage_collect();

        // Give the failing send the time to complete (the connect to the
        // victim is refused at once), then check that the console and the
        // caller still work.
        hpx::this_thread::sleep_for(std::chrono::seconds(2));
        HPX_TEST(worker_is_running_action()(caller));
    }

    // Remove the victim, so that the shutdown doesn't wait for it.
    HPX_TEST_EQ(hpx::force_disconnect(victim_locality), 0);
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
