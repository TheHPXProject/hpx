//  Copyright (c) 2023-2026 Christopher Taylor
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_GASNET)
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/gasnet_base.hpp>
#include <hpx/modules/parcelport_mailbox.hpp>
#include <hpx/modules/type_support.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#endif
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <vector>
#endif

// Only the smp conduit performs puts in issue order (they are local memcpy's).
// On every network conduit two puts to one target may complete in any order,
// even within a single NBI access region, so the credit word must not be put
// before the data has completed at the target.
#if !defined(GASNET_CONDUIT_SMP)
#define HPX_GASNET_TWO_PHASE_CREDIT
#endif

namespace hpx::parcelset::policies::gasnet {

    // What mailbox::mailbox_array needs of GASNet-EX.
    //
    // The mailbox is carved out of the front of the registered segment of each
    // PE.  There is no symmetric heap: the base addresses of the segments
    // differ, they were collected in gasnet_environment::init().
    //
    //   - GASNet RDMA lands inbound puts directly in our registered segment, so
    //     the counters are read with plain local loads, nothing has to be
    //     progressed before (the receiver polls GASNet regularly, see
    //     mailbox_policy).
    //   - GASNet does not order two puts to the same target, not even inside
    //     one NBI access region.  On every conduit except smp the put of the
    //     produced counter is therefore issued only after the puts of the data
    //     have completed (see send_ready()).
    //   - One batch per destination and one returned credit per source are in
    //     flight at a time.
    //   - What a PE sends to itself is copied locally.
    class mailbox_transport
    {
        using environment = hpx::util::gasnet_environment;

    public:
        static constexpr char const* name = "gasnet";
        static constexpr bool report_stalls = true;

        // per-PE fingerprint for the comparison of the settings
        static constexpr std::size_t scratch_bytes(std::size_t num_pes) noexcept
        {
            return environment::scratch_bytes(num_pes);
        }

        // every page is returned at once
        static constexpr std::size_t credit_batch(std::size_t) noexcept
        {
            return 1;
        }

        // The memory was attached by gasnet_environment::init().  It is zeroed
        // here, the barrier in do_run() (see parcelport_gasnet.cpp) guarantees
        // that no peer writes to it before every PE has done that.
        unsigned char* allocate(mailbox::mailbox_layout const& layout)
        {
            std::size_t const bytes = layout.bytes();
            HPX_ASSERT(bytes ==
                environment::symmetric_bytes(
                    layout.num_pes, layout.slots, layout.mtu));
            if (environment::segment_addr() == nullptr ||
                bytes > environment::segment_size())
            {
                HPX_THROW_EXCEPTION(hpx::error::out_of_memory,
                    "gasnet::mailbox_transport::allocate",
                    "mailbox carve of {} bytes does not fit the registered "
                    "segment ({} bytes) on PE {}",
                    bytes, environment::segment_size(), layout.my_pe);
            }

            my_pe_ = layout.my_pe;
            base_ = static_cast<unsigned char*>(environment::segment_addr());
            bytes_ = bytes;

            send_events_.assign(layout.num_pes, GEX_EVENT_INVALID);
            credit_put_events_.assign(layout.num_pes, GEX_EVENT_INVALID);
            credit_put_raddr_.assign(layout.num_pes, nullptr);
            credit_pending_.assign(layout.num_pes, 0);
            credit_events_.assign(layout.num_pes, GEX_EVENT_INVALID);
            send_credit_src_.assign(layout.num_pes, 0u);
            recv_credit_src_.assign(layout.num_pes, 0u);

            std::memset(base_, 0, bytes);
            return base_;
        }

        // Remote address on 'rank' of a pointer that lies inside our carve of
        // the registered segment: every PE carved the same layout at offset 0
        // of its own segment.
        void* remote_ptr(std::size_t rank, void const* local) const noexcept
        {
            HPX_ASSERT(local >= base_ && local < base_ + bytes_);
            return static_cast<unsigned char*>(environment::remote_segment_addr(
                       static_cast<int>(rank))) +
                (static_cast<unsigned char const*>(local) - base_);
        }

        // inbound puts arrive without our help
        static constexpr void progress() noexcept {}
        static constexpr void progress_probe(std::size_t) noexcept {}
        static constexpr void progress_to(std::size_t) noexcept {}

        // True when the single outstanding batch to dst (if any) has completed
        // locally, i.e. its tx pages may be staged again; false while it is
        // still in flight.  Never blocks; the event is consumed on completion.
        // Always true for self-sends.
        bool send_ready(std::size_t const dst) noexcept
        {
#if defined(HPX_GASNET_TWO_PHASE_CREDIT)
            // Two-step publish: the credit word may only be put once the
            // data has completed remotely, and the next batch may only be
            // staged once the credit word (read by the put engine) is out.
            if (!completed(credit_put_events_[dst]))
            {
                return false;
            }
            if (credit_pending_[dst])
            {
                if (!completed(send_events_[dst]))
                {
                    return false;
                }
                credit_pending_[dst] = 0;
                credit_put_events_[dst] =
                    environment::put_uint32_nb(static_cast<int>(dst),
                        credit_put_raddr_[dst], &send_credit_src_[dst]);
                return false;
            }
#endif
            return completed(send_events_[dst]);
        }

