//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Destroying the last copy of an hpx::id_type gives its credit back to the
// locality managing the id (see agas::decref). If that locality has left, the
// parcel carrying the credit can't be sent, and building the exception that
// reports this suspends the thread (it collects a stack trace on a new stack).
// The thread destroying the id may hold a lock, though, and an HPX thread must
// not suspend while it holds one: with HPX_WITH_VERIFY_LOCKS that terminates
// the program, without it a thread waits for the lock while its owner is
// suspended. So destroying an id must not send anything on its own thread.
//
// The test has a launched worker locality create an object, lets the worker
// leave, and then destroys the last copy of the object's id while holding a
// spinlock. The decref requests aren't collected (see main() below), so the
// request for this id is sent right away, as every request is once a locality
// shuts down.

// The test and the worker are separate executables, as only a locality that
// connected late can leave (see hpx::disconnect).
#define HPX_HAVE_FORCE_NO_CXX_MODULES

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>

namespace process = hpx::components::process;
namespace fs = hpx::filesystem;

// generous, for loaded CI machines
constexpr std::chrono::seconds step_timeout{120};

// Invoked on the worker, which implements them (see
// decref_departed_locality_worker.cpp): creates an object there and returns
// its id.
hpx::id_type make_object()
{
    return hpx::invalid_id;
}
HPX_PLAIN_ACTION(make_object, decref_departed_make_object_action)

// Asks the worker to leave.
void leave() {}
HPX_PLAIN_ACTION(leave, decref_departed_leave_action)

// Returns whether the given locality is still known here.
bool is_known(hpx::id_type const& locality)
{
    for (hpx::id_type const& id : hpx::find_all_localities())
    {
        if (id == locality)
        {
            return true;
        }
    }
    return false;
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    // A failed send is reported to the handler of its parcel instead of being
    // thrown, as in the tests that lose localities on purpose.
    hpx::get_config().tolerate_node_faults(true);

    // find where the HPX core libraries are located
    fs::path base_dir = hpx::util::find_prefix();
    base_dir /= "bin";

    fs::path exe =
        base_dir / "decref_departed_locality_worker" HPX_EXECUTABLE_EXTENSION;
    if (vm.contains("launch"))
    {
        exe = vm["launch"].as<std::string>();
    }

    std::cout << "Launching " << exe << "\n";

    process::child worker = process::launch_connecting_locality(
        fs::to_string(exe), {"--hpx:threads=1"});
    hpx::id_type const worker_locality = worker.locality(hpx::launch::sync);
    HPX_TEST(worker_locality);
    if (!worker_locality)
    {
        worker.terminate(hpx::launch::sync);
        return hpx::finalize();
    }

    // An id of an object on the worker: it got a part of the object's credit
    // when it was sent here, which goes back to the worker once its last copy
    // here is destroyed.
    hpx::id_type object =
        hpx::async<decref_departed_make_object_action>(worker_locality).get();
    HPX_TEST(object);

    // Let the worker leave, and wait until it's gone here as well.
    hpx::post<decref_departed_leave_action>(worker_locality);

    hpx::future<int> exited = worker.wait_for_exit();
    bool const left =
        exited.wait_for(step_timeout) == hpx::future_status::ready;
    HPX_TEST(left);
    if (!left)
    {
        worker.terminate(hpx::launch::sync);
        object = hpx::invalid_id;
        return hpx::finalize();
    }
    HPX_TEST_EQ(exited.get(), 0);

    auto const deadline = std::chrono::steady_clock::now() + step_timeout;
    while (is_known(worker_locality) &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    HPX_TEST(!is_known(worker_locality));

    // Destroy the last copy of the id while holding a lock. Its credit can't
    // be given back anymore. That must neither suspend this thread nor throw.
    {
        hpx::spinlock mtx;
        std::lock_guard<hpx::spinlock> l(mtx);

        object = hpx::invalid_id;
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    // clang-format off
    desc_commandline.add_options()
        ("launch,l", value<std::string>(),
         "the process that will be launched and which connects back");
    // clang-format on

    std::vector<std::string> const cfg = {
        // Send every decref request right away instead of collecting them,
        // as once a locality shuts down.
        "hpx.agas.max_pending_refcnt_requests!=1",

        // Make sure networking will not be disabled.
        "hpx.expect_connecting_localities!=1"};

    hpx::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
