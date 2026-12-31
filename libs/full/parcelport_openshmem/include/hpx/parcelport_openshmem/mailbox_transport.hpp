//  Copyright (c) 2026 Christopher Taylor
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_OPENSHMEM)
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/parcelport_mailbox.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#endif
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <limits>
#include <string>
#include <vector>
#endif

#include <shmem.h>

namespace hpx::parcelset::policies::openshmem {

    // What mailbox::mailbox_array needs of OpenSHMEM. The mailbox is in the
    // symmetric heap, an address in it is valid for all PEs.
    class mailbox_transport
    {
    public:
        static constexpr char const* name = "openshmem";
        static constexpr bool report_stalls = false;

        // The pages are written from the pieces of a message, without
        // staging them: shmem_putmem has read its source when it returns.
        static constexpr bool direct_tx = true;

        // Default number of in-flight pages (chunks) allowed per
        // (sender,receiver) pair before the sender must wait for consumed slots
        static constexpr std::size_t default_slots_per_dst = 8;

        // Smallest page size that can be configured.
        static constexpr std::size_t min_mtu = 4096;

        // Expected size (bytes) of the OpenSHMEM symmetric data segment the
        // job was launched with.
        static constexpr std::size_t default_symmetric_memory_size = 1u << 28;

        // Throws if the mailbox for the given geometry can't be allocated,
        // returns the size of the symmetric heap. The settings may differ
        // between the PEs: call this before anything collective.
        static std::size_t check_geometry(std::size_t num_pes,
            std::size_t slots_per_dst, std::size_t mtu,
            std::size_t symmetric_memory_size)
        {
            // the size must not overflow; half of the address space leaves ample
            // room for the rows besides the pages
            if (mtu > (std::numeric_limits<std::size_t>::max)() / 4 / num_pes /
                    slots_per_dst)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "openshmem::mailbox_transport::check_geometry",
                    "hpx.parcel.openshmem.slots ({}) and "
                    "hpx.parcel.openshmem.mtu ({}) are too large",
                    slots_per_dst, mtu);
            }

