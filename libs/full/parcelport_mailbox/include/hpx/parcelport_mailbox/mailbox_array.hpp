//  Copyright (c) 2023-2026 Christopher Taylor
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The rings of pages and the counters of the mailbox parcelports (GASNet-EX,
// OpenSHMEM).

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parcelport_mailbox/membership.hpp>
#include <hpx/parcelport_mailbox/message_page.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#include <bit>
#endif
#include <cstddef>
#include <cstdint>
#include <cstdio>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#include <utility>
#include <vector>
#endif

namespace hpx::parcelset::policies::mailbox {

    // Max number of source PEs probed per receive-scan pass. The scan window
    // moves on by its own size with each call, see
    // try_detect_pe_notification().
    inline constexpr std::size_t default_probe_window = 8;

    // Where things are in the memory of a PE, the same on every PE:
    //     scratch  : space for the transport, comes first as its position must
    //                not depend on the settings
    //     tx       : npes * slots * mtu   (my outbound staging pages), only
    //                if the transport needs them here, see shared_tx
    //     rx       : npes * slots * mtu   (my inbound landing pages)
    //     produced : npes * npes * 4      (uint32)
    //     consumed : npes * npes * 4      (uint32)
    struct mailbox_layout
    {
        std::size_t num_pes = 0;
        std::size_t my_pe = 0;
        std::size_t slots = 1;
        std::size_t mtu = 0;
        std::size_t scratch_bytes = 0;

        // Whether the pages a message is staged in before it is sent are in
        // this memory. Only the sender reads them, so they need to be here
        // only if the transport can't send from other memory. Without them
        // the memory is half as large, which matters where it is scarce.
        bool shared_tx = true;

        // the pages of one of the two rings
        constexpr std::size_t ring_bytes() const noexcept
        {
            return num_pes * slots * mtu;
        }
        constexpr std::size_t tx_offset() const noexcept
        {
            return scratch_bytes;
        }
        constexpr std::size_t rx_offset() const noexcept
        {
            return tx_offset() + (shared_tx ? ring_bytes() : 0);
        }
        constexpr std::size_t produced_offset() const noexcept
        {
            return rx_offset() + ring_bytes();
        }
        constexpr std::size_t consumed_offset() const noexcept
        {
            return produced_offset() +
                num_pes * num_pes * sizeof(std::uint32_t);
        }
        constexpr std::size_t bytes() const noexcept
        {
            return consumed_offset() +
                num_pes * num_pes * sizeof(std::uint32_t);
        }
    };

    // TX/RX page rings and a pair of counters for each pair of PEs. The pages
    // are linear in the number of PEs, only the 4-byte counters are quadratic.
    //
    // Slot-writer ownership (avoids torn writes):
    //     produced[i*npes+j] written by sender i onto j, receiver j reads its
    //                        own copy locally
    //     consumed[i*npes+j] written by receiver j onto i, sender i reads its
    //                        own copy locally
    //   -> each counter has a single writer.
    //
    // Receiver j's landing page for page p written by sender i lives in j's rx
    // ring at (i*slots + (p % slots)) * mtu.  Each sender has its own slots,
    // so concurrent senders never use the same landing page. The sender allows
    // only one message at a time for each destination, the receiver only one
    // for each source.
    //
    // The counters are free-running 32-bit values that wrap. The number of
    // slots is a power of two, so the slot of a page stays consecutive across
    // the wrap.
    //
    // The local mirrors of the counters are atomic as several threads may drive
    // progress: the scan of one thread may read the mirror of a source while
    // another one receives from it.
    //
    // A transport may send from memory the other PEs can't reach, it then says
    // so with 'static constexpr bool private_tx = true;'. The staging pages
    // are then allocated here instead of in the memory of the transport. A
    // transport without it keeps them in its memory.
    //
    // A transport that writes a page from several pieces of any memory, and
    // has read them when it returns, says so with
    // 'static constexpr bool direct_tx = true;'. Its batch then has
    // put_words(k, to, words, n) instead of put_page: it writes n aligned
    // words to the address to in page k, and has read them when it returns.
    // The pages aren't staged at all, there are no staging pages: the page
    // batch writes a page from its pieces with put_page_words.
    //
    // A transport whose PEs may join a running application, leave it or die
    // says so with 'static constexpr bool dynamic_membership = true;'. The
    // mailbox then keeps the state of each peer (see membership.hpp), and
    // only members are reached through it. Its allocate() gets the
    // membership as well, allocate(layout, membership), and changes the
    // states as it learns about its peers. It also tells, for a peer that
    // leaves or has gone:
    //  - finished(pe): the peer has sent all it will send (it leaves, and
    //    what it has published is read before it is gone);
    //  - stopped(pe): the run of the peer can't write into this PE's memory
    //    anymore (its process has ended, a new run of it has started, or it
    //    has finished and writes nothing but what the transport ignores).
    //    The counters of a gone peer are reset only then: a write of the
    //    old run that arrives later would change what its next run starts
    //    from. That HPX has disconnected a locality doesn't tell this.
    // A transport without it has all PEs from start to end, and nothing is
    // kept or checked.
    namespace detail {

        template <typename Transport>
        using private_tx_t = decltype(Transport::private_tx);

        template <typename Transport>
        constexpr bool private_tx() noexcept
        {
            if constexpr (hpx::util::is_detected_v<private_tx_t, Transport>)
            {
                return Transport::private_tx;
            }
            else
            {
                return false;
            }
        }

        template <typename Transport>
        using direct_tx_t = decltype(Transport::direct_tx);

        template <typename Transport>
        constexpr bool direct_tx() noexcept
        {
            if constexpr (hpx::util::is_detected_v<direct_tx_t, Transport>)
            {
                return Transport::direct_tx;
            }
            else
            {
                return false;
            }
        }

        template <typename Transport>
        using dynamic_membership_t = decltype(Transport::dynamic_membership);

        template <typename Transport>
        constexpr bool dynamic_membership() noexcept
        {
            if constexpr (hpx::util::is_detected_v<dynamic_membership_t,
                              Transport>)
            {
                return Transport::dynamic_membership;
            }
            else
            {
                return false;
            }
        }
    }    // namespace detail

    // The transport does everything that depends on the communication library.
    // See the documentation of this module for what it has to provide. The
    // addresses it gets are those in the memory of this PE, the same place in
    // the memory of the other PE is meant.
    template <typename Transport>
    class mailbox_array
    {
    public:
        using transport_type = Transport;

        // the pages are written from their pieces, see detail::direct_tx
        static constexpr bool direct_tx = detail::direct_tx<Transport>();

        // peers come and go, see detail::dynamic_membership
        static constexpr bool dynamic_membership =
            detail::dynamic_membership<Transport>();
        using membership_type = membership<dynamic_membership>;

        // Period (in polls that found the window full or an operation still in
        // flight) between the diagnostic lines about a stalled peer.  A healthy
        // transport never gets there; sustained emission indicates that the
        // peer is draining slowly or that a counter was lost.
        static constexpr std::uint64_t stall_warn_interval =
            static_cast<std::uint64_t>(1) << 20;

        // a mailbox that isn't used, of a parcelport that is not enabled
        mailbox_array() = default;

        // Collective if allocating memory is collective for the transport; args
        // are the arguments of its constructor
        template <typename... Args>
        mailbox_array(std::size_t num_pes, std::size_t my_pe, std::size_t mtu,
            std::size_t slots, bool checksum, std::size_t probe_window,
            Args&&... args)
          : layout_{num_pes, my_pe, slots, mtu,
                Transport::scratch_bytes(num_pes),
                !detail::private_tx<Transport>() &&
                    !detail::direct_tx<Transport>()}
          , checksum_(checksum)
          , probe_window_(probe_window)
          , membership_(num_pes, my_pe)
          , transport_(HPX_FORWARD(Args, args)...)
        {
            HPX_ASSERT(my_pe < num_pes);
            HPX_ASSERT(std::has_single_bit(slots));

            // A page written from its pieces is written up to the end of its
            // last word (put_page_words), so it has to end at a word: the mtu
            // comes from the settings, so this is checked in every build. It
            // comes before the assertion below, which a multiple of 8 meets,
            // so that a wrong setting gives this exception in every build.
            if constexpr (direct_tx)
            {
                if (mtu % sizeof(std::uint64_t) != 0)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "mailbox_array::mailbox_array",
                        "the page size (mtu) of a transport that writes "
                        "pages from their pieces has to be a multiple of 8 "
                        "bytes, it is {}",
                        mtu);
                }
            }

            // a page has to hold more than its header, and the counters after
            // the pages have to be aligned
            HPX_ASSERT(mtu > header_size && mtu % 4 == 0);

            produced_locals_ =
                std::make_unique<std::atomic<std::uint32_t>[]>(num_pes);
            consumed_locals_ =
                std::make_unique<std::atomic<std::uint32_t>[]>(num_pes);
            scan_rotate_ =
                std::make_unique<std::atomic<std::uint32_t>[]>(num_pes);
            published_locals_.resize(num_pes);
            if constexpr (Transport::report_stalls)
            {
                send_stall_.resize(num_pes);
                recv_stall_.resize(num_pes);
            }

            // zeroed memory is the correct start state (nothing was produced
            // or consumed). A transport whose peers come and go learns about
            // them while it allocates (e.g. by greeting the peers that are
            // running), and later: it gets the membership to keep. It is
            // destroyed before the membership, see the order of the members.
            if constexpr (dynamic_membership)
            {
                base_ = transport_.allocate(layout_, membership_);
            }
            else
            {
                base_ = transport_.allocate(layout_);
            }
            if (layout_.shared_tx)
            {
                tx_beg_ = base_ + layout_.tx_offset();
            }
            else if constexpr (!direct_tx)
            {
                // the pages are written before they are read, they need not
                // be zeroed
                private_tx_.reset(new unsigned char[layout_.ring_bytes()]);
                tx_beg_ = private_tx_.get();
            }
            if constexpr (direct_tx)
            {
                tx_words_.resize(num_pes);
            }
            rx_beg_ = base_ + layout_.rx_offset();

            // put_words writes aligned words. The landing pages follow each
            // other at multiples of the mtu, a multiple of 8 (see above), so
            // they are all aligned if the first one is. Where that one is
            // depends on the memory of the transport and on its scratch
            // space, which no setting can fix, so it is checked here, before
            // anything is written to it.
            if constexpr (direct_tx)
            {
                if (reinterpret_cast<std::uintptr_t>(rx_beg_) %
                        sizeof(std::uint64_t) !=
                    0)
                {
                    HPX_THROW_EXCEPTION(hpx::error::internal_server_error,
                        "mailbox_array::mailbox_array",
                        "the landing pages of transport {} have to be "
                        "aligned at 8 bytes for it to write pages from their "
                        "pieces, its memory and its {} bytes of scratch "
                        "space leave them at an offset of {}",
                        Transport::name, layout_.scratch_bytes,
                        reinterpret_cast<std::uintptr_t>(rx_beg_) %
                            sizeof(std::uint64_t));
                }
            }

            // the counters are aligned, see mailbox_layout
            void* const produced = base_ + layout_.produced_offset();
            void* const consumed = base_ + layout_.consumed_offset();
            produced_beg_ = static_cast<std::uint32_t*>(produced);
            consumed_beg_ = static_cast<std::uint32_t*>(consumed);
        }

        ~mailbox_array() = default;

        mailbox_array(mailbox_array const&) = delete;
        mailbox_array(mailbox_array&&) = delete;
        mailbox_array& operator=(mailbox_array const&) = delete;
        mailbox_array& operator=(mailbox_array&&) = delete;

        Transport& transport() noexcept
        {
            return transport_;
        }
        Transport const& transport() const noexcept
        {
            return transport_;
        }

        unsigned char* scratch() const noexcept
        {
            return base_;
        }

        // Checksum guard over received pages.  Must be identical on every PE,
        // like slots and mtu.
        bool checksum_enabled() const noexcept
        {
            return checksum_;
        }

        // Total number of pages transferred so far (published + consumed).
        // Only used at shutdown to tell a slow drain from a stalled one.
        std::uint64_t transfer_count() const noexcept
        {
            std::uint64_t total = 0;
            for (std::size_t i = 0; i != num_pes(); ++i)
            {
                total += produced_locals_[i].load(std::memory_order_relaxed);
                total += consumed_locals_[i].load(std::memory_order_relaxed);
            }
            return total;
        }

        // Non-blocking scan of the source arena owned by 'arena_idx'.  With
        // 'arena_cnt' concurrent scanners each thread polls only its own
        // disjoint range of source PEs [lo, hi).  Returns a PE in this arena
        // that has at least one page we have not yet consumed, or -1 if none.
        int try_detect_pe_notification(
            std::size_t arena_idx = 0, std::size_t arena_cnt = 0) const noexcept
        {
            if (arena_cnt == 0)
            {
                arena_cnt = 1;
            }

            std::size_t const lo = (num_pes() * arena_idx) / arena_cnt;
            std::size_t const hi = (num_pes() * (arena_idx + 1)) / arena_cnt;
            std::size_t const width = hi - lo;
            if (width == 0)
            {
                return -1;
            }

            std::size_t const window =
                probe_window_ == 0 ? width : (std::min) (width, probe_window_);

            // Rotate the start of the scan so no single ready source can hog
            // this arena.  A fixed low-to-high scan serves the busiest
            // low-index peer (typically the AGAS console, PE 0) exclusively,
            // the windows of the others fill, and with 3+ localities bootstrap
            // deadlocks.  The start moves on by a whole window: consecutive
            // passes look at the next sources, so every source is looked at
            // within ceil(width / window) passes (moving on by one source
            // took up to width - window + 1 passes).
            std::size_t const slot = (std::min) (arena_idx, num_pes() - 1);
            std::size_t const start =
                scan_rotate_[slot].fetch_add(static_cast<std::uint32_t>(window),
                    std::memory_order_relaxed) %
                width;

            transport_.progress();

            for (std::size_t k = 0; k != window; ++k)
            {
                // This PE is scanned too: a parcel a locality sends to itself
                // goes through its own rx ring like any other.
                std::size_t const src = lo + (start + k) % width;
                transport_.progress_probe(src);

                // The counters of a peer that is gone may still say that
                // pages are waiting: nothing is received from it anymore
                // (always reachable without dynamic membership).
                if (membership_.reachable(src) && page_published(src))
                {
                    return static_cast<int>(src);
                }
            }
            return -1;
        }

        // True while src has published a page that we have not drained yet.
        // Only stable for a caller holding the per-source receive reservation,
        // since draining is what advances 'consumed'.
        bool page_ready(std::size_t const src) const noexcept
        {
            transport_.progress_to(src);
            return page_published(src);
        }

        // ---- sending ------------------------------------------------------
        // True if the transport doesn't need the pages of the last batch to dst
        // anymore. Never blocks. Only for a caller holding the reservation of
        // the destination.
        bool send_ready(std::size_t const dst) noexcept
        {
            return transport_.send_ready(dst);
        }

        // Pages that can be sent to dst right now, 0 if none.  A batch of k
        // pages is staged into the k consecutive tx slots following the current
        // 'produced' (tx_page_at()) and sent with a page_batch.  A slot is
        // reused only once the receiver has consumed the page previously sent
        // from it.
        std::size_t send_credits(std::size_t const dst) noexcept
        {
            if (!send_ready(dst))
            {
                note_stall(send_stall_, dst, "sending to");
                return 0;
            }

            std::uint32_t in_flight = pages_in_flight(dst);
            if (in_flight >= layout_.slots)
            {
                transport_.progress_to(dst);    // deliver dst's consumed
                in_flight = pages_in_flight(dst);
                if (in_flight >= layout_.slots)
                {
                    note_stall(send_stall_, dst, "sending to");
                    return 0;
                }
            }
            return (std::min) (layout_.slots - in_flight,
                Transport::batch::max_pages);
        }

        unsigned char* tx_page_at(
            std::size_t const dst, std::size_t const k) const noexcept
        {
            static_assert(!direct_tx, "there are no staging pages");
            return page_at(tx_beg_, dst,
                produced_locals_[dst].load(std::memory_order_relaxed) +
                    static_cast<std::uint32_t>(k));
        }

        // Sends the pages of a batch, not more than send_credits().
        class page_batch
        {
        public:
            page_batch(mailbox_array& mailboxes, std::size_t dst) noexcept
              : mailboxes_(mailboxes)
              , dst_(dst)
              , produced_(mailboxes.produced_locals_[dst].load(
                    std::memory_order_relaxed))
              , batch_(mailboxes.transport_, dst)
            {
            }

            // page k (see tx_page_at()) was staged, count bytes of it are used
            void put_page(std::size_t const k, std::size_t const count) noexcept
            {
                static_assert(!direct_tx, "the pages aren't staged");
                HPX_ASSERT(count <= mailboxes_.mtu());
                std::uint32_t const page =
                    produced_ + static_cast<std::uint32_t>(k);
                batch_.put_page(k,
                    mailboxes_.page_at(
                        mailboxes_.rx_beg_, mailboxes_.my_pe(), page),
                    mailboxes_.page_at(mailboxes_.tx_beg_, dst_, page), count);
            }

            // page k is written from the header and the pieces of the
            // payload, in one pass, with the checksum if it is enabled (see
            // put_page_words); the pieces have been read when this returns
            void put_pieces(std::size_t const k, message_header const& header,
                page_piece const* pieces, std::size_t const num_pieces) noexcept
            {
                static_assert(direct_tx, "the pages are staged");
                std::uint32_t const page =
                    produced_ + static_cast<std::uint32_t>(k);
                unsigned char* const to = mailboxes_.page_at(
                    mailboxes_.rx_beg_, mailboxes_.my_pe(), page);
                [[maybe_unused]] std::size_t const count = put_page_words(
                    header, pieces, num_pieces, mailboxes_.checksum_enabled(),
                    mailboxes_.tx_words_[dst_],
                    [&](std::size_t const offset, std::uint64_t const* words,
                        std::size_t const n) {
                        HPX_ASSERT((offset + n) * sizeof(std::uint64_t) <=
                            mailboxes_.mtu());
                        batch_.put_words(
                            k, to + offset * sizeof(std::uint64_t), words, n);
                    });
                HPX_ASSERT(count <= mailboxes_.mtu());
            }

            // make the n pages visible to the receiver
            void publish(std::size_t const n) noexcept
            {
                std::uint32_t const produced =
                    produced_ + static_cast<std::uint32_t>(n);
                batch_.publish(n,
                    &mailboxes_.produced_beg_[mailboxes_.my_pe() *
                            mailboxes_.num_pes() +
                        dst_],
                    produced);
                mailboxes_.produced_locals_[dst_].store(
                    produced, std::memory_order_release);
            }

        private:
            mailbox_array& mailboxes_;
            std::size_t dst_;
            std::uint32_t produced_;
            typename Transport::batch batch_;
        };

        // Tell dst that nothing follows the pages published so far, although
        // a message isn't complete. This needs no credit: dst may have stopped
        // reading, its ring is full then. Only for a caller holding the
        // reservation of the destination, once send_ready() is true (an earlier
        // batch must not overwrite this), and nothing may be sent to dst
        // afterwards.
        void close(std::size_t const dst) noexcept
        {
            typename Transport::batch batch(transport_, dst);
            batch.publish(0, &produced_beg_[my_pe() * num_pes() + dst],
                produced_locals_[dst].load(std::memory_order_relaxed) +
                    closed_offset);
        }

        // ---- receiving ----------------------------------------------------
        // True if src has closed its stream (see close()) and all of its pages
        // were read: the rest of a message never comes.
        bool closed(std::size_t const src) const noexcept
        {
            return pages_ahead(src) == closed_offset;
        }

        // True if the last credit returned to src is not in flight anymore.
        // Never blocks. Only for a caller holding the reservation of the source.
        bool credit_ready(std::size_t const src) noexcept
        {
            return transport_.credit_ready(src);
        }

        // Zero-copy receive, step 1: if src has published its next page, return
        // a pointer to it in our rx ring (valid until release_page(src)), else
        // nullptr.  Lets the receiver validate and copy the payload straight to
        // its final place instead of staging the whole page.
        unsigned char const* peek_page(std::size_t const src) noexcept
        {
            // the credit returned last has to reach src before the next one
            if (!credit_ready(src))
            {
                note_stall(recv_stall_, src, "returning pages to");
                return nullptr;
            }

            if (!page_published(src))
            {
                transport_.progress_to(src);    // deliver src's produced
                if (!page_published(src))
                {
                    return nullptr;    // not ready: requeue and retry later
                }
            }
            return page_at(rx_beg_, src,
                consumed_locals_[src].load(std::memory_order_relaxed));
        }

        // Zero-copy receive, step 2: give the page returned by peek_page()
        // back.  The page must not be touched afterwards.  The local counter
        // advances immediately, so the next peek_page() sees the next slot. The
        // sender is told once Transport::credit_batch() pages have come
        // together, or by flush_credits().
        void release_page(std::size_t const src) noexcept
        {
            std::uint32_t const consumed =
                consumed_locals_[src].load(std::memory_order_relaxed) + 1;
            consumed_locals_[src].store(consumed, std::memory_order_release);
            if (consumed - published_locals_[src] >=
                Transport::credit_batch(layout_.slots))
            {
                flush_credits(src);
            }
        }

        // Tell src about all pages released so far (no-op if it knows already,
        // or if it is gone: its memory may not be there anymore, see
        // membership::reachable).
        void flush_credits(std::size_t const src) noexcept
        {
            std::uint32_t const consumed =
                consumed_locals_[src].load(std::memory_order_relaxed);
            if (consumed != published_locals_[src] &&
                membership_.reachable(src))
            {
                published_locals_[src] = consumed;
                transport_.put_credit(
                    src, &consumed_beg_[src * num_pes() + my_pe()], consumed);
            }
        }

        // -------------------------------------------------------------------
        constexpr std::size_t mtu() const noexcept
        {
            return layout_.mtu;
        }

        constexpr std::size_t slots() const noexcept
        {
            return layout_.slots;
        }

        constexpr std::size_t num_pes() const noexcept
        {
            return layout_.num_pes;
        }

        constexpr std::size_t my_pe() const noexcept
        {
            return layout_.my_pe;
        }

        // Which peers messages are exchanged with. The transport changes the
        // states while it learns about its peers (e.g. in allocate(), where
        // the Blackhole parcelport greets the peers that are running).
        membership_type& get_membership() noexcept
        {
            return membership_;
        }
        membership_type const& get_membership() const noexcept
        {
            return membership_;
        }

        // Whether a peer that leaves has sent all it will send: the
        // transport tells (e.g. as the peer has entered its final barrier,
        // which it does once its last pages are published). Only for a
        // transport whose peers come and go.
        bool peer_finished(std::size_t const pe) noexcept
        {
            return transport_.finished(pe);
        }

        // Whether the run of a peer that is gone can't write into this
        // memory anymore: the transport tells (see stopped(pe) above). Only
        // for a transport whose peers come and go.
        bool peer_stopped(std::size_t const pe) noexcept
        {
            return transport_.stopped(pe);
        }

        // Whether every page that a peer has published has been read. Only
        // for a caller holding the receive reservation of it, so that no
        // message from it is being read meanwhile.
        bool received_all(std::size_t const src) noexcept
        {
            transport_.progress_to(src);    // deliver src's produced
            return !page_published(src);
        }

        // A new run of a peer starts with nothing produced or consumed, as
        // this one did: forget what was exchanged with the earlier run. The
        // local mirrors, and the two counters the earlier run wrote into
        // this memory (what it produced here, and what it consumed of what
        // was sent to it). The pages it left in the ring are found by their
        // counters only, so they are never read again. Only for a peer that
        // isn't reachable, and for a caller that holds both the send and the
        // receive reservation of it (see reset_gone_peers() in
        // peer_reset.hpp): nobody else uses these counters then. Its new
        // run hasn't been answered yet, so it hasn't written anything here.
        void reset_pair(std::size_t const pe) noexcept
        {
            HPX_ASSERT(pe != my_pe() && !membership_.reachable(pe));

            produced_locals_[pe].store(0, std::memory_order_relaxed);
            consumed_locals_[pe].store(0, std::memory_order_relaxed);
            published_locals_[pe] = 0;
            if constexpr (Transport::report_stalls)
            {
                send_stall_[pe] = 0;
                recv_stall_[pe] = 0;
            }
            std::atomic_ref<std::uint32_t>(
                produced_beg_[pe * num_pes() + my_pe()])
                .store(0, std::memory_order_relaxed);
            std::atomic_ref<std::uint32_t>(
                consumed_beg_[my_pe() * num_pes() + pe])
                .store(0, std::memory_order_relaxed);

            // before the peer is told that it may start (the change of its
            // state that follows is a release as well)
            std::atomic_thread_fence(std::memory_order_release);
        }

        // Every message gets a fresh id, which the receiver uses to check that
        // the pages it collects all belong to one message.
        std::uint64_t next_message_id() noexcept
        {
            return message_sequence_.fetch_add(1, std::memory_order_relaxed) +
                1;
        }

        // Diagnostic: print the counters of each peer and the state of the
        // transport (used when the shutdown gives up waiting).
        void dump_state() const noexcept
        {
            for (std::size_t pe = 0; pe != num_pes(); ++pe)
            {
                char state[128] = "";
                transport_.describe(pe, state, sizeof(state));
                std::uint32_t const ahead = pages_ahead(pe);
                bool const is_closed = ahead >= closed_offset &&
                    ahead <= closed_offset + layout_.slots;
                std::fprintf(stderr,
                    "%s: PE %zu peer %zu (%s): sent=%u peer_consumed=%u | "
                    "peer_produced=%u%s consumed=%u%s\n",
                    Transport::name, my_pe(), pe, name(membership_.state(pe)),
                    produced_locals_[pe].load(std::memory_order_relaxed),
                    load(consumed_beg_[my_pe() * num_pes() + pe]),
                    load(produced_beg_[pe * num_pes() + my_pe()]) -
                        (is_closed ? closed_offset : 0),
                    is_closed ? " (closed)" : "",
                    consumed_locals_[pe].load(std::memory_order_relaxed),
                    state);
            }
        }

    private:
        // The counters are written by other PEs (or the transport) behind the
        // compiler's back; the acquire orders the reads of the page behind a
        // published counter after it.
        static std::uint32_t load(std::uint32_t& counter) noexcept
        {
            return std::atomic_ref<std::uint32_t>(counter).load(
                std::memory_order_acquire);
        }

        unsigned char* page_at(unsigned char* ring, std::size_t pe,
            std::uint32_t page) const noexcept
        {
            return ring +
                (pe * layout_.slots + page % layout_.slots) * layout_.mtu;
        }

        // Added to 'produced' by close(). A sender is never ahead by more than
        // the slots otherwise, so this can't be mistaken for pages.
        static constexpr std::uint32_t closed_offset = std::uint32_t(1) << 30;

        // How far src is ahead of what was read here. The counters wrap, their
        // difference doesn't.
        std::uint32_t pages_ahead(std::size_t const src) const noexcept
        {
            std::uint32_t const produced =
                load(produced_beg_[src * num_pes() + my_pe()]);
            return produced -
                consumed_locals_[src].load(std::memory_order_relaxed);
        }

        // "produced is ahead of consumed" is the signed difference, not '>'.
        bool page_published(std::size_t const src) const noexcept
        {
            std::uint32_t const ahead = pages_ahead(src);
            return static_cast<std::int32_t>(ahead) > 0 &&
                ahead != closed_offset;
        }

        std::uint32_t pages_in_flight(std::size_t const dst) const noexcept
        {
            std::uint32_t const consumed = dst == my_pe() ?
                consumed_locals_[dst].load(std::memory_order_acquire) :
                load(consumed_beg_[my_pe() * num_pes() + dst]);
            return produced_locals_[dst].load(std::memory_order_relaxed) -
                consumed;
        }

        // A counter lost to the network would stall its pair of PEs forever,
        // which would otherwise surface only at shutdown.
        void note_stall([[maybe_unused]] std::vector<std::uint64_t>& stalls,
            [[maybe_unused]] std::size_t const pe,
            [[maybe_unused]] char const* what) const noexcept
        {
            if constexpr (Transport::report_stalls)
            {
                if (++stalls[pe] >= stall_warn_interval)
                {
                    stalls[pe] = 0;
                    std::fprintf(stderr,
                        "%s: PE %zu had to wait %llu times while %s PE %zu "
                        "(window full or operation in flight)\n",
                        Transport::name, my_pe(),
                        static_cast<unsigned long long>(stall_warn_interval),
                        what, pe);
                }
            }
        }

        mailbox_layout layout_;
        bool checksum_ = true;
        std::size_t probe_window_ = default_probe_window;

        unsigned char* base_ = nullptr;
        unsigned char* tx_beg_ = nullptr;    // in base_ or private_tx_
        unsigned char* rx_beg_ = nullptr;
        std::uint32_t* produced_beg_ = nullptr;
        std::uint32_t* consumed_beg_ = nullptr;

        // the staging pages if the transport sends from private memory
        std::unique_ptr<unsigned char[]> private_tx_;

        // The buffers put_page_words gathers words in for the pages to each
        // destination. One per destination, allocated once: a connection
        // lives for one message only, and a buffer on the stack of the
        // sending thread costs time (see word_buffer). Only used by the
        // thread that holds the reservation of the destination.
        std::vector<word_buffer> tx_words_;

        // Local mirrors (never remote): how many pages I have published to dst
        // and consumed from src
        std::unique_ptr<std::atomic<std::uint32_t>[]> produced_locals_;
        std::unique_ptr<std::atomic<std::uint32_t>[]> consumed_locals_;
        std::unique_ptr<std::atomic<std::uint32_t>[]> scan_rotate_;

        // The consumed count each source was told last.  Only touched by the
        // thread that holds the reservation of the source, as recv_stall_;
        // send_stall_ only with the reservation of the destination.
        std::vector<std::uint32_t> published_locals_;
        std::vector<std::uint64_t> send_stall_;
        std::vector<std::uint64_t> recv_stall_;

        std::atomic<std::uint64_t> message_sequence_{0};

        // before the transport: its constructor and allocate() may change it;
        // takes no space if every PE is a member from start to end
        HPX_NO_UNIQUE_ADDRESS membership_type membership_;

        Transport transport_;
    };
}    // namespace hpx::parcelset::policies::mailbox

#endif
