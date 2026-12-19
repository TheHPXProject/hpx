//  Copyright (c) 2026 Khushvendra Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/threading_base.hpp>

#include <cstdint>

namespace hpx::supervision::server::detail {

    // Marks the calling HPX thread as running the callback of the agent
    // identified by `agent` for as long as this object lives. Calls `finish`
    // when destroyed, unless finish_running_callback() has called it already.
    class HPX_EXPORT running_callback
    {
    public:
        // Links itself into the intrusive list of running callbacks. This does
        // not allocate, so a delivery that has already bumped its in-flight
        // count can construct the guard without risking a leak of that count.
        running_callback(naming::gid_type const& agent,
            hpx::function_ref<void()> finish) noexcept;
        ~running_callback();

        running_callback(running_callback const&) = delete;
        running_callback(running_callback&&) = delete;
        running_callback& operator=(running_callback const&) = delete;
        running_callback& operator=(running_callback&&) = delete;

    private:
        friend HPX_EXPORT std::uint64_t running_delivery(hpx::id_type const&);
        friend HPX_EXPORT void finish_running_callback(std::uint64_t);
        friend class hpx::detail::intrusive_list<running_callback>;

        std::uint64_t delivery_;
        threads::thread_id_type thread_;
        naming::gid_type agent_;
        hpx::function_ref<void()> finish_;
        bool finished_ = false;

        // links of the intrusive list of running callbacks
        running_callback* next = nullptr;
        running_callback* prev = nullptr;
    };

    // Returns the delivery that the calling HPX thread is running for the
    // agent `observer_handle` refers to, or 0 if it is not running one. Each
    // delivery gets a number that is never reused.
    HPX_EXPORT std::uint64_t running_delivery(
        hpx::id_type const& observer_handle);

    // Finishes the given delivery now, if its callback is still running, so
    // that deactivating its agent does not wait for it. Unregistering an
    // observer calls this, once the manager has accepted the request, for the
    // delivery the unregistering thread runs, which lets a callback unregister
    // its own observer. May be called from any thread.
    HPX_EXPORT void finish_running_callback(std::uint64_t delivery);

    // Called once the manager has accepted unregistering the observer whose
    // agent is `agent`: finishes the delivery `own_delivery` that the
    // unregistering thread runs (see running_delivery()), and returns a future
    // that becomes ready once the agent's other callbacks have returned.
    // DeactivateAndWait is the agent's deactivate_and_wait_action.
    template <typename DeactivateAndWait>
    hpx::future<void> drain_unregistered(
        std::uint64_t const own_delivery, hpx::id_type const& agent)
    {
        finish_running_callback(own_delivery);

        // A delivery that was already queued may still reach the agent.
        // deactivate_and_wait fences such deliveries and waits for the
        // callbacks that have already begun. Prevent it from being run inline
        // as it may block.
        return hpx::async(hpx::launch::task, DeactivateAndWait(), agent);
    }
}    // namespace hpx::supervision::server::detail
