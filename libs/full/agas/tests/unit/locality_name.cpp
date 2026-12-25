//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This test checks the explicit names of localities (hpx.locality_name, see
// hpx::find_locality). The console is started with a name, and launches this
// executable again as worker localities connecting to it, most of them with
// a name as well:
//
// - a locality is found by its name, and knows its name itself,
// - a locality whose name is taken doesn't start,
// - the name is free again once its locality has disconnected, or is found
//   lost, and a new locality can take it,
// - a locality without a name keeps the name of its host.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/process.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/agas.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace process = hpx::components::process;

// The environment variable that makes this executable run as a worker
constexpr char const* worker_variable = "HPX_LOCALITY_NAME_TEST_WORKER";

// How long the steps of the test may take before they are considered hung
constexpr std::chrono::seconds step_timeout(60);

///////////////////////////////////////////////////////////////////////////////
// Worker side: asked for its name, and to leave

std::atomic<bool> leave_now(false);

std::string worker_name()
{
    return hpx::get_locality_name();
}
HPX_PLAIN_ACTION(worker_name, worker_name_action)

void leave()
{
    leave_now.store(true, std::memory_order_release);
}
HPX_PLAIN_ACTION(leave, leave_action)

// Runs until it is asked to leave, then disconnects in order. A worker that
// is killed never gets there.
int worker_main(int, char**)
{
    while (!leave_now.load(std::memory_order_acquire))
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return hpx::disconnect();
}

///////////////////////////////////////////////////////////////////////////////
// Console side

// Launches this executable as a worker locality, with the given name if it
// isn't empty. Returns the process and the id of the new locality, or an
// empty process and id if it didn't start.
std::pair<process::child, hpx::id_type> launch_worker(
    std::string const& name, std::uint64_t spawn_id)
{
    // (HPX_LOCALITY_NAME of the test's environment is cleared, see below: a
    // worker without a name must not get one from there)
    std::vector<std::string> args = {"--hpx:threads=2"};
    if (!name.empty())
    {
        args.push_back("--hpx:ini=hpx.locality_name=" + name);
    }

    // Waits for the locality to connect. A locality that is refused (its
    // name is taken) ends before it has connected: the launch fails with
    // network_error then, instead of waiting for it forever.
    try
    {
        process::child worker = process::launch_connecting_locality(
            hpx::util::get_executable_filename(), args,
            {std::string(worker_variable) + "=1", "HPX_LOCALITY_NAME="},
            spawn_id);

        hpx::id_type new_locality = worker.locality(hpx::launch::sync);
        return std::make_pair(std::move(worker), std::move(new_locality));
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_EQ(e.get_error(), hpx::error::network_error);
    }
    return std::make_pair(process::child(), hpx::invalid_id);
}

// The locality with the given name, hpx::invalid_id if there is none. Doesn't
// throw, so that a failing check doesn't end the test while workers run.
hpx::id_type found(std::string const& name)
{
    hpx::error_code ec(hpx::throwmode::lightweight);
    return hpx::find_locality(name, ec);
}

// Sends away a worker that has connected (also one that shouldn't have), so
// that the test ends instead of waiting for it
void dismiss(process::child& worker, hpx::id_type const& id)
{
    if (id)
    {
        hpx::post(leave_action(), id);
        worker.wait();
    }
}

