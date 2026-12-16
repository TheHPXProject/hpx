//  Copyright (c) 2026 Christopher Taylor
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_GASNET)
#include <hpx/modules/gasnet_base.hpp>
#include <hpx/modules/parcelport_mailbox.hpp>
#include <hpx/parcelport_gasnet/locality.hpp>
#include <hpx/parcelport_gasnet/mailbox_transport.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#endif

namespace hpx::parcelset::policies::gasnet {

    // What the parcelport_mailbox module has to know about this parcelport.
    struct mailbox_policy
    {
        using mailbox_type = mailbox_array;
        using locality_type = locality;
        using environment = util::gasnet_environment;

        // used in messages and for the names of the settings
        static constexpr char const* name = "gasnet";

        // environment variable that has messages dropped at shutdown reported
        static constexpr char const* verbose_variable = "GASNET_PP_VERBOSE";

        // One page per step: the credit of a page has to be on its way before
        // the next one can be returned.
        static constexpr bool drain_all_pages = false;

        // Received messages are dispatched right away.
        static constexpr bool deferred_dispatch = false;

        // Keep the transport progressing even if this locality has nothing to
        // receive or send (required for AM-based RMA across nodes).
        static constexpr bool needs_poll = true;
        static void poll() noexcept
        {
            environment::poll();
        }

        // The teams of GASNet-EX allow calls from any number of threads.
        static constexpr bool thread_multiple() noexcept
        {
            return true;
        }

        static void barrier() noexcept
        {
            environment::barrier();
        }

        // Set by parcelport_base::do_stop(): by then the HPX scheduler and AGAS are
        // gone, so a parcel still completing on an io driver can no longer be
        // decoded or dispatched.  The receiver keeps draining pages (so
        // credits keep flowing and peers can finish) but discards messages.
        inline static std::atomic<bool> discard_received{false};
    };

}    // namespace hpx::parcelset::policies::gasnet

#endif
