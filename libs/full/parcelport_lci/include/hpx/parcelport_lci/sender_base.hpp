//  Copyright (c) 2023-2024 Jiakun Yan
//  Copyright (c) 2007-26 Hartmut Kaiser
//  Copyright (c) 2014-2015 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_LCI)

#include <hpx/assert.hpp>
#include <hpx/modules/command_line_handling.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/plugin.hpp>
#include <hpx/modules/plugin_factories.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/modules/util.hpp>

#include <hpx/modules/lci_base.hpp>
#include <hpx/parcelport_lci/header.hpp>
#include <hpx/parcelport_lci/locality.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#include <iterator>
#include <list>
#include <memory>
#include <mutex>
#include <set>
#include <utility>
#include <vector>
#endif

namespace hpx::parcelset::policies::lci {
    class HPX_EXPORT parcelport;
    struct sender_connection_base;
    struct sender_base
    {
        using connection_type = sender_connection_base;
        using connection_ptr = std::shared_ptr<connection_type>;

        sender_base() = delete;
        sender_base(parcelport* pp) noexcept
          : pp_(pp)
        {
        }
        virtual ~sender_base() {}

        void run() noexcept {}

        virtual connection_ptr create_connection(
            int dest, parcelset::parcelport* pp) = 0;

        bool background_work(size_t num_thread) noexcept;

        // The connections that return to the parcelport once their message is
        // sent (those of immediate sends don't): the parcelport waits for them
        // when it stops. add_pending() and finish_pending() are called when a
        // message is started and when it is sent.
        void add_pending(connection_ptr connection);
        void finish_pending(connection_ptr connection);

        // Return all pending connections with the given error, the parcelport
        // doesn't wait for them anymore. Their write handlers aren't called:
        // these may release memory that is still being sent.
        void abandon(error_code const& reason);

        // Whether abandon() has given up on any message.
        bool has_abandoned() const noexcept
        {
            return has_abandoned_;
        }

        // connectionless interface
        using parcel_buffer_type = parcel_buffer<>;
        using callback_fn_type =
            hpx::move_only_function<void(error_code const&)>;

        bool send_immediate(parcelset::parcelport* pp,
            parcelset::locality const& dest, parcel_buffer_type buffer,
            callback_fn_type&& callbackFn);

        parcelport* pp_;

    private:
        hpx::spinlock pending_mtx_;
        std::set<connection_ptr> pending_;
        std::atomic<bool> has_abandoned_ = false;
    };

}    // namespace hpx::parcelset::policies::lci

#endif
