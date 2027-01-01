//  Copyright (c) 2023-2024 Jiakun Yan
//  Copyright (c) 2007-2013 Hartmut Kaiser
//  Copyright (c) 2014-2015 Thomas Heller
//  Copyright (c)      2020 Google
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_LCI)

#include <hpx/assert.hpp>

#include <hpx/modules/lci_base.hpp>
#include <hpx/parcelport_lci/completion_manager_base.hpp>
#include <hpx/parcelport_lci/header.hpp>
#include <hpx/parcelport_lci/locality.hpp>
#include <hpx/parcelport_lci/parcelport_lci.hpp>
#include <hpx/parcelport_lci/receiver_base.hpp>
#include <hpx/parcelport_lci/sender_base.hpp>
#include <hpx/parcelport_lci/sender_connection_base.hpp>

#include <memory>
#include <mutex>
#include <set>
#include <utility>
#include <vector>

namespace hpx::parcelset::policies::lci {
    bool sender_base::background_work(size_t /* num_thread */) noexcept
    {
        bool did_some_work = false;
        auto poll_comp_start = util::lci_environment::pcounter_now();
        auto completion_manager_p = pp_->get_tls_device().completion_manager_p;
        ::lci::status_t status = completion_manager_p->send->poll();
        util::lci_environment::pcounter_add(util::lci_environment::poll_comp,
            util::lci_environment::pcounter_since(poll_comp_start));

        if (status.is_done())
        {
            auto useful_bg_start = util::lci_environment::pcounter_now();
            did_some_work = true;
            auto* sharedPtr_p = (connection_ptr*) status.get_user_context();
            HPX_ASSERT(sharedPtr_p->get());
            sender_connection_base::return_t ret = (*sharedPtr_p)->send(true);
            if (ret.status == sender_connection_base::return_status_t::done)
            {
                (*sharedPtr_p)->done();
            }
            else if (ret.status ==
                sender_connection_base::return_status_t::wait)
            {
                completion_manager_p->send->enqueue_completion(ret.completion);
            }
            util::lci_environment::pcounter_add(
                util::lci_environment::useful_bg_work,
                util::lci_environment::pcounter_since(useful_bg_start));
        }

        return did_some_work;
    }

    void sender_base::add_pending(connection_ptr connection)
    {
        std::lock_guard l(pending_mtx_);
        pending_.insert(HPX_MOVE(connection));
    }

    void sender_base::finish_pending(connection_ptr connection)
    {
        sender_connection_base::postprocess_handler_type handler;
        {
            // the handler is gone if the connection was abandoned
            std::lock_guard l(pending_mtx_);
            if (pending_.erase(connection) == 0)
            {
                return;
            }
            std::swap(handler, connection->postprocess_handler_);
        }

        // Return this connection to the connection cache, another thread can
        // use it from now on.
        error_code const ec;
        parcelset::locality const there = connection->destination();
        handler(ec, there, HPX_MOVE(connection));
    }

    void sender_base::abandon(error_code const& reason)
    {
        std::set<connection_ptr> connections;
        {
            std::lock_guard l(pending_mtx_);
            std::swap(connections, pending_);
        }
        if (!connections.empty())
        {
            has_abandoned_ = true;
        }

        // nobody else finds these connections anymore
        for (connection_ptr const& connection : connections)
        {
            sender_connection_base::postprocess_handler_type handler;
            std::swap(handler, connection->postprocess_handler_);
            handler(reason, connection->destination(), connection);
        }
    }

    bool sender_base::send_immediate(parcelset::parcelport* pp,
        parcelset::locality const& dest, parcel_buffer_type buffer,
        callback_fn_type&& callbackFn)
    {
        int dest_rank = dest.get<locality>().rank();
        auto connection = create_connection(dest_rank, pp);
        connection->buffer_ = HPX_MOVE(buffer);
        connection->async_write(HPX_MOVE(callbackFn), nullptr);
        return true;
    }
}    // namespace hpx::parcelset::policies::lci

#endif
