//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The worker localities of the discovery_auto_join and discovery_lost_locality
// tests (see discovery_worker.cpp), and how the tests let them go on every way
// out, failures included.

#pragma once

#include <hpx/config.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>

#include "discovery_worker_actions.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <string>
#include <utility>

struct worker
{
    hpx::components::process::child child;
    hpx::id_type locality;
};

// How long release() waits for a worker to take the request to leave, and
// then to exit. Generous, for Debug builds on loaded CI machines.
inline constexpr std::chrono::seconds release_timeout{60};

// Lets a worker go: tells it to leave and waits for it to exit. A worker that
// can't be told to leave anymore, for instance because it ended itself after
// its failure detection found this locality to have failed (see
// test_poll_timeout), that doesn't exit, or that exits with another code than
// 0 is ended and disconnected instead: shutting down would wait for it
// otherwise. A no-op for a worker that didn't join, or was let go already.
inline void release(worker& w) noexcept
{
    if (!w.locality)
    {
        return;
    }
    hpx::id_type const locality = std::exchange(w.locality, hpx::invalid_id);
    std::uint32_t const id = hpx::naming::get_locality_id_from_id(locality);

    std::string failure;
    try
    {
        hpx::future<void> left = hpx::async<leave_action>(locality);
        if (left.wait_for(release_timeout) == hpx::future_status::timeout)
        {
            failure = "it didn't take the request to leave";
        }
        else
        {
            left.get();
            hpx::future<int> exited = w.child.wait_for_exit();
            if (exited.wait_for(release_timeout) == hpx::future_status::timeout)
            {
                failure = "it didn't exit";
            }
            else
            {
                int const exit_code = exited.get();
                if (exit_code == 0)
                {
                    hpx::util::format_to(std::cerr, "locality {} left", id)
                        << std::endl;
                    return;
                }
                failure =
                    hpx::util::format("it exited with code {}", exit_code);
            }
        }
    }
    catch (std::exception const& e)
    {
        failure = e.what();
    }

    HPX_TEST_MSG(false,
        hpx::util::format("locality {} couldn't be let go: {}", id, failure));

    // The child may be gone already, so may the locality: report what
    // happened to each, the test failed already.
    auto const outcome = [](hpx::error_code const& ec) {
        return ec ? ec.get_message() : std::string("done");
    };
    try
    {
        hpx::error_code terminated(hpx::throwmode::lightweight);
        w.child.terminate().get(terminated);

        std::string exited_state = "not confirmed in time";
        hpx::future<int> exited = w.child.wait_for_exit();
        if (exited.wait_for(release_timeout) == hpx::future_status::ready)
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            int const exit_code = exited.get(ec);
            exited_state = ec ?
                hpx::util::format("not confirmed: {}", ec.get_message()) :
                hpx::util::format("exit code {}", exit_code);
        }

        // force_disconnect() reports a removal that didn't happen by its
        // result alone
        hpx::error_code disconnected(hpx::throwmode::lightweight);
        std::string const disconnect_state =
            hpx::force_disconnect(locality, disconnected) == 0 ?
            std::string("done") :
            disconnected ? disconnected.get_message() :
                           std::string("the locality was not removed");

        hpx::util::format_to(std::cerr,
            "locality {}: terminate: {}, exit: {}, force_disconnect: {}", id,
            outcome(terminated), exited_state, disconnect_state)
            << std::endl;
    }
    catch (std::exception const& e)
    {
        hpx::util::format_to(std::cerr,
            "locality {}: ending and disconnecting it failed: {}", id, e.what())
            << std::endl;
    }
}

// The workers of a test, let go when it ends, whichever way it ends: a call
// to a worker that went away throws, and ends the test before it let the
// others go.
template <std::size_t N>
struct launched_workers
{
    launched_workers() = default;
    launched_workers(launched_workers const&) = delete;
    launched_workers(launched_workers&&) = delete;
    launched_workers& operator=(launched_workers const&) = delete;
    launched_workers& operator=(launched_workers&&) = delete;

    ~launched_workers()
    {
        std::ranges::for_each(workers, release);
    }

    std::array<worker, N> workers;
};
