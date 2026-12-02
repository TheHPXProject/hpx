//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The forwarding of redirected standard streams of a locality that connected
// late and is removed with hpx::force_disconnect: the worker (see
// redirect_force_disconnect_worker.cpp) is launched with
// launch_connecting_locality, its standard output and input redirected to
// those of this locality. It writes a line and then waits to be disconnected
// without reading its input. Once it is force-disconnected, it exits, its
// forwardings end, waiting for its exit returns, and this locality shuts
// down while the read of its standard input still waits (std::cin is a
// stream that never has anything to read).

#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include "redirect_test_helpers.hpp"

#include <chrono>
#include <iostream>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace process = hpx::components::process;
namespace fs = hpx::filesystem;

// invoked on the worker (see redirect_force_disconnect_worker.cpp)
bool worker_is_running()
{
    return hpx::is_running();
}
HPX_PLAIN_ACTION(worker_is_running, worker_is_running_action)

namespace {

    // waits (at most a minute) until the worker's runtime is running: only
    // then can it be disconnected
    bool wait_for_worker_startup(hpx::id_type const& id)
    {
        auto const deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(60);
        do
        {
            hpx::future<bool> running =
                hpx::async<worker_is_running_action>(id);
            if (running.wait_until(deadline) != hpx::future_status::ready)
                return false;
            if (running.get())
                return true;
            hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
        } while (std::chrono::steady_clock::now() < deadline);
        return false;
    }

    // never destroyed: the read of std::cin may still wait in it at exit
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
    redirect_test::never_ready_buffer& never_ready =
        *new redirect_test::never_ready_buffer;
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    // a locality that is gone must not end the application
    hpx::get_config().tolerate_node_faults(true);

    fs::path exe = hpx::util::find_prefix();
    exe /= "bin";
    exe /= "redirect_force_disconnect_worker" HPX_EXECUTABLE_EXTENSION;
    if (vm.contains("launch"))
        exe = vm["launch"].as<std::string>();

    // for the rest of the program: the read the forwarding starts waits
    // forever
    std::cin.rdbuf(&never_ready);

    std::unordered_set<hpx::id_type> before;
    for (hpx::id_type const& id : hpx::find_all_localities())
        before.insert(id);

    redirect_test::collecting_buffer output;
    int exit_code = -1;
    double took = 0.0;
    {
        redirect_test::swap_buffer const out(std::cout, &output);

        process::child worker = process::launch_connecting_locality(
            fs::to_string(exe), {"--hpx:threads=1"}, {}, std::nullopt,
            process::redirect_stdout(), process::redirect_stdin());
        worker.wait();
        HPX_TEST(worker);

        // the worker's output arrives while it waits to be disconnected
        HPX_TEST(output.wait_for("worker:started"));

        hpx::id_type worker_locality;
        for (hpx::id_type const& id : hpx::find_all_localities())
        {
            if (!before.contains(id))
            {
                worker_locality = id;
                break;
            }
        }
        HPX_TEST(worker_locality);

        bool const running =
            worker_locality && wait_for_worker_startup(worker_locality);
        HPX_TEST(running);

        auto const start = std::chrono::steady_clock::now();
        bool disconnected = false;
        if (running)
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            disconnected = hpx::force_disconnect(worker_locality, ec) == 0;
            if (!disconnected || ec)
            {
                std::cerr << "force_disconnect failed: " << ec.get_message()
                          << std::endl;
            }
            HPX_TEST(disconnected);
            HPX_TEST(!ec);
        }

        // a worker that wasn't disconnected doesn't end by itself
        if (!disconnected)
            worker.terminate(hpx::launch::sync);
        exit_code =
            redirect_test::exit_code_within(worker, std::chrono::seconds(60))
                .value_or(-1);
        took = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - start)
                   .count();
    }

    std::cout << "the worker ended " << took
              << " s after its disconnect; its output:\n"
              << output.text() << std::endl;
    HPX_TEST_EQ(exit_code, 0);
    HPX_TEST_LT(took, 60.0);

    // the read of std::cin still waits, which doesn't hold up the shutdown
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    desc_commandline.add_options()("launch,l", value<std::string>(),
        "the worker executable that will be launched and connect back");

    hpx::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = {"hpx.expect_connecting_localities!=1"};

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
