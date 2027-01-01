//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_SHM)
#include <hpx/modules/parcelport_mailbox.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parcelport_shm/locality.hpp>
#include <hpx/parcelport_shm/node_segments.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace hpx::parcelset::policies::shm {

    // What mailbox::mailbox_array needs: plain writes into the segments of
    // the other localities on this node, which this one has mapped (see
    // node_segments).
    class mailbox_transport
    {
    public:
        static constexpr char const* name = "shm";
        static constexpr bool report_stalls = false;

        // A page is written straight from the pieces of the message into the
        // segment of the destination (put_words): the copy reads them before
        // it returns. There are no staging pages then.
        static constexpr bool direct_tx = true;

        // Localities start after the others, leave or die while the others
        // go on: the mailbox keeps the membership, which node_segments
        // updates (see node_segments::connect).
        static constexpr bool dynamic_membership = true;

        // of a parcelport that isn't enabled
        mailbox_transport() = default;

        // all peers have to agree on the checksum, see node_segments::connect
        explicit mailbox_transport(bool const checksum) noexcept
          : checksum_(checksum)
        {
        }

        mailbox_transport(mailbox_transport const&) = delete;
        mailbox_transport& operator=(mailbox_transport const&) = delete;

        // The control thread uses the membership, which goes away after this.
        // Also if allocate() failed after starting the thread: the mailbox
        // array's constructor destroys the transport then.
        ~mailbox_transport()
        {
            node_segments::disconnect();
        }

        static constexpr std::size_t scratch_bytes(
            std::size_t const num_pes) noexcept
        {
            return node_segments::control_size(num_pes);
        }

        // A credit is a single store: every page is returned at once.
        static constexpr std::size_t credit_batch(std::size_t) noexcept
        {
            return 1;
        }

        unsigned char* allocate(mailbox::mailbox_layout const& layout,
            node_segments::membership_type& members)
        {
            base_ = node_segments::connect(members, layout, checksum_);
            segments_ = node_segments::segments();
            return base_;
        }

        // A peer that leaves has sent all it will send once it has entered
        // its final barrier (see node_segments::finished).
        static bool finished(std::size_t const pe) noexcept
        {
            return node_segments::finished(pe);
        }

        // The run of a peer is over once its lock is free, a new run has its
        // slot, or it has finished (see node_segments::stopped).
        static bool stopped(std::size_t const pe) noexcept
        {
            return node_segments::stopped(pe);
        }

        // what is written has arrived, nothing has to be progressed
        static constexpr void progress() noexcept {}
        static constexpr void progress_probe(std::size_t) noexcept {}
        static constexpr void progress_to(std::size_t) noexcept {}
        static constexpr bool send_ready(std::size_t) noexcept
        {
            return true;
        }
        static constexpr bool credit_ready(std::size_t) noexcept
        {
            return true;
        }

        class batch
        {
        public:
            static constexpr std::size_t max_pages =
                (std::numeric_limits<std::size_t>::max)();

            batch(mailbox_transport& transport, std::size_t const dst) noexcept
              : transport_(transport)
              , dst_(dst)
            {
            }

            // n aligned words to the address to in a page of the
            // destination: they have been read when this returns
            void put_words(std::size_t, unsigned char* const to,
                std::uint64_t const* const words, std::size_t const n) noexcept
            {
                std::memcpy(transport_.remote(dst_, to), words,
                    n * sizeof(std::uint64_t));
            }

            void publish(std::size_t, std::uint32_t* const counter,
                std::uint32_t const value) noexcept
            {
                transport_.put_credit(dst_, counter, value);
            }

        private:
            mailbox_transport& transport_;
            std::size_t dst_;
        };

        // A release store: whoever reads the new value with acquire sees
        // everything written before it (the pages of a batch, or the reads
        // of the pages it returns).
        void put_credit(std::size_t const dst, std::uint32_t* const counter,
            std::uint32_t const value) noexcept
        {
            hpx::atomic_ref<std::uint32_t>(*remote(dst, counter))
                .store(value, std::memory_order_release);
        }

        static void describe(
            std::size_t const pe, char* buffer, std::size_t const size) noexcept
        {
            node_segments::describe(pe, buffer, size);
        }

    private:
        // The same place in the segment of dst. The mailbox writes only to a
        // peer that is reachable, whose segment is mapped (see
        // node_segments::segments): the change of its state that made it
        // reachable was read with acquire after it was mapped.
        template <typename T>
        T* remote(std::size_t const dst, T* const p) const noexcept
        {
            // the segments are mapped at pages, so the result is aligned as
            // p is
            void* const to = segments_[dst].load(std::memory_order_relaxed) +
                (reinterpret_cast<unsigned char*>(p) - base_);
            return static_cast<T*>(to);
        }

        unsigned char* base_ = nullptr;
        std::atomic<unsigned char*> const* segments_ = nullptr;
        bool checksum_ = true;
    };

    // What the parcelport_mailbox module has to know about this parcelport.
    struct mailbox_policy
    {
        struct environment : node_segments
        {
            static int size() noexcept
            {
                return num_peers();
            }
        };
        using mailbox_type = mailbox::mailbox_array<mailbox_transport>;
        using locality_type = locality;

        static constexpr char const* name = "shm";
        static constexpr char const* verbose_variable = "SHM_PP_VERBOSE";
        static constexpr bool deferred_dispatch = false;

        // nothing to progress but the scan of the rings
        static constexpr bool needs_poll = false;

        static constexpr bool thread_multiple() noexcept
        {
            return true;
        }
        static void barrier() noexcept
        {
            if (node_segments::enabled())
                node_segments::barrier();
        }

        inline static std::atomic<bool> discard_received{false};
    };
}    // namespace hpx::parcelset::policies::shm

#endif
