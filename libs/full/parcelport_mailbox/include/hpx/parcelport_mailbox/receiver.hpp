//  Copyright (c) 2026 Christopher Taylor
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/assert.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/parcelport_mailbox/receiver_connection.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#endif
#include <cstddef>
#include <cstdint>
#include <cstdio>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <deque>
#include <memory>
#include <mutex>
#include <set>
#include <utility>
#endif

namespace hpx::parcelset::policies::mailbox {

    // The queues of the messages being received: one message at a time from
    // each source.
    template <typename Policy, typename Parcelport>
    struct receiver
    {
        using connection_type = receiver_connection<Policy, Parcelport>;
        using connection_ptr = std::shared_ptr<connection_type>;
        using connection_list = std::deque<connection_ptr>;

        explicit constexpr receiver(Parcelport& pp) noexcept
          : pp_(pp)
        {
        }

        constexpr void run() noexcept {}

        // How often background_work() calls Policy::poll(): every n-th time.
        void set_poll_interval(std::uint32_t n) noexcept
        {
            poll_interval_ = n == 0 ? 1 : n;
        }

        // True if there are still partially received connections being
        // processed (used by do_stop()).
        bool has_pending() noexcept
        {
            // Lock-free on purpose: do_stop() polls this every millisecond
            // from the main thread.  Taking connections_mtx_ here phase-locks
            // with an io thread that is backing off (nanosleep) on that very
            // mutex to requeue a connection, and can starve it for the whole
            // stop timeout.  Every queued connection is also in the active
            // set, so the active count covers both.
            return pending_.load(std::memory_order_acquire) > 0;
        }

        // Reserve a source without receiving from it, as a connection does
        // while it receives: nothing is received from it until release().
        // Returns false if it is reserved already. Used to reset the
        // counters of a peer that is gone (reset_gone_peers() in
        // peer_reset.hpp).
        bool try_reserve(int const src)
        {
            std::unique_lock l(active_mtx_);
            return active_connections_.insert(src).second;
        }

        void release(int const src)
        {
            std::unique_lock l(active_mtx_);
            active_connections_.erase(src);
        }

        // Diagnostic: print the state of the queues.
        void dump_state(std::size_t my_pe) noexcept
        {
            std::unique_lock l1(connections_mtx_);
            std::unique_lock l2(active_mtx_);
            std::fprintf(stderr,
                "%s: PE %zu receiver: pending=%d queued=%zu active_src=",
                Policy::name, my_pe, pending_.load(), connections_.size());
            for (auto d : active_connections_)
                std::fprintf(stderr, "%zu ", static_cast<std::size_t>(d));
            std::fprintf(stderr, "\n");
        }

        bool background_work(
            std::size_t arena_idx, std::size_t arena_cnt) noexcept
        {
            bool has_work = false;

            // Keep the transport progressing even when this PE has nothing to
            // receive or send (required for AM-based RMA across nodes).  Every
            // poll_interval_-th pass only (1 = every pass): the call is a
            // contended entry into the conduit.
            if constexpr (Policy::needs_poll)
            {
                if (poll_interval_ == 1 ||
                    (poll_calls_.fetch_add(1, std::memory_order_relaxed) %
                        poll_interval_) == 0)
                {
                    Policy::poll();
                }
            }

            connection_ptr connection = accept(arena_idx, arena_cnt);
            if (!connection)
            {
                std::unique_lock l(connections_mtx_, std::try_to_lock);
                if (l.owns_lock() && !connections_.empty())
                {
                    connection = HPX_MOVE(connections_.front());
                    connections_.pop_front();
                }
            }

            if (connection)
            {
                receive_messages(HPX_MOVE(connection));
                has_work = true;
            }

            return has_work;
        }

        void receive_messages(connection_ptr connection) noexcept
        {
            int const src = connection->src();
            if (!connection->receive())
            {
                std::unique_lock l(connections_mtx_);
                connections_.push_back(HPX_MOVE(connection));
            }
            else
            {
                {
                    std::unique_lock l(active_mtx_);
                    active_connections_.erase(src);
                    pending_.fetch_sub(1, std::memory_order_acq_rel);
                }

                // Only now that the source is free again: the parcels'
                // actions may suspend this thread (see dispatch_received).
                if constexpr (Policy::deferred_dispatch)
                {
                    std::unique_lock l(received_mtx_);
                    received_.push_back(HPX_MOVE(connection));
                }
                else
                {
                    connection->dispatch_received();
                }
            }
        }

        // Hand the messages received so far to HPX, for parcelports that
        // can't do that from background_work() (Policy::deferred_dispatch):
        // running an action may suspend the calling thread (if it is an HPX
        // thread), and nothing must be held then that keeps further parcels
        // from being received, as the action may be waiting for one of them.
        // To be called without any lock held.
        bool dispatch_received() noexcept
        {
            connection_list received;
            {
                std::unique_lock l(received_mtx_, std::try_to_lock);
                if (!l.owns_lock() || received_.empty())
                    return false;
                std::swap(received, received_);
            }
            for (auto& connection : received)
            {
                connection->dispatch_received();
            }
            return true;
        }

        connection_ptr accept(
            std::size_t arena_idx, std::size_t arena_cnt) noexcept
        {
            auto& mailboxes = pp_.get_mailboxes();

            int const pe =
                mailboxes.try_detect_pe_notification(arena_idx, arena_cnt);
            if (pe < 0)
                return connection_ptr();

            std::size_t const src = static_cast<std::size_t>(pe);
            {
                std::unique_lock l(active_mtx_);
                if (active_connections_.count(src))
                    return connection_ptr();
                active_connections_.insert(src);
                pending_.fetch_add(1, std::memory_order_acq_rel);
            }

            // The page that triggered the detection may have been drained by
            // a connection that released this source between the probe and
            // the reservation above.  Re-check under the reservation (only
            // the reservation holder drains), otherwise the new connection
            // would wait forever for a page that is not coming, and
            // has_pending() would keep do_stop() waiting for it.
            if (!mailboxes.page_ready(src))
            {
                std::unique_lock l(active_mtx_);
                active_connections_.erase(src);
                pending_.fetch_sub(1, std::memory_order_acq_rel);
                return connection_ptr();
            }

            return std::make_shared<connection_type>(pe, mailboxes, &pp_);
        }

        Parcelport& pp_;

        std::mutex connections_mtx_;
        connection_list connections_;

        std::mutex active_mtx_;
        std::set<int> active_connections_;
        std::atomic<int> pending_{0};

        std::mutex received_mtx_;
        connection_list received_;    // done, waiting for dispatch_received

        std::uint32_t poll_interval_ = 1;
        std::atomic<std::uint32_t> poll_calls_{0};
    };
}    // namespace hpx::parcelset::policies::mailbox

#endif
