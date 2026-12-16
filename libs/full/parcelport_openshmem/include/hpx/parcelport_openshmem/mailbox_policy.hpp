//  Copyright (c) 2026 Christopher Taylor
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_OPENSHMEM)
#include <hpx/modules/parcelport_mailbox.hpp>
#include <hpx/openshmem_base/openshmem_environment.hpp>
#include <hpx/parcelport_openshmem/locality.hpp>
#include <hpx/parcelport_openshmem/mailbox_transport.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#endif

#include <shmem.h>

namespace hpx::parcelset::policies::openshmem {

    // What the parcelport_mailbox module has to know about this parcelport.
    struct mailbox_policy
    {
        using mailbox_type = mailbox_array;
        using locality_type = locality;
        using environment = util::openshmem_environment;

        // used in messages and for the names of the settings
        static constexpr char const* name = "openshmem";

        // environment variable that has messages dropped at shutdown reported
        static constexpr char const* verbose_variable = "OPENSHMEM_PP_VERBOSE";

        // Take all pages that have arrived in one step.
        static constexpr bool drain_all_pages = true;

        // Messages are received with the SHMEM_THREAD_SERIALIZED gate held,
        // and dispatched after it was released.
        static constexpr bool deferred_dispatch = true;

        // mailbox_array::try_detect_pe_notification() progresses the library
        static constexpr bool needs_poll = false;

        // Otherwise the library provides SHMEM_THREAD_SERIALIZED only: one
        // thread at a time may be inside shmem_*.
        static bool thread_multiple() noexcept
        {
            return environment::thread_multiple();
        }

        static void barrier() noexcept
        {
            shmem_barrier_all();
        }

        // Set by parcelport_base::do_stop(): by then the HPX scheduler and AGAS are
        // gone, so a parcel still completing on an io driver can no longer be
        // decoded or dispatched.  The receiver keeps draining pages (so
        // credits keep flowing and peers can finish) but discards messages.
        inline static std::atomic<bool> discard_received{false};
    };

}    // namespace hpx::parcelset::policies::openshmem

#endif