// Whether the given name is free, waits for that for a while
bool becomes_free(std::string const& name)
{
    auto const deadline = std::chrono::steady_clock::now() + step_timeout;
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (!found(name))
        {
            return true;
        }
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

bool fails_with_bad_parameter(std::string const& name)
{
    try
    {
        hpx::find_locality(name);
    }
    catch (hpx::exception const& e)
    {
        return e.get_error() == hpx::error::bad_parameter;
    }
    return false;
}

// The console was started with a name
void test_console()
{
    hpx::id_type const here = hpx::find_here();

    HPX_TEST_EQ(hpx::get_locality_name(), std::string("driver"));
    HPX_TEST_EQ(found("driver"), here);
    HPX_TEST_EQ(hpx::get_locality_name(here).get(), std::string("driver"));
    HPX_TEST_EQ(hpx::agas::get_locality_name(hpx::launch::sync, here),
        std::string("driver"));

    // the console is found under its usual name as well
    HPX_TEST_EQ(found("console"), here);

    // no locality has these names
    HPX_TEST(fails_with_bad_parameter("nobody"));
    HPX_TEST(fails_with_bad_parameter(""));

    hpx::error_code ec(hpx::throwmode::lightweight);
    HPX_TEST(!hpx::find_locality("nobody", ec));
    HPX_TEST(ec);
}

// A named worker is found by its name, and a second one with the same name
// doesn't start; neither does one named like the console. Returns the worker.
std::pair<process::child, hpx::id_type> test_named_worker()
{
    auto [worker, id] = launch_worker("worker", 1);
    HPX_TEST(id);
    if (!id)
    {
        return std::make_pair(std::move(worker), id);
    }

    HPX_TEST_EQ(found("worker"), id);
    HPX_TEST_EQ(worker_name_action()(id), std::string("worker"));
    HPX_TEST_EQ(hpx::get_locality_name(id).get(), std::string("worker"));
    HPX_TEST_EQ(hpx::agas::get_locality_name(hpx::launch::sync, id),
        std::string("worker"));

    // the name is taken
    auto [duplicate, duplicate_id] = launch_worker("worker", 2);
    HPX_TEST(!duplicate_id);
    dismiss(duplicate, duplicate_id);
    HPX_TEST_EQ(found("worker"), id);

    // so are the names of the console
    auto [console, console_id] = launch_worker("console", 3);
    HPX_TEST(!console_id);
    dismiss(console, console_id);
    auto [driver, driver_id] = launch_worker("driver", 4);
    HPX_TEST(!driver_id);
    dismiss(driver, driver_id);
    HPX_TEST_EQ(found("driver"), hpx::find_here());

    return std::make_pair(std::move(worker), id);
}

// The worker leaves in order: its name is free again, a new worker takes it.
// Returns the new worker.
std::pair<process::child, hpx::id_type> test_disconnect(
    process::child& worker, hpx::id_type const& id)
{
    hpx::post(leave_action(), id);
    HPX_TEST(becomes_free("worker"));
    worker.wait();

    auto [replacement, replacement_id] = launch_worker("worker", 5);
    HPX_TEST(replacement_id);
    HPX_TEST(replacement_id != id);
    if (replacement_id)
    {
        HPX_TEST_EQ(found("worker"), replacement_id);
    }
    return std::make_pair(std::move(replacement), replacement_id);
}

// The worker is found lost (as a fence would do): its name is free again,
// even though it still runs. It doesn't get its name back.
void test_lost(process::child& worker, hpx::id_type const& id)
{
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
    hpx::parcelset::detail::locality_lost(
        hpx::naming::get_locality_id_from_id(id));
    HPX_TEST(becomes_free("worker"));

    // a new worker takes the name
    auto [replacement, replacement_id] = launch_worker("worker", 6);
    HPX_TEST(replacement_id);
    if (replacement_id)
    {
        HPX_TEST_EQ(found("worker"), replacement_id);
    }
    dismiss(replacement, replacement_id);

    worker.terminate(hpx::launch::sync);
    HPX_TEST_EQ(hpx::force_disconnect(id), 0);
#else
    dismiss(worker, id);
#endif
}

// A worker without a name keeps the name of its host, followed by its id
void test_unnamed_worker()
{
    auto [worker, id] = launch_worker("", 7);
    HPX_TEST(id);
    if (!id)
    {
        return;
    }

    std::string const suffix =
        "#" + std::to_string(hpx::naming::get_locality_id_from_id(id));
    std::string const name = hpx::get_locality_name(id).get();
    HPX_TEST(name.size() > suffix.size() &&
        name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0);
    HPX_TEST_EQ(worker_name_action()(id), name);

    // it has no explicit name
    HPX_TEST(hpx::agas::get_locality_name(hpx::launch::sync, id).empty());

    dismiss(worker, id);
}

int test_main(int, char**)
{
    // calls to a lost locality report an error instead of hanging
    hpx::get_config().tolerate_node_faults(true);

    test_console();

    auto [worker, id] = test_named_worker();
    if (id)
    {
        auto [replacement, replacement_id] = test_disconnect(worker, id);
        if (replacement_id)
        {
            test_lost(replacement, replacement_id);
        }
    }

    test_unnamed_worker();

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

    init_args.cfg = {
        "hpx.expect_connecting_localities!=1", "hpx.locality_name!=driver"};
    HPX_TEST_EQ_MSG(hpx::init(&test_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
#endif
