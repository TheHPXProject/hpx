//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Calls that wait for a reply from a locality that crashed have to complete
// once failure detection fences that locality. Nothing else completes them:
// their parcels were sent successfully, and nobody calls
// hpx::force_disconnect before the results are checked.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include "failure_detection_lost_results_actions.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace process = hpx::components::process;

namespace {

    constexpr std::size_t num_calls = 10;

    // generous, for Debug builds on loaded CI machines
    constexpr std::chrono::seconds test_deadline{60};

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

    void test_lost_results(hpx::supervision::registry const& handle,
        process::child& worker, hpx::id_type const& target)
    {
        HPX_TEST(wait_until([&] {
            return hpx::async<worker_is_supervised_action>(target).get();
        }));

        auto const peers =
            hpx::supervision::discover_and_join(handle, test_deadline);
        auto const peer = std::ranges::find(
            peers, target, &hpx::supervision::discovered_peer::locality);
        HPX_TEST(peer != peers.end());
        if (peer == peers.end())
        {
            return;
        }

        // ordinary calls and supervised ones
        std::vector<hpx::future<int>> results;
        for (std::size_t i = 0; i != num_calls; ++i)
        {
            results.push_back(hpx::async<wait_forever_action>(target));
            results.push_back(
                hpx::supervision::dispatch_work<wait_forever_action>(
                    target, peer->join_epoch));
        }

        // Code that runs inline once the peer is fenced and waits for one of
        // the calls must not keep them from being completed.
        hpx::shared_future<int> const call =
            hpx::async<wait_forever_action>(target).share();
        hpx::future<bool> waiter =
            hpx::supervision::await_terminal(target, peer->join_epoch)
                .then(hpx::launch::sync, [call](auto&&) {
                    return call.wait_for(test_deadline) ==
                        hpx::future_status::ready;
                });

        // all of them arrived, so sending them can't report an error anymore
        HPX_TEST(wait_until([&] {
            return hpx::async<get_calls_started_action>(target).get() ==
                results.size() + 1;
        }));
        HPX_TEST(std::ranges::none_of(
            results, [](auto const& f) { return f.is_ready(); }));

        hpx::post<crash_action>(target);
        HPX_TEST_EQ(worker.wait_for_exit(hpx::launch::sync), 0);

        auto const deadline = std::chrono::steady_clock::now() + test_deadline;
        for (auto& f : results)
        {
            bool const ready =
                f.wait_until(deadline) == hpx::future_status::ready;
            HPX_TEST(ready);
            if (!ready)
            {
                continue;
            }

            hpx::error error = hpx::error::success;
            try
            {
                f.get();
            }
            catch (hpx::exception const& e)
            {
                error = e.get_error();
            }
            HPX_TEST_EQ(error, hpx::error::locality_was_disconnected);
        }

        HPX_TEST(waiter.wait_until(deadline + test_deadline) ==
            hpx::future_status::ready);
        HPX_TEST(waiter.is_ready() && waiter.get());

        // new supervised calls are rejected
        HPX_TEST(hpx::supervision::check_admission(target, peer->join_epoch) ==
            hpx::supervision::dispatch_outcome::rejected_fenced);
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    hpx::get_config().tolerate_node_faults(true);

    hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(
        test_poll_timeout);
    hpx::supervision::registry const handle =
        hpx::supervision::init(hpx::launch::sync);

    process::child worker = process::launch_connecting_locality(
        vm["launch"].as<std::string>(), {"--hpx:threads=1"}, {}, 1);
    worker.wait();
    HPX_TEST(worker);

    auto const remote_localities = hpx::find_remote_localities();
    HPX_TEST_EQ(remote_localities.size(), static_cast<std::size_t>(1));
    if (remote_localities.size() == 1)
    {
        hpx::id_type const& target = remote_localities.front();
        test_lost_results(handle, worker, target);

        // shutting down would wait for the crashed locality otherwise
        HPX_TEST_EQ(hpx::force_disconnect(target), 0);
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

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
