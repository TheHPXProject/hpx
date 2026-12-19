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

        /// Ends the child process, unless it has exited already.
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

        /// Ends the child process and waits until that is done.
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
        /// \a wait_on_latch. It is known once the child was returned by these
        /// (which wait until the locality has connected), and it stays the
        /// same, also after the locality has disconnected or exited.
        ///
        /// \returns The id of the locality, \a hpx::invalid_id if the child
        ///          process wasn't started as a locality (as by a plain
        ///          \a execute).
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

        /// \copydoc locality()
        hpx::id_type locality(launch::sync_policy) const
        {
            return locality().get();
        }
    };
}    // namespace hpx::components::process
