//  Copyright (c) 2026 Christopher Taylor
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/parcelport_mailbox/sender_connection.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#endif
#include <cstddef>
#include <cstdio>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <deque>
#include <iterator>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <utility>
#include <vector>
#endif

namespace hpx::parcelset::policies::mailbox {

    // The queues of the messages to send: one message at a time to each
    // destination.
    template <typename Policy>
    struct sender
    {
        using connection_type = sender_connection<Policy>;
        using mailbox_type = typename Policy::mailbox_type;
        using locality_type = typename Policy::locality_type;
        using connection_ptr = std::shared_ptr<connection_type>;
        using connection_list = std::deque<connection_ptr>;

        // pp: the parcelport whose performance counters show what was sent, if
        // there is one
        explicit sender(mailbox_type* mailboxes,
            [[maybe_unused]] parcelset::parcelport* pp = nullptr) noexcept
          : mailboxes_(mailboxes)
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
          , pp_(pp)
#endif
        {
        }

        sender(sender const&) = delete;
        sender(sender&&) = delete;
        sender& operator=(sender const&) = delete;
        sender& operator=(sender&&) = delete;

        constexpr static void run() noexcept {}

        // A connection to the destination as the parcels name it (see
        // sender_connection).
        connection_ptr create_connection(parcelset::locality const& there)
        {
            check_destination(there.get<locality_type>().rank());
            return std::make_shared<connection_type>(this, there, mailboxes_);
        }

        // A connection to a rank, whichever run is there: only the tests
        // use it, the parcelport names a run (see parcelport_base::
        // run_locality).
        connection_ptr create_connection(int dest)
        {
            return create_connection(parcelset::locality(locality_type(dest)));
        }

        // Enqueue a connection to be driven by any progress thread.
        // Safe to call from any HPX thread.  A connection whose
        // destination is free takes its reservation right away and becomes
        // steppable; otherwise it waits in its destination's queue until the
        // connection holding the reservation hands it over (per-destination
        // order is kept, and background_work never scans).
        //
        // With send_now the calling thread sends what the transport admits
        // before it queues the connection, if the destination is free. The
        // background work does the rest. It also calls the handlers: they may
        // send more parcels, and the caller may hold locks.
        void add(connection_ptr const& ptr, bool const send_now = false)
        {
            pending_.fetch_add(1, std::memory_order_acq_rel);
            std::unique_lock l(connections_mtx_);
            if (!busy_dsts_.insert(ptr->dst()).second)
            {
                waiting_[ptr->dst()].push_back(ptr);
                return;
            }

            ptr->reserved_dst_ = true;
            if (send_now)
            {
                // nobody else knows this connection yet
                l.unlock();
                ptr->send_chunks();
                l.lock();
            }
            connections_.push_back(ptr);
        }

        // Reserve a destination without sending anything to it, as a
        // connection does for its transfer: nothing else is sent to it until
        // release(). Returns false if it is reserved already. Used to reset
        // the counters of a peer that is gone (reset_gone_peers() in
        // peer_reset.hpp).
        bool try_reserve(int const dst)
        {
            std::unique_lock l(connections_mtx_);
            return busy_dsts_.insert(dst).second;
        }

        // Give back what try_reserve() took: to the next connection that
        // waits for the destination, if one has come meanwhile.
        void release(int const dst)
        {
            std::unique_lock l(connections_mtx_);
            hand_over(dst);
        }

        // True while a transfer to the destination is in flight or waiting.
        bool busy(int dst)
        {
            std::unique_lock l(connections_mtx_);
            return busy_dsts_.count(dst) != 0;
        }

        // True while a connection that was added has not finished yet: queued,
        // waiting for its destination, being polled, or running its callbacks
        // (used by do_stop()).
        bool has_pending() noexcept
        {
            // Lock-free, see receiver::has_pending().  Counts connections that
            // were added and have not finished yet (queued or in flight), and
            // the destinations that weren't told yet that nothing follows.
            return pending_.load(std::memory_order_acquire) > 0 ||
                num_closing_.load(std::memory_order_acquire) > 0;
        }

