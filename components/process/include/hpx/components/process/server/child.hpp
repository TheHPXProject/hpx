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
#include <hpx/modules/naming_base.hpp>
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

            // the initializer that waited for the child to connect as a new
            // locality (wait_on_latch) knows its id
            (collect_locality(ts), ...);
        }

        // Ends the child process, unless its exit has been collected
        // already (on POSIX systems its pid may then belong to another
        // process).
        void terminate();

        // Waits until the child has exited and all of its redirected output
        // has been forwarded, and returns its exit code. The exit is
        // collected once, by the first call; all calls share its result.
        int wait_for_exit();

        // The id of the locality the child process runs, if it was started
        // as one (by launch_connecting_locality, or with wait_on_latch),
        // hpx::invalid_id otherwise. Becomes ready once the locality has
        // connected, and fails if the child ended before (see
        // set_locality()).
        hpx::future<hpx::id_type> locality() const;

        // Sets the id of the locality the child runs, as a future: a child
        // launched without waiting for it to connect (see
        // launch_connecting_locality) gets the future of its id, which
        // becomes ready once it has connected. This is called before the
        // child's client is handed out, so that it is never called
        // concurrently with locality().
        void set_locality(hpx::shared_future<hpx::id_type> locality);

        // the child's exit code if it has exited, without waiting for it or
        // for its output (-1 if the exit code isn't known)
        std::optional<int> try_get_exit_code();

        HPX_DEFINE_COMPONENT_ACTION(child, terminate)
        HPX_DEFINE_COMPONENT_ACTION(child, wait_for_exit)
        HPX_DEFINE_COMPONENT_ACTION(child, locality)

    private:
        // Takes the forwarding of the child's output over from an
        // initializer that redirects it, so that wait_for_exit can wait for
        // it. Other initializers are skipped.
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

        // Takes the id of the new locality over from the initializer that
        // waited for the child to connect (wait_on_latch). Other initializers
        // are skipped.
        template <typename T>
        void collect_locality(T const& t)
        {
            // (wait_on_latch hands over the id of the new locality)
            if constexpr (requires {
                              {
                                  t.locality()
                              } -> std::convertible_to<hpx::id_type>;
                          })
            {
                if (hpx::id_type const& id = t.locality(); id)
                    locality_ = hpx::make_ready_future(id);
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

        // the locality the child runs, if it is one (see locality()); ready
        // with hpx::invalid_id for a child that isn't a locality
        hpx::shared_future<hpx::id_type> locality_ =
            hpx::make_ready_future(hpx::id_type());

        // guards exit_code_: the child's exit is collected once, by the
        // first wait_for_exit or by try_get_exit_code
        hpx::mutex exit_mtx_;

        // the child's exit code, shared by all waiters; empty until the
        // exit is being collected
        hpx::shared_future<int> exit_code_;

        // ready once all of the child's redirected output has been forwarded;
        // every wait_for_exit returns only after that
        hpx::shared_future<void> forwarded_;

        // the exit is collected, and terminate signals the child, under
        // this lock, so that no signal is sent once the pid may have been
        // reused
        hpx::spinlock reap_mtx_;

        // set once the child's exit has been collected (on POSIX systems its
        // pid may then belong to another process); accessed under reap_mtx_,
        // which orders the accesses, except for the store on Windows, where
        // no signal can hit a reused id: the flag publishes nothing, so
        // relaxed operations suffice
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

HPX_REGISTER_ACTION_DECLARATION(
    hpx::components::process::server::child::locality_action,
    hpx_components_process_server_child_locality_action)
