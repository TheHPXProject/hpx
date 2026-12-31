//  Copyright (c) 2007-2024 Hartmut Kaiser
//  Copyright (c) 2014-2015 Thomas Heller
//  Copyright (c)      2023 Jiakun Yan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_MPI)
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/mpi_base.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/parcelport_mpi/sender_connection.hpp>
#include <hpx/parcelport_mpi/tag_provider.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#include <deque>
#include <iterator>
#include <list>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>
#endif

namespace hpx::parcelset::policies::mpi {

    struct sender
    {
        using connection_type = sender_connection;
        using connection_ptr = std::shared_ptr<connection_type>;
        using connection_list = std::deque<connection_ptr>;

        sender()
        {
            // release_immediate_connection runs in background work, which
            // must not throw: adding to the idle connections never allocates
            idle_connections_.reserve(max_idle_connections);
        }

        constexpr static void run() noexcept {}

        connection_ptr create_connection(
            int dest, parcelset::parcelport* pp, bool enable_ack_handshakes)
        {
            return std::make_shared<connection_type>(
                this, dest, pp, enable_ack_handshakes);
        }

        void add(connection_ptr const& ptr)
        {
            pending_.fetch_add(1, std::memory_order_acq_rel);
            std::unique_lock l(connections_mtx_);
            connections_.push_back(ptr);
        }

        int acquire_tag() noexcept
        {
            return tag_provider_.get_next_tag();
        }

        void send_messages(connection_ptr connection)
        {
            // Check if sending has been completed....
            if (connection->send())
            {
                error_code const ec(throwmode::lightweight);
                hpx::move_only_function<void(error_code const&,
                    parcelset::locality const&, connection_ptr)>
                    postprocess_handler;
                std::swap(
                    postprocess_handler, connection->postprocess_handler_);
                if (postprocess_handler)
                {
                    postprocess_handler(
                        ec, connection->destination(), connection);
                }
                else
                {
                    release_immediate_connection(HPX_MOVE(connection));
                }
                pending_.fetch_sub(1, std::memory_order_acq_rel);
            }
            else
            {
                std::unique_lock l(connections_mtx_);
                connections_.push_back(HPX_MOVE(connection));
            }
        }

        bool background_work() noexcept
        {
            connection_ptr connection;
            {
                std::unique_lock const l(connections_mtx_, std::try_to_lock);
                if (l && !connections_.empty())
                {
                    connection = HPX_MOVE(connections_.front());
                    connections_.pop_front();
                }
            }

            bool has_work = false;
            if (connection)
            {
                send_messages(HPX_MOVE(connection));
                has_work = true;
            }
            return has_work;
        }

        // The connections that were added and whose send hasn't completed.
        std::size_t pending() const noexcept
        {
            return pending_.load(std::memory_order_acquire);
        }

        // The parcelport stops and doesn't wait for the pending sends any
        // longer. MPI may still read the memory of the parcels, which their
        // write handlers may release. So the sends go on, now driven by
        // progress_abandoned(), and call the write handlers once they have
        // completed. Only the parcelport is told right away.
        //
        // A connection that another thread is working on isn't seen here, it
        // is back in the list once that thread is done with it.
        void abandon(error_code const& reason)
        {
            connection_list connections;
            {
                std::unique_lock l(connections_mtx_);
                std::swap(connections, connections_);
            }

            for (connection_ptr const& connection : connections)
            {
                if (auto handler = connection->take_postprocess_handler())
                {
                    handler(reason, connection->destination(), connection);
                }
                abandoned_.push_back(connection);
                pending_.fetch_sub(1, std::memory_order_acq_rel);
            }
        }

        // Drive the abandoned sends. Called only by the thread that stops the
        // parcelport, as abandon() and leak_abandoned().
        void progress_abandoned()
        {
            std::erase_if(abandoned_, [](connection_ptr const& connection) {
                return connection->send();
            });
        }

        // The other localities have stopped receiving: the sends that are
        // still pending never complete. MPI gives no guarantee when it stops
        // using their memory, not even that MPI is finalized before the
        // parcelport is gone (the application may have initialized it), so
        // the memory is never released. Returns the number of these sends.
        std::size_t leak_abandoned()
        {
            std::size_t const count = abandoned_.size();
            if (count != 0)
            {
                for (connection_ptr const& connection : abandoned_)
                {
                    connection->cancel_request();
                }
                [[maybe_unused]] auto const* leaked =
                    new connection_list(HPX_MOVE(abandoned_));
                abandoned_.clear();
            }
            return count;
        }

        using parcel_buffer_type = parcel_buffer<>;
        using callback_fn_type =
            hpx::move_only_function<void(error_code const&)>;

        bool send_immediate(parcelset::parcelport* pp,
            parcelset::locality const& dest, parcel_buffer_type buffer,
            callback_fn_type&& callbackFn, bool enable_ack_handshakes)
        {
            int const dest_rank = dest.get<locality>().rank();
            connection_ptr connection = acquire_immediate_connection(
                dest_rank, pp, enable_ack_handshakes);
            connection->buffer_ = HPX_MOVE(buffer);
            if (connection->async_write(HPX_MOVE(callbackFn), nullptr))
            {
                release_immediate_connection(HPX_MOVE(connection));
            }
            return true;
        }

    private:
        // The connections of completed immediate sends are kept for the next
        // ones, which saves allocating a connection per message.
        static constexpr std::size_t max_idle_connections = 64;

        connection_ptr acquire_immediate_connection(
            int dest, parcelset::parcelport* pp, bool enable_ack_handshakes)
        {
            // only a connection to the same destination is reused: changing
            // the destination would assign a new locality, which allocates
            connection_ptr connection;
            {
                std::unique_lock l(idle_connections_mtx_);
                auto const it = std::find_if(idle_connections_.rbegin(),
                    idle_connections_.rend(), [dest](connection_ptr const& c) {
                        return c->destination_rank() == dest;
                    });
                if (it != idle_connections_.rend())
                {
                    connection = HPX_MOVE(*it);
                    *it = HPX_MOVE(idle_connections_.back());
                    idle_connections_.pop_back();
                }
            }

            if (!connection)
            {
                return create_connection(dest, pp, enable_ack_handshakes);
            }

            connection->reuse(enable_ack_handshakes);
            return connection;
        }

        // connection: an immediate send's connection whose send has
        // completed; kept unless something else still refers to it
        void release_immediate_connection(connection_ptr&& connection)
        {
            if (connection.use_count() != 1)
            {
                return;
            }

            // the next send moves its own buffer in, so don't keep the
            // capacity of this one's
            connection->buffer_ = parcel_buffer_type();

            std::unique_lock l(idle_connections_mtx_);
            if (idle_connections_.size() < max_idle_connections)
            {
                // doesn't allocate, see the constructor
                idle_connections_.push_back(HPX_MOVE(connection));
            }
        }

        tag_provider tag_provider_;
        hpx::spinlock connections_mtx_;
        connection_list connections_;
        std::atomic<std::size_t> pending_{0};

        // see abandon()
        connection_list abandoned_;

        hpx::spinlock idle_connections_mtx_;
        std::vector<connection_ptr> idle_connections_;
    };
}    // namespace hpx::parcelset::policies::mpi

#endif