        // Drive one connection by a single non-blocking step.  Callable from
        // any progress thread.  Every destination is single-flight: a
        // connection holds a reservation on its destination until its whole
        // transfer completes, so parcels to the same destination are
        // serialized (their chunks must not interleave in the shared
        // per-(sender,destination) rx ring).  Only connections that hold
        // their destination's reservation are in the queue; the others wait
        // per destination (see add()).  Does not block, except for what the
        // handlers of a finished connection do.
        bool background_work() noexcept
        {
            if (num_closing_.load(std::memory_order_acquire) > 0)
            {
                close_aborted();
            }

            connection_ptr connection;
            {
                std::unique_lock l(connections_mtx_);
                if (connections_.empty())
                {
                    return false;
                }
                connection = HPX_MOVE(connections_.front());
                connections_.pop_front();
            }

            // poll_send() transfers as many chunks as the transport admits in
            // this call and never blocks.  A finished connection hands its
            // destination reservation to the next connection waiting for
            // that destination (or releases it); one that still has chunks
            // in flight is re-queued with the reservation held.
            bool const finished = connection->poll_send();

            {
                std::unique_lock l(connections_mtx_);
                if (!finished)
                {
                    connections_.push_back(HPX_MOVE(connection));
                    return true;
                }
                connection->reserved_dst_ = false;
                hand_over(connection->dst());
            }

            // The handlers run only now that the destination is free again:
            // they may take long, or suspend (e.g. waiting for AGAS after the
            // message has failed). Meanwhile, other threads can send to the
            // destination (if the transport allows several at a time), and if
            // it is gone, it can be started over (see reset_gone_peers in
            // peer_reset.hpp). The connection stays pending until its handlers
            // have run, as do_stop() waits for them.
            connection->finish();
            pending_.fetch_sub(1, std::memory_order_acq_rel);
            return true;
        }

        // The number of connections that were added and not finished yet.
        std::size_t pending() const noexcept
        {
            return static_cast<std::size_t>(
                pending_.load(std::memory_order_acquire));
        }

        // The parcelport stops and doesn't wait for the messages that aren't
        // sent yet any longer: all of them fail with ec. The pages that were
        // sent are copies, so nothing refers to the parcels anymore. A
        // destination stays reserved, as a page to it may still be in flight,
        // and as it may have received a part of the message only: nothing may
        // follow that. What is added for it later fails with the next call.
        // The destination is told so by the background work, otherwise it
        // would wait for the rest of the message (do_stop() waits until it was
        // told).
        //
        // A connection that another thread is working on isn't seen here, it
        // is back in the queue once that thread is done with it.
        void abort(error_code const& ec)
        {
            connection_list connections;
            {
                std::unique_lock l(connections_mtx_);
                std::swap(connections, connections_);
                for (auto& waiting : waiting_)
                {
                    std::move(waiting.second.begin(), waiting.second.end(),
                        std::back_inserter(connections));
                }
                waiting_.clear();
            }

            // the handlers may send more, or suspend
            for (connection_ptr const& connection : connections)
            {
                if (connection->partly_sent())
                {
                    std::unique_lock l(connections_mtx_);
                    closing_.push_back({connection->destination(), false});
                    num_closing_.fetch_add(1, std::memory_order_acq_rel);
                }
                connection->fail(ec);
                connection->finish();
                pending_.fetch_sub(1, std::memory_order_acq_rel);
            }
        }

