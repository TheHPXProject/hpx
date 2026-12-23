// Copyright (c) 2016-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <hpx/assert.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components.hpp>
#include <hpx/modules/futures.hpp>

#include <hpx/components/process/server/child.hpp>

#include <utility>

namespace hpx::components::process {

    ///////////////////////////////////////////////////////////////////////////
    /// The client of a child process started by this application, on this
    /// locality or on another one. Not to be confused with
    /// \a hpx::process::process_handle, the local handle of an operating
    /// system process.
    class child : public client_base<child, process::server::child>
    {
        using base_type = client_base<child, process::server::child>;

    public:
        /// Constructs the client from what \a client_base accepts: the id
        /// of a child component, or a future of it.
        template <typename... Ts>
        explicit child(Ts&&... ts)
          : base_type(HPX_FORWARD(Ts, ts)...)
        {
        }

        /// Ends the child process, unless its exit has been collected
        /// already: it is killed (on Windows by TerminateProcess). The
        /// future becomes ready once that was requested from the operating
        /// system, not once the process has exited: wait for that with
        /// \a wait_for_exit().
        hpx::future<void> terminate()
        {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
            using terminate_action = server::child::terminate_action;
            return hpx::async(terminate_action(), this->get_id());
#else
            HPX_ASSERT(false);
            return hpx::make_ready_future();
#endif
        }

        /// Ends the child process as \a terminate() does, and blocks until
        /// that was requested from the operating system. The process may
        /// still run for a moment when this returns: a caller that needs it
        /// to have exited calls \a wait_for_exit(hpx::launch::sync) as well.
        void terminate(launch::sync_policy)
        {
            return terminate().get();
        }

        /// Waits until the child process has exited and its redirected
        /// output has been forwarded. \returns its exit code.
        hpx::future<int> wait_for_exit()
        {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
            using wait_for_exit_action = server::child::wait_for_exit_action;
            return hpx::async(wait_for_exit_action(), this->get_id());
#else
            HPX_ASSERT(false);
            return hpx::make_ready_future(int{});
#endif
        }

        /// Waits until the child process has exited and its redirected
        /// output has been forwarded, blocking. \returns its exit code.
        int wait_for_exit(launch::sync_policy)
        {
            return wait_for_exit().get();
        }

        /// The id of the locality the child process runs, if it was started
        /// as a new locality of this application, by
        /// \a launch_connecting_locality or with the initializer
        /// \a wait_on_latch. Once known, it stays the same, also after the
        /// locality has disconnected or exited.
        ///
        /// \returns A future of the id of the locality. What it holds
        ///          depends on how the child was started:
        ///          - by \a launch_connecting_locality without a launch
        ///            policy, or with \a wait_on_latch, which wait until the
        ///            locality has connected: the id, known already when the
        ///            child is returned (the future becomes ready once the
        ///            child component has answered);
        ///          - by \a launch_connecting_locality with
        ///            \a hpx::launch::async, which returns before the locality
        ///            has connected: the future may still be pending, it
        ///            becomes ready with the id once the locality has
        ///            connected, and fails with \a hpx::error::network_error
        ///            if the process (or the launcher that started it on
        ///            another host) ended before;
        ///          - by a plain \a execute (not a locality):
        ///            \a hpx::invalid_id.
        ///
        ///          \c locality().get() or \c locality(hpx::launch::sync) is
        ///          the id.
        hpx::future<hpx::id_type> locality() const
        {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
            using locality_action = server::child::locality_action;
            return hpx::async(locality_action(), this->get_id());
#else
            HPX_ASSERT(false);
            return hpx::make_ready_future(hpx::invalid_id);
#endif
        }

        /// The id of the locality the child process runs, as
        /// \a locality() has it, blocking until it was received (for a child
        /// launched with \a hpx::launch::async, until the locality has
        /// connected).
        ///
        /// \returns The id of the locality, \a hpx::invalid_id if the child
        ///          process wasn't started as a locality.
        ///
        /// \throws hpx::exception with \a hpx::error::network_error if the
        ///         child was launched with \a hpx::launch::async and the
        ///         process ended before the locality has connected.
        hpx::id_type locality(launch::sync_policy) const
        {
            return locality().get();
        }
    };
}    // namespace hpx::components::process