            // nor must the credit matrices, they take at most another quarter
            // of the address space
            if (num_pes > (std::numeric_limits<std::size_t>::max)() / 4 /
                    (2 * sizeof(std::uint32_t)) / num_pes)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "openshmem::mailbox_transport::check_geometry",
                    "the OpenSHMEM parcelport can't address the memory needed "
                    "for {} localities",
                    num_pes);
            }

            // the pages aren't staged (direct_tx): no staging ring
            mailbox::mailbox_layout const layout{
                num_pes, 0, slots_per_dst, mtu, 0, false};
            std::size_t const bytes = layout.bytes();

            // The runtime's real symmetric heap size (SMA_SYMMETRIC_SIZE, as
            // understood by OpenMPI's oshmem) takes precedence over the
            // configured expectation.  Overflowing it is fatal inside
            // shmem_calloc, so reject the geometry up front.
            if (char const* env = std::getenv("SMA_SYMMETRIC_SIZE"))
            {
                char* end = nullptr;
                double v = std::strtod(env, &end);
                if (end != env && v > 0)
                {
                    switch (end && *end ? *end : 0)
                    {
                    case 'k':
                    case 'K':
                        v *= 1024.0;
                        break;
                    case 'm':
                    case 'M':
                        v *= 1024.0 * 1024.0;
                        break;
                    case 'g':
                    case 'G':
                        v *= 1024.0 * 1024.0 * 1024.0;
                        break;
                    case 't':
                    case 'T':
                        v *= 1099511627776.0;
                        break;
                    default:
                        break;
                    }
                    // ignore infinity and what doesn't fit: the limit is the
                    // largest std::size_t plus one, a power of two, which a
                    // double represents exactly
                    constexpr std::size_t half =
                        ((std::numeric_limits<std::size_t>::max)() >> 1) + 1;
                    constexpr double limit = 2.0 * static_cast<double>(half);
                    if (v < limit)
                    {
                        symmetric_memory_size = static_cast<std::size_t>(v);
                    }
                }
            }
            if (symmetric_memory_size > 0 && bytes > symmetric_memory_size)
            {
                HPX_THROW_EXCEPTION(hpx::error::out_of_memory,
                    "openshmem::mailbox_transport::check_geometry",
                    "mailbox geometry needs " + std::to_string(bytes) +
                        " bytes of symmetric memory (npes=" +
                        std::to_string(num_pes) +
                        " slots=" + std::to_string(slots_per_dst) +
                        " mtu=" + std::to_string(mtu) +
                        ") but the symmetric heap is only " +
                        std::to_string(symmetric_memory_size) +
                        " bytes; lower hpx.parcel.openshmem.slots/mtu or "
                        "raise it with SMA_SYMMETRIC_SIZE");
            }
            return symmetric_memory_size;
        }

        mailbox_transport() = default;

        explicit mailbox_transport(std::size_t symmetric_memory_size) noexcept
          : symmetric_memory_size_(symmetric_memory_size)
        {
        }

        ~mailbox_transport()
        {
            if (heap_)
            {
                shmem_free(heap_);
            }
        }

        mailbox_transport(mailbox_transport const&) = delete;
        mailbox_transport(mailbox_transport&&) = delete;
        mailbox_transport& operator=(mailbox_transport const&) = delete;
        mailbox_transport& operator=(mailbox_transport&&) = delete;

        static constexpr std::size_t scratch_bytes(std::size_t) noexcept
        {
            return 0;
        }

        // Returning pages takes an atomic_set and a fence, so tell the sender
        // only once half of its slots are free (and whenever the receiver stops
        // receiving).
        static constexpr std::size_t credit_batch(std::size_t slots) noexcept
        {
            return slots > 1 ? slots / 2 : 1;
        }

        // Collective.
        unsigned char* allocate(mailbox::mailbox_layout const& layout)
        {
            std::size_t const heap_size = check_geometry(layout.num_pes,
                layout.slots, layout.mtu, symmetric_memory_size_);
            std::size_t const bytes = layout.bytes();

            // Advisory warning (PE 0 only) when the mapping grows large
            // relative to the symmetric segment the runtime was actually
            // launched with (if known)
            if (layout.my_pe == 0 && heap_size > 0 && bytes > heap_size / 4 * 3)
            {
                std::fprintf(stderr,
                    "openshmem: warning: symmetric memory mapping is %zu "
                    "bytes (about npes * slots * mtu + 8 * npes^2 "
                    "with npes=%zu slots=%zu mtu=%zu), more than three "
                    "quarters of the configured symmetric segment (%zu "
                    "bytes).  Lower hpx.parcel.openshmem.slots (build-time "
                    "HPX_WITH_PARCELPORT_OPENSHMEM_SLOTS), run on fewer PEs, "
                    "or raise the symmetric heap at launch (e.g. oshrun -x "
                    "SMA_SYMMETRIC_SIZE=8G).\n",
                    bytes, layout.num_pes, layout.slots, layout.mtu, heap_size);
            }

            heap_ = shmem_calloc(bytes, 1);
            if (!heap_)
            {
                // Report a catchable failure so the parcelport (and the
                // application) can shut down gracefully
                HPX_THROW_EXCEPTION(hpx::error::out_of_memory,
                    "openshmem::mailbox_transport::allocate",
                    "shmem_calloc({}) failed on PE {}", bytes, layout.my_pe);
            }

            auto* const base = static_cast<unsigned char*>(heap_);
            num_pes_ = layout.num_pes;
            my_pe_ = layout.my_pe;
            produced_beg_ = reinterpret_cast<std::uint32_t*>(
                base + layout.produced_offset());
            consumed_beg_ = reinterpret_cast<std::uint32_t*>(
                base + layout.consumed_offset());

            // the heaps this PE reaches with loads and stores (the PEs on
            // its node, if the library maps their memory), null for the
            // others
            peer_heaps_.resize(num_pes_);
            std::ranges::generate(peer_heaps_, [this, pe = 0]() mutable {
                return static_cast<unsigned char*>(shmem_ptr(heap_, pe++));
            });

            // with all PEs mapped, nothing reaches this PE through the
            // library: the pages and the counters are all stored by the CPU
            all_mapped_ = std::ranges::none_of(peer_heaps_,
                [](unsigned char const* p) { return p == nullptr; });

            // Publish the zeroed state to all PEs before any peer drives
            // progress against us.
            shmem_barrier_all();
            return base;
        }

        void set_progress_interval(std::uint32_t n) noexcept
        {
            progress_interval_ = n;
        }

        // hpx.parcel.openshmem.remote_delivery (default 0): use the legacy
        // per-peer remote fetches instead of local progress.
        void set_remote_delivery(bool on) noexcept
        {
            remote_delivery_ = on;
        }

        // before a scan of several sources
        void progress() const noexcept
        {
            if (!remote_delivery_)
            {
                maybe_local_progress();
            }
        }

        // before looking at one of them
        void progress_probe(std::size_t const peer) const noexcept
        {
            if (remote_delivery_)
            {
                remote_progress_to(peer);
            }
        }

        void progress_to(std::size_t const peer) const noexcept
        {
            if (remote_delivery_)
            {
                remote_progress_to(peer);
            }
            else
            {
                maybe_local_progress();
            }
        }

        // A page is reused only after the receiver has returned it, there is
        // nothing to wait for besides the credit.
        static constexpr bool send_ready(std::size_t) noexcept
        {
            return true;
        }

        static constexpr bool credit_ready(std::size_t) noexcept
        {
            return true;
        }

        // Writes the pages of a batch from the pieces of the message.
        class batch
        {
        public:
            static constexpr std::size_t max_pages =
                (std::numeric_limits<std::size_t>::max)();

            batch(mailbox_transport& transport, std::size_t dst) noexcept
              : transport_(transport)
              , dst_(dst)
              , peer_heap_(transport.peer_heaps_[dst])
            {
            }

            // n aligned words to the address to of a page. The words are in
            // the message or in the connection's word buffer, which is used
            // again right after this returns: so they are copied into the
            // peer's heap if it is mapped here, put with the blocking
            // shmem_putmem otherwise, which has read them when it returns.
            // publish orders both before the counter.
            void put_words(std::size_t, unsigned char* const to,
                std::uint64_t const* const words, std::size_t const n) noexcept
            {
                std::size_t const bytes = n * sizeof(std::uint64_t);
                if (peer_heap_ != nullptr)
                {
                    std::memcpy(peer_heap_ +
                            (to -
                                static_cast<unsigned char*>(transport_.heap_)),
                        words, bytes);
                    return;
                }
                shmem_putmem(to, words, bytes, static_cast<int>(dst_));
            }

            void publish(std::size_t, std::uint32_t* const counter,
                std::uint32_t const value) noexcept
            {
                // order all pages of the batch before the produced counter:
                // in a mapped heap the counter is a release store after the
                // stores of the pages (the receiver loads it with acquire),
                // otherwise the puts are ordered with shmem_fence. An atomic
                // of the library would go through the network card on some
                // systems, even inside a node.
                if (peer_heap_ != nullptr)
                {
                    transport_.store_counter(peer_heap_, counter, value);
                }
                else
                {
                    shmem_fence();
                    shmem_uint32_atomic_set(
                        counter, value, static_cast<int>(dst_));
                    shmem_fence();
                }

                if (dst_ != transport_.my_pe_)
                {
                    transport_.progress_to(dst_);
                }
            }

        private:
            mailbox_transport& transport_;
            std::size_t dst_;
            unsigned char* peer_heap_;    // null: not mapped here
        };

        void put_credit(std::size_t const src, std::uint32_t* const counter,
            std::uint32_t const value) noexcept
        {
            if (unsigned char* const peer_heap = peer_heaps_[src])
            {
                store_counter(peer_heap, counter, value);
                return;
            }
            shmem_uint32_atomic_set(counter, value, static_cast<int>(src));
            shmem_fence();
        }

        // there is no state besides the counters
        static constexpr void describe(std::size_t, char*, std::size_t) noexcept
        {
        }

    private:
        // Stores a counter into the mapped heap of a peer: counter is its
        // address in the symmetric heap.
        void store_counter(unsigned char* const peer_heap,
            std::uint32_t* const counter,
            std::uint32_t const value) const noexcept
        {
            auto* const mapped = reinterpret_cast<std::uint32_t*>(peer_heap +
                (reinterpret_cast<unsigned char*>(counter) -
                    static_cast<unsigned char*>(heap_)));
            std::atomic_ref<std::uint32_t>(*mapped).store(
                value, std::memory_order_release);
        }

        // Legacy delivery push: a remote atomic_fetch to the peer "pushes" the
        // peer's inbound stores into our local symmetric memory.  Each call is
        // two blocking network round trips, issued per probed peer on every
        // scan pass; on a busy node that dominated the io threads.
        void remote_progress_to(std::size_t const peer) const noexcept
        {
            std::size_t const w = my_pe_ * num_pes_ + peer;
            shmem_uint32_atomic_fetch(
                &produced_beg_[w], static_cast<int>(peer));
            shmem_uint32_atomic_fetch(
                &consumed_beg_[w], static_cast<int>(peer));
        }

        // Cheap local progress: an atomic fetch on our own PE drives the
        // transport's progress engine (so inbound puts/atomics are completed
        // and become visible in local symmetric memory) without a network
        // round trip.  The counters we poll are written into our memory by
        // the peers, so reading local memory after this is enough.
        void local_progress() const noexcept
        {
            shmem_uint32_atomic_fetch(
                &produced_beg_[my_pe_ * num_pes_ + my_pe_],
                static_cast<int>(my_pe_));
        }

        // Local progress, throttled: every progress_interval_-th call only
        // (1 = every call, 0 = never).  The call is a blocking transport entry
        // that cost ~5 us on a busy hub rank, and one io thread spins on it.
        // Not needed if all PEs are mapped (see allocate).
        void maybe_local_progress() const noexcept
        {
            std::uint32_t const interval = progress_interval_;
            if (interval == 0 || all_mapped_)
            {
                return;
            }
            if (interval == 1 ||
                (progress_calls_.fetch_add(1, std::memory_order_relaxed) %
                    interval) == 0)
            {
                local_progress();
            }
        }

        void* heap_ = nullptr;
        std::vector<unsigned char*> peer_heaps_;    // see allocate()
        std::size_t num_pes_ = 0;
        std::size_t my_pe_ = 0;
        std::uint32_t* produced_beg_ = nullptr;
        std::uint32_t* consumed_beg_ = nullptr;

        std::size_t symmetric_memory_size_ = 0;
        bool remote_delivery_ = false;
        bool all_mapped_ = false;    // see allocate()
        std::uint32_t progress_interval_ = 1;
        mutable std::atomic<std::uint32_t> progress_calls_{0};
    };

    using mailbox_array = mailbox::mailbox_array<mailbox_transport>;
}    // namespace hpx::parcelset::policies::openshmem

#endif