        // Collects the pages of a batch, they are issued together.
        class batch
        {
        public:
            static constexpr std::size_t max_pages = 64;

            batch(mailbox_transport& transport, std::size_t dst) noexcept
              : transport_(transport)
              , dst_(dst)
            {
            }

            void put_page(std::size_t const k, unsigned char* const to,
                unsigned char const* const from,
                std::size_t const count) noexcept
            {
                HPX_ASSERT(k < max_pages);
                if (dst_ == transport_.my_pe_)
                {
                    std::memcpy(to, from, count);
                    return;
                }
                raddr_[k] = transport_.remote_ptr(dst_, to);
                laddr_[k] = from;
                counts_[k] = count;
            }

            void publish(std::size_t const n, std::uint32_t* const counter,
                std::uint32_t const value) noexcept
            {
                // no pages if only the counter changes (mailbox_array::close)
                HPX_ASSERT(n <= max_pages);
                if (dst_ == transport_.my_pe_)
                {
                    std::atomic_ref<std::uint32_t>(*counter).store(
                        value, std::memory_order_release);
                    return;
                }

                void* const rcredit = transport_.remote_ptr(dst_, counter);
                // staging writes must be visible before the put engine reads
                // them
                hpx::atomic_thread_fence(std::memory_order_release);
                transport_.send_credit_src_[dst_] = value;
#if defined(HPX_GASNET_TWO_PHASE_CREDIT)
                transport_.send_events_[dst_] = environment::put_batch_nb(
                    static_cast<int>(dst_), n, raddr_, laddr_, counts_);
                transport_.credit_put_raddr_[dst_] = rcredit;
                transport_.credit_pending_[dst_] = 1;
#else
                transport_.send_events_[dst_] =
                    environment::put_batch_and_credit_nb(static_cast<int>(dst_),
                        n, raddr_, laddr_, counts_, rcredit,
                        &transport_.send_credit_src_[dst_]);
#endif
            }

        private:
            mailbox_transport& transport_;
            std::size_t dst_;
            void* raddr_[max_pages];
            void const* laddr_[max_pages];
            std::size_t counts_[max_pages];
        };

        // True when the single outstanding credit returned to src (if any) has
        // been performed there.  Never blocks; the event is consumed on
        // completion.  Callers MUST keep a source single-flighted while polling
        // (receiver_connection waits in its 'reaping_credit' state); two
        // threads polling the same src would race on the event slot.
        bool credit_ready(std::size_t const src) noexcept
        {
            return completed(credit_events_[src]);
        }

        void put_credit(std::size_t const src, std::uint32_t* const counter,
            std::uint32_t const value) noexcept
        {
            if (src == my_pe_)
            {
                std::atomic_ref<std::uint32_t>(*counter).store(
                    value, std::memory_order_release);
                return;
            }

            HPX_ASSERT(credit_events_[src] == GEX_EVENT_INVALID);
            // our reads of the landing page must complete before the credit put
            // frees the slot
            hpx::atomic_thread_fence(std::memory_order_release);
            recv_credit_src_[src] = value;
            credit_events_[src] =
                environment::put_uint32_nb(static_cast<int>(src),
                    remote_ptr(src, counter), &recv_credit_src_[src]);
        }

        void describe(
            std::size_t pe, char* buffer, std::size_t size) const noexcept
        {
            std::snprintf(buffer, size,
                " | send_ev=%d credit_ev=%d credit_pending=%d credit_put_ev=%d",
                send_events_[pe] != GEX_EVENT_INVALID,
                credit_events_[pe] != GEX_EVENT_INVALID,
                static_cast<int>(credit_pending_[pe]),
                credit_put_events_[pe] != GEX_EVENT_INVALID);
        }

    private:
        static bool completed(gex_Event_t& event) noexcept
        {
            if (event != GEX_EVENT_INVALID)
            {
                if (!environment::poll_event(event))
                {
                    return false;
                }
                event = GEX_EVENT_INVALID;
            }
            return true;
        }

        std::size_t my_pe_ = 0;
        unsigned char* base_ = nullptr;
        std::size_t bytes_ = 0;

        // the data of the batch in flight, per destination
        std::vector<gex_Event_t> send_events_;
        // all conduits but smp: the credit word is published in a second
        // step, after the data event has completed (puts are not ordered)
        std::vector<gex_Event_t> credit_put_events_;
        std::vector<void*> credit_put_raddr_;
        std::vector<unsigned char> credit_pending_;
        // the returned credit in flight, per source
        std::vector<gex_Event_t> credit_events_;
        // the words the puts of the counters read, until they have completed
        std::vector<std::uint32_t> send_credit_src_;
        std::vector<std::uint32_t> recv_credit_src_;
    };

    using mailbox_array = mailbox::mailbox_array<mailbox_transport>;
}    // namespace hpx::parcelset::policies::gasnet

#endif
