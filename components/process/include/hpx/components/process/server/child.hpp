// Copyright (c) 2016-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/synchronization.hpp>

#include <hpx/components/process/export_definitions.hpp>
#include <hpx/modules/process_local.hpp>

#include <atomic>
#include <concepts>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::components::process::server {

    ///////////////////////////////////////////////////////////////////////////
    class HPX_PROCESS_EXPORT child : public component_base<child>
    {
    public:
        // The initializers stay alive (and usable) after execute: the ones
        // that redirect the child's output (see redirect_streams.hpp) hand
        // over the forwarding they started, which wait_for_exit waits for.
        template <typename... Ts>
        explicit child(Ts&&... ts)
          : process_(hpx::process::execute(ts...))
        {
            std::vector<hpx::future<void>> forwardings;
            (collect_forwarding(forwardings, ts), ...);
            forwarded_ = all_forwarded(HPX_MOVE(forwardings));
        }

        void terminate();
        int wait_for_exit();

        // the child's exit code if it has exited, without waiting for it or
        // for its output (-1 if the exit code isn't known)
        std::optional<int> try_get_exit_code();

        HPX_DEFINE_COMPONENT_ACTION(child, terminate)
        HPX_DEFINE_COMPONENT_ACTION(child, wait_for_exit)

    private:
        template <typename T>
        static void collect_forwarding(
            std::vector<hpx::future<void>>& forwardings, T const& t)
        {
            // (the redirecting initializers hand over a future<void>)
            if constexpr (requires {
                              {
                                  t.forwarding()
                              } -> std::same_as<hpx::future<void>>;
                          })
            {
                if (hpx::future<void> f = t.forwarding(); f.valid())
                    forwardings.push_back(HPX_MOVE(f));
            }
        }

        // waits for the child's end and collects its exit code (run on an
        // OS thread, once)
        int collect_exit();

        // ready once all forwardings have ended (each is waited for, also
        // after another one failed); holds the first error then
        static hpx::shared_future<void> all_forwarded(
            std::vector<hpx::future<void>>&& forwardings);

        // The operating system process this component controls, as started
        // by hpx::process::execute (on POSIX systems its pid). It isn't a
        // client of this component (hpx::components::process::child is).
        hpx::process::process_handle process_;
        // shared by all waiters: the child's exit is collected once (by the
        // first wait_for_exit, or by try_get_exit_code), and every
        // wait_for_exit returns only after the child's output has been
        // forwarded
        hpx::mutex exit_mtx_;
        hpx::shared_future<int> exit_code_;
        hpx::shared_future<void> forwarded_;
        // set once wait_for_exit has collected the child's exit (on POSIX
        // systems its pid may then belong to another process); the exit is
        // collected and terminate signals the child under reap_mtx_, so
        // that no signal is sent once the pid may have been reused
        hpx::spinlock reap_mtx_;
        std::atomic<bool> exited_{false};
    };
}    // namespace hpx::components::process::server

#include <hpx/config/warnings_suffix.hpp>

HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::process::server::child::terminate_action,
    hpx_components_process_server_child_terminate_action)

HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::process::server::child::wait_for_exit_action,
    hpx_components_process_server_child_wait_for_exit)
