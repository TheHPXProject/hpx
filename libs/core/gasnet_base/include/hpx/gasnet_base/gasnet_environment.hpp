//  Copyright (c) 2023-2026 Christopher Taylor
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if (defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_GASNET)) ||   \
    defined(HPX_HAVE_MODULE_GASNET_BASE)

#include <hpx/gasnet_base/gasnet.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/synchronization.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::util {

    // Wrapper around the GASNet-EX client lifetime and the registered
    // segment shared by every locality, plus the small set of RMA
    // primitives the gasnet parcelport builds on.
    //
    // All RMA helpers funnel through gex_RMA_* on the primordial team
    // created by gex_Client_Init().  GASNet does not order two puts to the
    // same target, so the parcelport publishes the credit word that makes a
    // data page visible only after the data put has completed (except on the
    // smp conduit, where a put is a local memcpy).
    struct HPX_CORE_EXPORT gasnet_environment
    {
        static bool check_gasnet_environment(runtime_configuration const& cfg);

        static void init(int* argc, char*** argv, runtime_configuration& cfg);
        static void finalize() noexcept;

        // Number of in-flight pages per (sender, receiver) pair, and the
        // geometry of the mailbox the parcelport carves out of the segment.
        // The segment attached in init() is sized from these, so that the
        // parcelport does not pin more memory than its mailbox needs.
        static constexpr std::size_t default_slots_per_dst = 8;

        static std::size_t slots(runtime_configuration const& cfg);
        static std::size_t mtu(runtime_configuration const& cfg,
            std::size_t num_pes, std::size_t slots);

        // Smallest page size that can be configured.
        static constexpr std::size_t min_mtu = 4096;

        // Bytes of the scratch row (one word per PE), rounded up to keep the
        // pages after it aligned to cache lines.
        static constexpr std::size_t scratch_bytes(std::size_t npes) noexcept
        {
            return (npes * sizeof(std::uint32_t) + 63) / 64 * 64;
        }

        // Bytes of the mailbox: the scratch row, tx and rx page rings, and
        // the produced and consumed credit matrices.
        static constexpr std::size_t symmetric_bytes(
            std::size_t npes, std::size_t slots, std::size_t mtu) noexcept
        {
            return scratch_bytes(npes) + 2 * npes * slots * mtu +
                2 * npes * npes * sizeof(std::uint32_t);
        }

        // Returns the bytes the mailbox needs with the given settings. Throws
        // on every locality if the settings of any locality are invalid or
        // need more memory than is available there. Collective: all localities
        // have to call this.
        static std::size_t check_settings(runtime_configuration const& cfg);

        static bool enabled() noexcept;
        static bool has_called_init() noexcept;

        static int rank() noexcept;
        static int size() noexcept;

        static std::string get_processor_name();

        // GESNet-EX objects handed back by gex_Client_Init().
        static gex_Client_t client() noexcept;
        static gex_EP_t ep() noexcept;
        static gex_TM_t tm() noexcept;

        // The single registered segment attached on every locality in
        // init().  Its base address and size are identical in *semantics* on
        // every PE (the same carve is applied at offset 0 on each PE), but
        // the base addresses generally differ between locality address
        // spaces.  Remote RMA targets are computed as
        // remote_segment_addr(rank) + local_offset.
        static gex_Segment_t segment() noexcept;
        static void* segment_addr() noexcept;
        static std::size_t segment_size() noexcept;

        // Largest size (bytes) gex_Segment_Attach() accepts on this runtime
        // (the attached segment is smaller, see init()).
        static std::size_t max_local_segment_size() noexcept;

        // Base address of the segment attached by 'rank' in that rank's own
        // address space (queried once during init() via
        // gex_EP_QueryBoundSegmentNB()).  May be nullptr if unavailable.
        static void* remote_segment_addr(int rank) noexcept;

        // Collective barrier (gex_Coll_BarrierNB + gex_Event_Wait) over the
        // primordial team.
        static void barrier() noexcept;

        // RMA: blocking put of 'nbytes' from local 'laddr' to remote
        // 'raddr' on 'rank'.
        static void put(
            int rank, void* raddr, void const* laddr, std::size_t nbytes);

        // RMA: blocking get of 'nbytes' from remote 'raddr' on 'rank' into
        // local 'laddr'.
        static void get(
            int rank, void* laddr, void const* raddr, std::size_t nbytes);

        // Data-only batch of n pages, non-blocking: the caller publishes the
        // credit with put_uint32_nb() once the returned event has completed.
        // Needed on every conduit that does not order two puts to the same
        // target, i.e. all but smp.  All 'laddr' pages must stay untouched
        // until the returned event completes.
        static gex_Event_t put_batch_nb(int rank, std::size_t n,
            void* const* raddr, void const* const* laddr,
            std::size_t const* nbytes);

        // n data puts followed by the 4-byte credit word, all in one NBI
        // access region.  Only valid where puts are performed in issue order
        // (smp conduit).  All 'laddr' pages and 'credit_laddr' must stay
        // untouched until the returned event completes.
        static gex_Event_t put_batch_and_credit_nb(int rank, std::size_t n,
            void* const* raddr, void const* const* laddr,
            std::size_t const* nbytes, void* credit_raddr,
            void const* credit_laddr);

        // Non-blocking 4-byte put (the receiver's credit-return path).
        // Returns the put's local-completion event; 'laddr' must keep its
        // value until poll_event() reports the event complete.
        static gex_Event_t put_uint32_nb(
            int rank, void* raddr, void const* laddr);

        // Blocking 4-byte put (used off the transport progress path).
        static void put_uint32(int rank, void* raddr, std::uint32_t value);

        // Non-blocking completion probe for the events returned by the
        // non-blocking puts above.  Returns true once the operation has
        // completed (the event is then consumed), false while it is still in
        // flight.  Never blocks.
        static bool poll_event(gex_Event_t ev) noexcept;

        // Drive the conduit's network progress.  Needed on conduits where
        // remote RMA is serviced by active messages (e.g. mpi-conduit across
        // nodes): a PE that only scans its local segment must still poll.
        static void poll() noexcept;

        using mutex_type = hpx::spinlock;
        using scoped_lock = std::unique_lock<mutex_type>;

    private:
        static mutex_type mtx_;

        static bool enabled_;
        static bool has_called_init_;

        static gex_Client_t client_;
        static gex_EP_t ep_;
        static gex_TM_t tm_;
        static gex_Segment_t segment_;
        static void* segment_addr_;
        static std::size_t segment_size_;
        static std::vector<void*> remote_segment_addrs_;
        static std::size_t max_local_segment_size_;
    };
}    // namespace hpx::util

#include <hpx/config/warnings_suffix.hpp>

#else

#include <hpx/modules/runtime_configuration.hpp>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::util {
    struct HPX_CORE_EXPORT gasnet_environment
    {
        static bool check_gasnet_environment(runtime_configuration const& cfg);
    };
}    // namespace hpx::util

#include <hpx/config/warnings_suffix.hpp>

#endif
