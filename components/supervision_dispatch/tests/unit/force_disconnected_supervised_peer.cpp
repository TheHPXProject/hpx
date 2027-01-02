//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A live worker locality that takes part in supervision is removed with
// hpx::force_disconnect(). Its runtime ends then without hpx::disconnect() or
// hpx::finalize() having run on it, but it still has to reset its supervision
// dispatcher (which runs as a shutdown function of the runtime): the
// dispatcher state lives as long as the process, and a dispatcher left active
// would hand the registry of the ended runtime to the next one in the same
// process, without running background loops for it.
//
// The worker (see failure_detection_lost_results_worker.cpp, whose actions
// this test shares) writes whether its dispatcher is still initialized to a
// file once its hpx::init() returned.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include "failure_detection_lost_results_actions.hpp"

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <system_error>
#include <vector>

namespace process = hpx::components::process;

namespace {

    // generous, for Debug builds on loaded CI machines
    constexpr std::chrono::seconds test_deadline{60};

    // the file the worker writes its result to, see main()
    std::string result_file;

    template <typename F>
    bool wait_until(F&& f)
    {
        auto const deadline = std::chrono::steady_clock::now() + test_deadline;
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

    // Reads what the worker wrote once its hpx::init() returned, the worker
    // process has ended.
    std::string worker_result()
    {
        std::string result;
        std::ifstream in(result_file);
        in >> result;
        return result;
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    hpx::get_config().tolerate_node_faults(true);

    hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(
        test_poll_timeout);
    hpx::supervision::init(hpx::launch::sync);

    process::child worker =
        process::launch_connecting_locality(vm["launch"].as<std::string>(),
            {"--hpx:threads=1", "--result-file=" + result_file}, {}, 1);
    worker.wait();
    HPX_TEST(worker);

    std::vector<hpx::id_type> const remote = hpx::find_remote_localities();
    HPX_TEST_EQ(remote.size(), static_cast<std::size_t>(1));
    if (remote.size() == 1)
    {
        hpx::id_type const& target = remote.front();

        // The worker's dispatcher is active.
        HPX_TEST(wait_until([&] {
            return hpx::async<worker_is_supervised_action>(target).get();
        }));

        // The worker is alive, so its runtime ends because of this.
        hpx::error_code ec(hpx::throwmode::lightweight);
        HPX_TEST_EQ(hpx::force_disconnect(target, ec), 0);
        HPX_TEST(!ec);

        // The worker process ends once its hpx::init() returned and it
        // wrote its result. Its exit code doesn't matter here.
        hpx::future<int> exited = worker.wait_for_exit();
        bool const ended =
            exited.wait_for(test_deadline) == hpx::future_status::ready;
        HPX_TEST(ended);
        if (!ended)
        {
            worker.terminate(hpx::launch::sync);
        }

        // ... and its dispatcher has ended with its runtime.
        HPX_TEST_EQ(worker_result(), std::string("0"));
    }

    hpx::supervision::finalize();
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc("Usage: " HPX_APPLICATION_STRING " [options]");
    desc.add_options()("launch,l", value<std::string>()->required(),
        "the process that will be launched and which connects back");

    hpx::init_params init_args;
    init_args.desc_cmdline = desc;
    init_args.cfg = {"hpx.expect_connecting_localities!=1"};

    // unique, as tests may run at the same time
    result_file = (std::filesystem::temp_directory_path() /
        ("force_disconnected_supervised_peer." +
            std::to_string(std::random_device{}()) + ".result"))
                      .string();

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);

    std::error_code ec;
    std::filesystem::remove(result_file, ec);

    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
