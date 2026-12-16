//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/threading_base.hpp>

namespace hpx::supervision::server::detail {

    // Marks the calling HPX thread as running the callback of the agent
    // identified by `agent` for as long as this object lives. Calls `finish`
    // when destroyed, unless finish_running_callback() has called it already.
    class HPX_EXPORT running_callback
    {
    public:
        running_callback(
            naming::gid_type const& agent, hpx::function_ref<void()> finish);
        ~running_callback();

        running_callback(running_callback const&) = delete;
        running_callback(running_callback&&) = delete;
        running_callback& operator=(running_callback const&) = delete;
        running_callback& operator=(running_callback&&) = delete;

    private:
        friend void finish_running_callback(hpx::id_type const&);

        threads::thread_id_type thread_;
        naming::gid_type agent_;
        hpx::function_ref<void()> finish_;
        bool finished_ = false;
    };

    // If the calling HPX thread is running the callback of the agent
    // `observer_handle` refers to, finishes that delivery now, so that
    // deactivating the agent does not wait for it. Unregistering an observer
    // calls this first, which lets a callback unregister its own observer.
    HPX_EXPORT void finish_running_callback(
        hpx::id_type const& observer_handle);
}    // namespace hpx::supervision::server::detail
