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

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#endif
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <utility>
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

    // TX/RX page-arena + per-pair 64-bit credit-word protocol
    //
    // ONE carve of the local GASNet registered segment holds everything:
    //     scratch  : npes * 4             (per-PE fingerprint, uniformity check;
    //                                      first, as its position must not
    //                                      depend on the compared settings)
    //     tx       : npes * num slots * mtu   (my outbound staging/scratch pages)
    //     rx       : npes * num slots * mtu   (my shared inbound landing pages)
    //     produced : npes * npes * 4      (uint32, low-32 of per-pair word)
    //     consumed : npes * npes * 4      (uint32, high-32 of per-pair word)
    //   -> one 64-bit credit per (sender i, receiver j): low32 = produced,
    //      high32 = consumed.  Payload lives in the tx/rx page pools which
    //      are O(npes * SLOTS) and linear in the number of PEs; the npes^2
    //      credit words are tiny 4-byte words (no npes^2 page grid).
    //
    // Every PE carves the same byte count off the front of its own segment
    // (offset 0), so a remote target for a given local offset is simply
    // remote_segment_addr(rank) + offset.  Per-PE segment base addresses are
    // collected once in gasnet_environment::init() via
    // gex_EP_QueryBoundSegmentNB() and exposed through
    // gasnet_environment::remote_segment_addr().  There is no symmetric
    // heap: all RMA addresses are derived from the segment-base table.
    //
    // Slot-writer ownership (avoids torn writes):
    //     produced[i*npes+j] written by sender (tx) i onto j;  receiver j reads
    //                                                     its own copy locally
    //     consumed[i*npes+j] written by receiver (rx) j onto i; sender i reads
    //                                                     its own copy locally
    //   -> each 32-bit half has a single writer; a plain (relaxed) atomic load
    //      on the reading side and a GASNet RMA put on the writing side.
    //
    // Transport rule (mirrors the validated OpenSHMEM harness):
    //   - each side reads its associated counter locally (relaxed load)
    //   - each side writes the peer's counter via GASNet RMA put
    //   - GASNet does not order two puts to the same target, not even
    //     inside one NBI access region.  On every conduit except smp (where a
    //     put is a local memcpy) the produced-credit put is therefore issued
    //     only after the data puts have completed (see send_ready()), so the
    //     credit becomes visible at the receiver only after the data page has
    //     been performed there.
    //   - GASNet RDMA lands inbound puts directly in our registered segment,
    //     so no delivery-push (the openshmem design's remote atomic_fetch)
    //     is needed and counter reads are plain local loads.  This removes
    //     two remote round-trips per probe.
    //
    // Receiver j's landing page for a page written by sender i lives in j's
    // shared rx pool at offset (i*SLOTS + (p % SLOTS)) * mtu.  Each sender is
    // assigned its own SLOTS-sized slot range, so concurrent senders never
    // reuse the same landing slot (per-destination single-flight, which the
    // parcelport enforces via the sender's per-destination reservation, keeps
    // this safe).
    //
    // The local mirror counters are atomic: with several threads driving
    // progress (one io_service driver per arena plus any HPX thread that runs
    // the background-works callback), the arena scan may read a source's
    // consumed mirror while the thread delivering that source's pages writes
    // it.  Relaxed ordering suffices, they are local-only watermarks used to
    // derive slot indices and to decide "published vs consumed".
    //
    // One MTU-sized page == one chunk (message_header + payload), matching
    // how sender_connection stages a chunk into an mtu slot.

    class HPX_EXPORT mailbox_array
    {
    public:
        // Max number of source PEs probed per receive-scan pass, exactly as
        // in the openshmem mailbox: the scan window slides over the arena (one
        // source per call, the same rotation that guarantees fairness).  With
        // GASNet the probe is a single local load (no remote fetch), so the
        // window chiefly bounds the per-pass loop length at large n.
        static constexpr std::size_t default_probe_window = 8;

        // Period (in cumulative back-pressure polls) between the stall
        // tripwire lines emitted by the credit and region waiters.  A healthy
        // transport never approaches 2^20 returns that found the window full
        // or an NB operation still in flight; sustained emission indicates the
        // peer is draining slowly or a credit word was lost (the latter would
        // otherwise surface only as the do_stop() 30s abort).
        static constexpr std::uint64_t stall_warn_interval =
            static_cast<std::uint64_t>(1) << 20;

        // Per-PE registered-segment footprint in bytes for a given geometry
        // (identical on every PE by construction): two O(npes*slots*mtu)
        // page pools plus two O(npes^2) 32-bit credit matrices and one
        // O(npes) fingerprint scratch region, i.e.
        //
        //   2 * npes * slots * mtu + 2 * npes^2 * 4 + npes * 4 bytes
        //
        // (the last term rounded up to 64).
        //
        // With the defaults (slots=8, mtu=64 KiB, the smallest automatic
        // value) the footprint is ~1 MiB per added PE, so a 1024-PE run
        // occupies ~1 GiB of registered memory.
        // The constructor asserts the carve fits the segment attached in
        // hpx::util::gasnet_environment::init().
        static constexpr std::size_t symmetric_bytes(
            std::size_t npes, std::size_t slots, std::size_t mtu) noexcept
        {
            return hpx::util::gasnet_environment::symmetric_bytes(
                npes, slots, mtu);
        }

        mailbox_array() = default;

        mailbox_array(std::size_t num_pes, std::size_t my_pe, std::size_t mtu,
            std::size_t slots_per_dst, bool checksum = true,
            std::size_t probe_window = default_probe_window)
          : num_pes_(num_pes)
          , my_pe_(my_pe)
          , mtu_(mtu)
          , slots_per_dst_(slots_per_dst)
          , checksum_(checksum)
          , probe_window_(probe_window)
        {
            HPX_ASSERT(slots_per_dst_ > 0);
            HPX_ASSERT(num_pes_ > 0);
            HPX_ASSERT(my_pe_ < num_pes_);

            // The chunk protocol prepends message_header to every page, so an
            // mtu at or below the header size would wrap available_payload_
            // huge in sender_connection::prepare() and overflow the staging
            // page; an mtu that is not a multiple of 4 also misaligns the
            // credit matrices' uint32 words (UB on strict-alignment hosts).
            // The default (64 KiB) trivially satisfies both; this sanity check
            // catches hand-rolled hpx.parcel.gasnet.mtu values at launch.
            HPX_ASSERT(mtu_ > mailbox::header_size && mtu_ % 4 == 0);

            std::size_t const bytes =
                symmetric_bytes(num_pes_, slots_per_dst_, mtu_);

            // The mailbox is carved out of the front of the local GASNet
            // registered segment attached during hpx::util::gasnet_environment::init().
            // Every PE carves the same byte count at offset 0, so remote RMA
            // targets are derived by adding a local offset to the peer's
            // segment base address.
            if (hpx::util::gasnet_environment::segment_addr() == nullptr ||
                bytes > hpx::util::gasnet_environment::segment_size())
            {
                HPX_THROW_EXCEPTION(hpx::error::out_of_memory,
                    "gasnet::mailbox_array::mailbox_array",
                    "mailbox carve of " + std::to_string(bytes) +
                        " bytes does not fit the registered segment (" +
                        std::to_string(
                            hpx::util::gasnet_environment::segment_size()) +
                        " bytes) on PE " + std::to_string(my_pe_));
            }

            unsigned char* base = static_cast<unsigned char*>(
                hpx::util::gasnet_environment::segment_addr());
            base_ = base;
            carved_bytes_ = bytes;

            std::size_t const pages = num_pes_ * slots_per_dst_ * mtu_;
            scratch_beg_ = reinterpret_cast<std::uint32_t*>(base);
            tx_beg_ =
                base + hpx::util::gasnet_environment::scratch_bytes(num_pes_);
            tx_end_ = tx_beg_ + pages;
            rx_beg_ = tx_end_;
            rx_end_ = rx_beg_ + pages;
            produced_beg_ = reinterpret_cast<std::uint32_t*>(rx_end_);
            produced_end_ = produced_beg_ + num_pes_ * num_pes_;
            consumed_beg_ = produced_end_;
            consumed_end_ = consumed_beg_ + num_pes_ * num_pes_;

            // Zeroed produced/consumed = correct monotonic start state (0
            // pages produced/consumed).  tx/rx pages are always fully staged
            // before use, but a deterministic, zeroed carve keeps debug runs
            // reproducible.  The memset is purely local; the do_run() barrier
            // (see parcelport_gasnet.cpp) guarantees no peer can begin putting
            // into our rx pages or credit words before every PE has finished
            // this zeroing.  (This replaces the shmem_barrier_all() the
            // openshmem counterpart placed in its constructor, which cannot be
            // reproduced here because C++ construction is not a collective
            // operation in GASNet.)
            std::memset(base, 0, bytes);

            // Local-only mirror counters.  produced_locals_[dst] = how many
            // pages I have published to dst, consumed_locals_[src] = how many
            // pages I have consumed from src.  These persist across
            // send()/receive_() calls; the remote copies of our own counters
            // are updated by RMA writes from the peer, not by our stores, so
            // the local mirrors track the values we communicate.
            produced_locals_ = new std::atomic<std::uint32_t>[num_pes_];
            consumed_locals_ = new std::atomic<std::uint32_t>[num_pes_];
            scan_rotate_ = new std::atomic<std::uint32_t>[num_pes_];
            for (std::size_t i = 0; i < num_pes_; ++i)
            {
                produced_locals_[i].store(0, std::memory_order_relaxed);
                consumed_locals_[i].store(0, std::memory_order_relaxed);
                scan_rotate_[i].store(0, std::memory_order_relaxed);
            }

            // Non-blocking RMA transport state: one event slot per dst/src
            // (single outstanding region in each direction), one durable
            // 32-bit credit source word per direction (the async puts read it
            // after send_batch()/try_receive_() return), and the stall
            // tripwire counters.
            send_events_.assign(num_pes_, GEX_EVENT_INVALID);
            credit_put_events_.assign(num_pes_, GEX_EVENT_INVALID);
            credit_put_raddr_.assign(num_pes_, nullptr);
            credit_pending_.assign(num_pes_, 0);
            credit_events_.assign(num_pes_, GEX_EVENT_INVALID);
            send_credit_src_.assign(num_pes_, 0u);
            recv_credit_src_.assign(num_pes_, 0u);
            send_stall_.assign(num_pes_, 0u);
            recv_stall_.assign(num_pes_, 0u);
        }

        ~mailbox_array()
        {
            delete[] produced_locals_;
            delete[] consumed_locals_;
            delete[] scan_rotate_;
        }

        mailbox_array(mailbox_array const&) = delete;
        mailbox_array& operator=(mailbox_array const&) = delete;

        mailbox_array(mailbox_array&& other) noexcept
          : base_(other.base_)
          , carved_bytes_(other.carved_bytes_)
          , tx_beg_(other.tx_beg_)
          , tx_end_(other.tx_end_)
          , rx_beg_(other.rx_beg_)
          , rx_end_(other.rx_end_)
          , produced_beg_(other.produced_beg_)
          , produced_end_(other.produced_end_)
          , consumed_beg_(other.consumed_beg_)
          , consumed_end_(other.consumed_end_)
          , scratch_beg_(other.scratch_beg_)
          , produced_locals_(other.produced_locals_)
          , consumed_locals_(other.consumed_locals_)
          , scan_rotate_(other.scan_rotate_)
          , num_pes_(other.num_pes_)
          , my_pe_(other.my_pe_)
          , mtu_(other.mtu_)
          , slots_per_dst_(other.slots_per_dst_)
          , checksum_(other.checksum_)
          , probe_window_(other.probe_window_)
          , send_events_(std::move(other.send_events_))
          , credit_put_events_(std::move(other.credit_put_events_))
          , credit_put_raddr_(std::move(other.credit_put_raddr_))
          , credit_pending_(std::move(other.credit_pending_))
          , credit_events_(std::move(other.credit_events_))
          , send_credit_src_(std::move(other.send_credit_src_))
          , recv_credit_src_(std::move(other.recv_credit_src_))
          , send_stall_(std::move(other.send_stall_))
          , recv_stall_(std::move(other.recv_stall_))
        {
            other.base_ = nullptr;
            other.carved_bytes_ = 0;
            other.tx_beg_ = nullptr;
            other.tx_end_ = nullptr;
            other.rx_beg_ = nullptr;
            other.rx_end_ = nullptr;
            other.produced_beg_ = nullptr;
            other.produced_end_ = nullptr;
            other.consumed_beg_ = nullptr;
            other.consumed_end_ = nullptr;
            other.scratch_beg_ = nullptr;
            other.produced_locals_ = nullptr;
            other.consumed_locals_ = nullptr;
            other.scan_rotate_ = nullptr;
        }

        mailbox_array& operator=(mailbox_array&& other) noexcept
        {
            if (this != &other)
            {
                delete[] produced_locals_;
                delete[] consumed_locals_;
                delete[] scan_rotate_;
                base_ = other.base_;
                carved_bytes_ = other.carved_bytes_;
                tx_beg_ = other.tx_beg_;
                tx_end_ = other.tx_end_;
                rx_beg_ = other.rx_beg_;
                rx_end_ = other.rx_end_;
                produced_beg_ = other.produced_beg_;
                produced_end_ = other.produced_end_;
                consumed_beg_ = other.consumed_beg_;
                consumed_end_ = other.consumed_end_;
                scratch_beg_ = other.scratch_beg_;
                produced_locals_ = other.produced_locals_;
                consumed_locals_ = other.consumed_locals_;
                scan_rotate_ = other.scan_rotate_;
                num_pes_ = other.num_pes_;
                my_pe_ = other.my_pe_;
                mtu_ = other.mtu_;
                slots_per_dst_ = other.slots_per_dst_;
                checksum_ = other.checksum_;
                probe_window_ = other.probe_window_;
                send_events_ = std::move(other.send_events_);
                credit_put_events_ = std::move(other.credit_put_events_);
                credit_put_raddr_ = std::move(other.credit_put_raddr_);
                credit_pending_ = std::move(other.credit_pending_);
                credit_events_ = std::move(other.credit_events_);
                send_credit_src_ = std::move(other.send_credit_src_);
                recv_credit_src_ = std::move(other.recv_credit_src_);
                send_stall_ = std::move(other.send_stall_);
                recv_stall_ = std::move(other.recv_stall_);
                other.base_ = nullptr;
                other.carved_bytes_ = 0;
                other.tx_beg_ = nullptr;
                other.tx_end_ = nullptr;
                other.rx_beg_ = nullptr;
                other.rx_end_ = nullptr;
                other.produced_beg_ = nullptr;
                other.produced_end_ = nullptr;
                other.consumed_beg_ = nullptr;
                other.consumed_end_ = nullptr;
                other.scratch_beg_ = nullptr;
                other.produced_locals_ = nullptr;
                other.consumed_locals_ = nullptr;
                other.scan_rotate_ = nullptr;
            }
            return *this;
        }

        // Remote address on 'rank' of a pointer that lies inside our carve of
        // the registered segment: every PE carved the same layout at offset 0
        // of its own segment, so the offset identifies the target byte on the
        // peer.  All RMA destinations (rx pages, peer-owned parts of the
        // credit words, fingerprint words) are computed this way; GASNet
        // requires remote put/get targets to live inside the peer's segment.
        void* remote_ptr(std::size_t rank, void const* local) const noexcept
        {
            HPX_ASSERT(local >= base_ && local < base_ + carved_bytes_);
            return static_cast<unsigned char*>(
                       hpx::util::gasnet_environment::remote_segment_addr(
                           static_cast<int>(rank))) +
                (static_cast<unsigned char const*>(local) - base_);
        }

        unsigned char* scratch_beg() const noexcept
        {
            return reinterpret_cast<unsigned char*>(scratch_beg_);
        }

        // checksum + sequence guard over received pages.  Disable only when the
        // checksum pass shows up in profiling; turning it off removes the
        // corruption tripwire.  Must be identical on every PE, like slots and
        // mtu.
        bool checksum_enabled() const noexcept
        {
            return checksum_;
        }

        // Total number of pages transferred so far (published + consumed),
        // summed over the local mirrors.  Only used by do_stop() to tell a
        // slow-but-moving drain from a stalled one: every successful
        // send_batch()/try_receive_() increments exactly one of the two arrays,
        // so a changing sum proves transport activity regardless of how many
        // (or which) connections are queued.  Cheap: two relaxed loads per PE.
        std::uint64_t transfer_count() const noexcept
        {
            std::uint64_t total = 0;
            for (std::size_t i = 0; i < num_pes_; ++i)
            {
                total += produced_locals_[i].load(std::memory_order_relaxed);
                total += consumed_locals_[i].load(std::memory_order_relaxed);
            }
            return total;
        }

        // Non-blocking scan of the source arena owned by 'arena_idx'.  With
        // 'arena_cnt' concurrent scanners each thread polls only its own
        // disjoint range of source PEs [lo, hi).  Returns the index of the
        // first PE in this arena that has at least one page we have not yet
        // consumed, or -1 if none.
        //
        // Each probe is a single local relaxed load of src's produced counter
        // (produced_beg_[src*npes+my_pe]): GASNet RDMA leaves the sender's
        // put of the data page *and* that counter directly in our registered
        // segment, so no remote read is needed to "pull" delivery, the bytes
        // are already visible.  This is the GASNet counterpart of the
        // openshmem code's shmem_uint32_atomic_fetch ping-pong, and it costs
        // zero remote round-trips.
        int try_detect_pe_notification(
            std::size_t arena_idx = 0, std::size_t arena_cnt = 0) const noexcept
        {
            if (arena_cnt == 0)
            {
                arena_cnt = 1;
            }

            std::size_t const lo = (num_pes_ * arena_idx) / arena_cnt;
            std::size_t const hi = (num_pes_ * (arena_idx + 1)) / arena_cnt;
            std::size_t const width = hi - lo;
            if (width == 0)
            {
                return -1;
            }

            std::size_t const window =
                probe_window_ == 0 ? width : (std::min) (width, probe_window_);

            // Rotate the scan start point so no single (lowest-index) ready
            // source can hog this arena.  A fixed low-to-high scan always
            // returns the lowest index, so on every PE the busiest low-index
            // peer (typically the AGAS console, PE 0) gets served
            // exclusively: higher-index sources are never probed and their
            // sender windows fill, so with 3+ localities bootstrap deadlocks.
            // Resuming just past the last served source guarantees every
            // ready source is probed within 'width' consecutive calls.
            std::size_t const slot =
                arena_idx < num_pes_ ? arena_idx : num_pes_ - 1;
            std::size_t start = lo +
                (scan_rotate_[slot].fetch_add(1, std::memory_order_relaxed) %
                    width);

            for (std::size_t k = 0; k < window; ++k)
            {
                std::size_t const src = lo + ((start - lo + k) % width);

                // Self is deliberately NOT skipped: send_batch()/try_receive_()
                // handle locality-to-self parcels with a local memcpy and local
                // credit stores, and the receiver's per-arena scan must detect
                // them or self-sent parcels (common during bootstrap) are never
                // drained and the empty stalls.
                std::size_t const w = src * num_pes_ + my_pe_;

                // Acquire so a same-PE self-send's release-store of produced
                // is ordered after its data-page memcpy (weak-memory cores).
                // For a remote send the credit is put only after the data
                // has completed (see HPX_GASNET_TWO_PHASE_CREDIT; on smp the
                // data memcpy precedes a release fence), and the acquire
                // then orders our downstream reads of the landing page.
                std::uint32_t const produced =
                    std::atomic_ref<std::uint32_t>(produced_beg_[w])
                        .load(std::memory_order_acquire);
                std::uint32_t const consumed =
                    consumed_locals_[src].load(std::memory_order_relaxed);
                // Modular (wrap-safe) comparison: the 32-bit watermarks wrap
                // after 2^32 pages, so the raw ordering relation is unreliable
                // after a wrap, but the signed difference is exact because
                // credit gating keeps the pages-in-flight count well below
                // 2^32.  Nonzero == at least one published-but-undrained page.
                if ((produced - consumed) != 0)
                {
                    return static_cast<int>(src);
                }
            }
            return -1;
        }

        // True when the single outstanding data+credit access region to
        // dst_pe (if any) has locally completed, i.e. the TX slot for dst_pe
        // may be restaged and the next region issued; false while the
        // previous region is still in flight.  Polls the stored event via
        // gasnet_environment::poll_event(), which never blocks; the event is
        // consumed on completion.  Always true for self-sends, which issue no
        // region.  Callers MUST re-check this before staging a new page into
        // a TX slot whose event is not yet complete (mandatory when
        // slots_per_dst_ == 1, where every chunk restages the same page).
        bool send_ready(std::size_t const dst_pe) noexcept
        {
#if defined(HPX_GASNET_TWO_PHASE_CREDIT)
            // Two-step publish: the credit word may only be put once the
            // data has completed remotely, and the next batch may only be
            // staged once the credit word (read by the put engine) is out.
            gex_Event_t& cev = credit_put_events_[dst_pe];
            if (cev != GEX_EVENT_INVALID)
            {
                if (!hpx::util::gasnet_environment::poll_event(cev))
                {
                    return false;
                }
                cev = GEX_EVENT_INVALID;
            }
            if (credit_pending_[dst_pe])
            {
                gex_Event_t& dev = send_events_[dst_pe];
                if (dev != GEX_EVENT_INVALID &&
                    !hpx::util::gasnet_environment::poll_event(dev))
                {
                    return false;
                }
                dev = GEX_EVENT_INVALID;
                credit_pending_[dst_pe] = 0;
                cev = hpx::util::gasnet_environment::put_uint32_nb(
                    static_cast<int>(dst_pe), credit_put_raddr_[dst_pe],
                    &send_credit_src_[dst_pe]);
                return false;
            }
#endif
            gex_Event_t& ev = send_events_[dst_pe];
            if (ev == GEX_EVENT_INVALID)
            {
                return true;
            }
            if (!hpx::util::gasnet_environment::poll_event(ev))
            {
                return false;
            }
            ev = GEX_EVENT_INVALID;
            return true;
        }

        // True when the single outstanding credit-return access region to
        // src_pe (if any) has locally completed, i.e. the drained page's
        // credit word has been performed at src_pe and the rx slot may be
        // overwritten by the next page from that source.  Polls the stored
        // event via gasnet_environment::poll_event(), which never blocks; the
        // event is consumed on completion.  Always true for self-sends, which
        // store the credit locally and issue no region.  Callers MUST keep a
        // source single-flighted while polling (receiver_connection waits in
        // its 'reaping_credit' state); two threads polling the same src would
        // race on the event slot.
        bool credit_ready(std::size_t const src_pe) noexcept
        {
            gex_Event_t& ev = credit_events_[src_pe];
            if (ev == GEX_EVENT_INVALID)
            {
                return true;
            }
            if (!hpx::util::gasnet_environment::poll_event(ev))
            {
                return false;
            }
            ev = GEX_EVENT_INVALID;
            return true;
        }

        // ---- batched send -------------------------------------------------
        // Maximum pages per batch (stack arrays in send_batch()).
        static constexpr std::size_t max_batch = 64;

        // Pages that can be sent to dst_pe right now: 0 if the previous
        // access region to dst has not completed locally yet (tx pages and
        // the credit word are still being read) or the credit window is
        // full.  A batch of k <= send_credits() pages is staged into the k
        // consecutive tx slots after the current 'produced' (tx_page_at) and
        // issued with one access region (send_batch): k data puts plus one
        // credit word.
        std::size_t send_credits(std::size_t const dst_pe) noexcept
        {
            if (!send_ready(dst_pe))
            {
                note_send_stall(dst_pe);
                return 0;
            }
            std::size_t const w = my_pe_ * num_pes_ + dst_pe;
            std::uint32_t const produced =
                produced_locals_[dst_pe].load(std::memory_order_relaxed);
            std::uint32_t const consumed = (dst_pe == my_pe_) ?
                consumed_locals_[dst_pe].load(std::memory_order_acquire) :
                std::atomic_ref<std::uint32_t>(consumed_beg_[w])
                    .load(std::memory_order_acquire);
            int const in_flight = static_cast<int>(produced - consumed);
            if (in_flight >= static_cast<int>(slots_per_dst_))
            {
                note_send_stall(dst_pe);
                return 0;
            }
            return (
                std::min) (slots_per_dst_ - static_cast<std::size_t>(in_flight),
                max_batch);
        }

        unsigned char* tx_page_at(
            std::size_t const dst_pe, std::size_t const k) const noexcept
        {
            std::size_t const slot =
                (produced_locals_[dst_pe].load(std::memory_order_relaxed) + k) %
                slots_per_dst_;
            return tx_beg_ + (dst_pe * slots_per_dst_ + slot) * mtu_;
        }

        // Issue the n pages previously staged with tx_page_at(); counts[k] is
        // the number of bytes of page k.
        void send_batch(std::size_t const dst_pe, std::size_t const n,
            std::size_t const* counts) noexcept
        {
            HPX_ASSERT(n >= 1 && n <= max_batch);
            std::size_t const w = my_pe_ * num_pes_ + dst_pe;
            std::uint32_t const produced =
                produced_locals_[dst_pe].load(std::memory_order_relaxed);
            std::uint32_t const new_produced =
                produced + static_cast<std::uint32_t>(n);

            if (dst_pe == my_pe_)
            {
                // Self-send: local copies and a local release-store of the
                // counter (no GASNet traffic, no region event).
                for (std::size_t k = 0; k < n; ++k)
                {
                    std::size_t const slot = (produced + k) % slots_per_dst_;
                    std::memcpy(
                        rx_beg_ + (my_pe_ * slots_per_dst_ + slot) * mtu_,
                        tx_page_at(dst_pe, k), counts[k]);
                }
                std::atomic_ref<std::uint32_t>(produced_beg_[w])
                    .store(new_produced, std::memory_order_release);
                produced_locals_[dst_pe].store(
                    new_produced, std::memory_order_release);
                return;
            }

            void* raddr[max_batch];
            void const* laddr[max_batch];
            for (std::size_t k = 0; k < n; ++k)
            {
                std::size_t const slot = (produced + k) % slots_per_dst_;
                raddr[k] = remote_ptr(
                    dst_pe, rx_beg_ + (my_pe_ * slots_per_dst_ + slot) * mtu_);
                laddr[k] = tx_page_at(dst_pe, k);
            }
            void* const rcredit = remote_ptr(dst_pe, &produced_beg_[w]);
            // staging writes must be visible before the put engine reads them
            std::atomic_thread_fence(std::memory_order_release);
            send_credit_src_[dst_pe] = new_produced;
#if defined(HPX_GASNET_TWO_PHASE_CREDIT)
            send_events_[dst_pe] = hpx::util::gasnet_environment::put_batch_nb(
                static_cast<int>(dst_pe), n, raddr, laddr, counts);
            credit_put_raddr_[dst_pe] = rcredit;
            credit_pending_[dst_pe] = 1;
#else
            send_events_[dst_pe] =
                hpx::util::gasnet_environment::put_batch_and_credit_nb(
                    static_cast<int>(dst_pe), n, raddr, laddr, counts, rcredit,
                    &send_credit_src_[dst_pe]);
#endif
            produced_locals_[dst_pe].store(
                new_produced, std::memory_order_relaxed);
        }

        // Collects the pages of a batch, they are issued together.
        class page_batch
        {
        public:
            page_batch(mailbox_array& mailboxes, std::size_t dst_pe) noexcept
              : mailboxes_(mailboxes)
              , dst_pe_(dst_pe)
            {
            }

            // page k (see tx_page_at()) was staged, count bytes of it are used
            void put_page(std::size_t const k, std::size_t const count) noexcept
            {
                HPX_ASSERT(k < max_batch);
                counts_[k] = count;
            }

            // make the n pages visible to the receiver
            void publish(std::size_t const n) noexcept
            {
                mailboxes_.send_batch(dst_pe_, n, counts_);
            }

        private:
            mailbox_array& mailboxes_;
            std::size_t dst_pe_;
            std::size_t counts_[max_batch];
        };

        // True while src has published a page that we have not drained yet.
        // Only meaningful (stable) for a caller that holds the per-source
        // receive reservation, since draining is what advances 'consumed'.
        bool page_ready(std::size_t const src) const noexcept
        {
            std::uint32_t const produced = std::atomic_ref<std::uint32_t>(
                produced_beg_[src * num_pes_ + my_pe_])
                                               .load(std::memory_order_acquire);
            std::uint32_t const consumed =
                consumed_locals_[src].load(std::memory_order_relaxed);
            return produced != consumed;
        }

        // Diagnostic: print the per-peer page counters and in-flight region
        // events (used when do_stop() gives up waiting for the transport).
        void dump_state() const noexcept
        {
            for (std::size_t pe = 0; pe < num_pes_; ++pe)
            {
                std::uint32_t const out_credit =
                    std::atomic_ref<std::uint32_t>(
                        consumed_beg_[my_pe_ * num_pes_ + pe])
                        .load(std::memory_order_acquire);
                std::uint32_t const in_produced =
                    std::atomic_ref<std::uint32_t>(
                        produced_beg_[pe * num_pes_ + my_pe_])
                        .load(std::memory_order_acquire);
                std::fprintf(stderr,
                    "gasnet: PE %zu peer %zu: sent=%u peer_consumed=%u | "
                    "peer_produced=%u consumed=%u | send_ev=%d credit_ev=%d "
                    "credit_pending=%d credit_put_ev=%d\n",
                    my_pe_, pe, produced_locals_[pe].load(), out_credit,
                    in_produced, consumed_locals_[pe].load(),
                    send_events_[pe] != GEX_EVENT_INVALID,
                    credit_events_[pe] != GEX_EVENT_INVALID,
                    static_cast<int>(credit_pending_[pe]),
                    credit_put_events_[pe] != GEX_EVENT_INVALID);
            }
        }

        // Zero-copy receive, step 1: if src has published its next page and
        // the previous credit-return region to src has completed, return a
        // pointer to the page in our rx ring (valid until release_page(src)),
        // else nullptr.  Lets the receiver validate and copy the payload
        // straight to its final place instead of staging the whole page.
        unsigned char const* peek_page(std::size_t const src_pe) noexcept
        {
            // Single outstanding credit-return region per source: the credit
            // word returned for a drained page must reach src before we drain
            // the next one (see try_receive_ history).  No region is in flight
            // for self-sends.
            gex_Event_t& cev = credit_events_[src_pe];
            if (cev != GEX_EVENT_INVALID)
            {
                if (!hpx::util::gasnet_environment::poll_event(cev))
                {
                    note_recv_stall(src_pe);
                    return nullptr;
                }
                cev = GEX_EVENT_INVALID;
            }

            std::size_t const w = src_pe * num_pes_ + my_pe_;
            std::uint32_t const consumed =
                consumed_locals_[src_pe].load(std::memory_order_relaxed);
            std::uint32_t const produced =
                std::atomic_ref<std::uint32_t>(produced_beg_[w])
                    .load(std::memory_order_acquire);
            if (produced == consumed)
            {
                return nullptr;    // not ready: requeue and retry later
            }
            std::size_t const slot = consumed % slots_per_dst_;
            return rx_beg_ + (src_pe * slots_per_dst_ + slot) * mtu_;
        }

        // Zero-copy receive, step 2: return the credit for the page returned
        // by peek_page() so src may reuse the slot.  The page must not be
        // touched afterwards.
        void release_page(std::size_t const src_pe) noexcept
        {
            std::size_t const w = src_pe * num_pes_ + my_pe_;
            std::uint32_t const consumed =
                consumed_locals_[src_pe].load(std::memory_order_relaxed);

            if (src_pe == my_pe_)
            {
                std::atomic_ref<std::uint32_t>(consumed_beg_[w])
                    .store(consumed + 1, std::memory_order_release);
            }
            else
            {
                // our reads of the landing page must complete before the
                // credit put frees the slot
                std::atomic_thread_fence(std::memory_order_release);
                recv_credit_src_[src_pe] = consumed + 1;
                credit_events_[src_pe] =
                    hpx::util::gasnet_environment::put_uint32_nb(
                        static_cast<int>(src_pe),
                        remote_ptr(src_pe, &consumed_beg_[w]),
                        &recv_credit_src_[src_pe]);
            }
            consumed_locals_[src_pe].store(
                consumed + 1, std::memory_order_release);    // update mirror
        }

        // release_page() returns every credit itself
        static constexpr void flush_credits(std::size_t) noexcept {}

        constexpr std::size_t mtu() const noexcept
        {
            return mtu_;
        }

        constexpr std::size_t num_pes() const noexcept
        {
            return num_pes_;
        }

        constexpr std::size_t my_pe() const noexcept
        {
            return my_pe_;
        }

        // Monotonically increasing per-PE message identifier.  Every parcel
        // (message) gets a fresh id, which the receiver uses to cross-check
        // that the chunks it collects all belong to one message.
        std::uint64_t next_message_id() noexcept
        {
            return message_sequence_.fetch_add(1, std::memory_order_relaxed) +
                1;
        }

    private:
        // Stall tripwire: emit a diagnostic line every stall_warn_interval
        // cumulative back-pressure returns on a given (pair, direction), and
        // keep counting.  A single credit put lost to the network would
        // otherwise stall that pair forever, surfacing only as the do_stop()
        // 30s abort at shutdown.
        void note_send_stall(std::size_t const dst_pe) noexcept
        {
            if (++send_stall_[dst_pe] >= stall_warn_interval)
            {
                send_stall_[dst_pe] = 0;
                std::fprintf(stderr,
                    "gasnet::mailbox_array: PE %zu has had %llu back-pressure "
                    "polls (window full or NB region in flight) to PE %zu\n",
                    my_pe_,
                    static_cast<unsigned long long>(stall_warn_interval),
                    dst_pe);
            }
        }

        void note_recv_stall(std::size_t const src_pe) noexcept
        {
            if (++recv_stall_[src_pe] >= stall_warn_interval)
            {
                recv_stall_[src_pe] = 0;
                std::fprintf(stderr,
                    "gasnet::mailbox_array: PE %zu has had %llu back-pressure "
                    "polls (credit-return region in flight) from PE %zu\n",
                    my_pe_,
                    static_cast<unsigned long long>(stall_warn_interval),
                    src_pe);
            }
        }

        unsigned char* base_ = nullptr;
        std::size_t carved_bytes_ = 0;

        unsigned char* tx_beg_ = nullptr;
        unsigned char* tx_end_ = nullptr;
        unsigned char* rx_beg_ = nullptr;
        unsigned char* rx_end_ = nullptr;
        std::uint32_t* produced_beg_ = nullptr;
        std::uint32_t* produced_end_ = nullptr;
        std::uint32_t* consumed_beg_ = nullptr;
        std::uint32_t* consumed_end_ = nullptr;
        std::uint32_t* scratch_beg_ = nullptr;
        std::atomic<std::uint32_t>* produced_locals_ = nullptr;
        std::atomic<std::uint32_t>* consumed_locals_ = nullptr;
        mutable std::atomic<std::uint32_t>* scan_rotate_ = nullptr;

        std::size_t num_pes_ = 0;
        std::size_t my_pe_ = 0;
        std::size_t mtu_ = 0;
        std::size_t slots_per_dst_ = 0;
        bool checksum_ = true;
        std::size_t probe_window_ = default_probe_window;

        // Per-destination / per-source non-blocking RMA state:
        //   send_events_   : completion event of the single outstanding
        //                    data+credit access region per dst (GEX_EVENT_INVALID
        //                    when none); send_ready() reaps it.
        //   credit_events_ : completion event of the single outstanding
        //                    credit-return region per src.
        //   send_credit_src_ / recv_credit_src_: durable 32-bit words the
        //                    async puts read as their credit source, kept
        //                    alive until the region event completes.
        //   send_stall_ / recv_stall_: cumulative back-pressure counters
        //                    feeding the stall tripwire warnings.
        std::vector<gex_Event_t> send_events_;
        // all conduits but smp: the credit word is published in a second
        // step, after the data event has completed (puts are not ordered)
        std::vector<gex_Event_t> credit_put_events_;
        std::vector<void*> credit_put_raddr_;
        std::vector<unsigned char> credit_pending_;
        std::vector<gex_Event_t> credit_events_;
        std::vector<std::uint32_t> send_credit_src_;
        std::vector<std::uint32_t> recv_credit_src_;
        std::vector<std::uint64_t> send_stall_;
        std::vector<std::uint64_t> recv_stall_;

        std::atomic<std::uint64_t> message_sequence_{0};
    };
}    // namespace hpx::parcelset::policies::gasnet

#endif