        // Diagnostic: print the state of the queues.
        void dump_state(std::size_t my_pe) noexcept
        {
            std::unique_lock l(connections_mtx_);
            std::size_t waiting = 0;
            for (auto const& w : waiting_)
                waiting += w.second.size();
            std::fprintf(stderr,
                "%s: PE %zu sender: pending=%d queued=%zu waiting=%zu "
                "busy_dsts=",
                Policy::name, my_pe, pending_.load(), connections_.size(),
                waiting);
            for (int d : busy_dsts_)
                std::fprintf(stderr, "%d ", d);
            std::fprintf(stderr, "\n");
            for (auto const& c : connections_)
                std::fprintf(stderr,
                    "%s: PE %zu sender conn dst=%d reserved=%d\n", Policy::name,
                    my_pe, c->dst(), static_cast<int>(c->reserved_dst_));
        }

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
        // Count a message that was sent.
        void add_sent_data(parcelset::data_point const& data)
        {
            if (pp_ != nullptr)
            {
                pp_->add_sent_data(data);
            }
        }
#endif

        using parcel_buffer_type = parcel_buffer<>;
        using callback_fn_type =
            hpx::move_only_function<void(error_code const&)>;

        // Send a parcel, see add() for send_now.  Never blocks, which is
        // required since this may be called from any HPX thread.
        bool send_immediate(parcelset::locality const& dest,
            parcel_buffer_type buffer, callback_fn_type&& callbackFn,
            bool const send_now = false)
        {
            auto connection = create_connection(dest);
            connection->buffer_ = HPX_MOVE(buffer);
            connection->async_write(HPX_MOVE(callbackFn), nullptr);
            add(connection, send_now);
            return true;
        }

    private:
        // The reservation of dst goes to the next connection that waits for
        // it, or is given up. With connections_mtx_ held.
        void hand_over(int const dst)
        {
            auto it = waiting_.find(dst);
            if (it != waiting_.end())
            {
                connection_ptr next = HPX_MOVE(it->second.front());
                it->second.pop_front();
                if (it->second.empty())
                    waiting_.erase(it);
                next->reserved_dst_ = true;
                connections_.push_back(HPX_MOVE(next));
            }
            else
            {
                busy_dsts_.erase(dst);
            }
        }

        // Tell the destinations that have got only a part of a message that
        // nothing follows (see abort). They are still reserved, so nobody else
        // sends to them. Never blocks.
        void close_aborted() noexcept
        {
            std::unique_lock l(connections_mtx_);
            auto const removed = std::erase_if(closing_, [&](auto& c) {
                auto const& there = c.there.template get<locality_type>();
                std::size_t const dst = static_cast<std::size_t>(there.rank());

                // what was sent last has to arrive first
                if (!mailboxes_->send_ready(dst))
                {
                    return false;
                }
                if (c.told || !reaches_run(mailboxes_->get_membership(), there))
                {
                    return true;
                }
                mailboxes_->close(dst);
                c.told = true;
                return mailboxes_->send_ready(dst);
            });
            num_closing_.fetch_sub(
                static_cast<int>(removed), std::memory_order_acq_rel);
        }

        void check_destination(int const dest) const
        {
            if (dest < 0 ||
                static_cast<std::size_t>(dest) >= mailboxes_->num_pes())
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "mailbox::sender::create_connection",
                    "{}: destination rank {} is outside the job [0, {})",
                    Policy::name, dest, mailboxes_->num_pes());
            }
        }

        mailbox_type* mailboxes_;
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
        parcelset::parcelport* pp_;
#endif
        std::mutex connections_mtx_;

        // Connections waiting for their transfer to be driven.
        connection_list connections_;

        // Destinations currently reserved by an in-flight connection (part
        // of the single-flight protocol).  Guarded by connections_mtx_.
        std::set<int> busy_dsts_;
        // Connections waiting for their destination's
        // reservation, per destination, in order.  Guarded by
        // connections_mtx_.
        std::map<int, connection_list> waiting_;
        std::atomic<int> pending_{0};

        // Destinations that have got only a part of a message that was given
        // up, and whether they were told. Guarded by connections_mtx_.
        struct closing_destination
        {
            parcelset::locality there;
            bool told;
        };
        std::vector<closing_destination> closing_;
        std::atomic<int> num_closing_{0};
    };
}    // namespace hpx::parcelset::policies::mailbox

#endif
