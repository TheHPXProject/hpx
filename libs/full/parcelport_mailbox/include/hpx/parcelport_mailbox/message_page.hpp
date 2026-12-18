//  Copyright (c) 2023-2026 Christopher Taylor
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The pages the mailbox parcelports (GASNet-EX, OpenSHMEM) send: a header
// followed by a part of the message.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/assert.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/executors.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <array>
#endif
#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#endif

namespace hpx::parcelset::policies::mailbox {

    // Wire header of a chunk, shared by sender_connection (writer) and
    // receiver_connection (reader).  Each page carries the full header so
    // every chunk is independently addressable; the receiver validates
    // each page before trusting a single field.
    struct message_header
    {
        std::uint64_t size;
        std::uint64_t data_size;
        std::uint32_t num_chunks;
        std::uint32_t chunk_index;
        std::uint32_t total_size_low;
        std::uint32_t total_size_high;
        std::uint64_t message_id;
        std::uint32_t checksum;
    };

    static_assert(sizeof(message_header) % 8 == 0,
        "message_header must be 8-byte aligned");

    constexpr std::size_t header_size = sizeof(message_header);

    // Bounds a corrupt num_chunks field so downstream chunk-vector
    // resizes stay sane during validation.
    constexpr std::size_t max_message_chunks = 1u << 20;

    namespace detail {

        constexpr std::uint64_t mix(std::uint64_t x) noexcept
        {
            x = (x ^ (x >> 33)) * 0xff51afd7ed558ccdull;
            x = (x ^ (x >> 33)) * 0xc4ceb9fe1a85ec53ull;
            return x ^ (x >> 33);
        }

        // One key per word of a block, so that the position of a word matters.
        inline constexpr std::array<std::uint64_t, 128> checksum_keys = [] {
            std::array<std::uint64_t, 128> keys{};
            for (std::size_t i = 0; i != keys.size(); ++i)
                keys[i] = mix(i + 1);
            return keys;
        }();

        // The product of the two halves needs a 32 bit multiplication only,
        // which every CPU has vector instructions for.
        struct checksum_word
        {
            constexpr std::uint64_t operator()(
                std::uint64_t word, std::uint64_t key) const noexcept
            {
                std::uint64_t const keyed = word ^ key;
                return word + (keyed & 0xffffffff) * (keyed >> 32);
            }
        };
    }    // namespace detail

    // Checksum of the payload of a page.  The header fields are validated
    // structurally (exact geometry) and by message-id/sequence cross-checks, so
    // it doesn't cover the header.  It detects pages that were damaged or have
    // not arrived completely, it is no protection against manipulation.  Sender
    // and receiver have to compute the same function, but need not run on the
    // same kind of CPU (with the same byte order).
    //
    // The words of a block are summed up independently of each other, which
    // allows for vectorizing this, as opposed to a CRC. data has to be aligned
    // to 8 bytes.
    inline std::uint32_t page_checksum(
        unsigned char const* data, std::size_t size) noexcept
    {
        HPX_ASSERT(
            reinterpret_cast<std::uintptr_t>(data) % sizeof(std::uint64_t) ==
            0);

        void const* const aligned = data;
        auto const* words = static_cast<std::uint64_t const*>(aligned);
        std::size_t num_words = size / sizeof(std::uint64_t);

        std::uint64_t sum = size;
        while (num_words != 0)
        {
            std::size_t const n =
                (std::min) (num_words, detail::checksum_keys.size());
            sum = detail::mix(sum +
                hpx::transform_reduce(hpx::execution::seq, words, words + n,
                    detail::checksum_keys.data(), std::uint64_t(0),
                    std::plus<>{}, detail::checksum_word{}));
            words += n;
            num_words -= n;
        }

        std::uint64_t tail = 0;
        std::memcpy(&tail, words, size % sizeof(std::uint64_t));
        return static_cast<std::uint32_t>(detail::mix(sum + tail));
    }

    inline std::uint64_t message_total_size(message_header const& h) noexcept
    {
        return (std::uint64_t(h.total_size_high) << 32) | h.total_size_low;
    }

    // Payload size (bytes) of the chunk at 'chunk_index' of a message of
    // 'total_size' bytes split into 'num_chunks' chunks of at most
    // 'payload_size' bytes each.  Every non-last chunk fills the payload
    // entirely; the last chunk carries the remainder (0 for an empty
    // message).  This is the single source of truth for the chunk-boundary
    // arithmetic shared by the sender (stage_chunk) and the receiver's
    // validation path (validate_message_page and the geometry check).
    inline std::size_t chunk_size_for(std::uint64_t chunk_index,
        std::uint64_t num_chunks, std::uint64_t total_size,
        std::size_t payload_size) noexcept
    {
        std::uint64_t const offset = chunk_index * payload_size;
        return static_cast<std::size_t>((chunk_index == num_chunks - 1) ?
                (total_size - offset) :
                payload_size);
    }

    // Structural sanity of one page header (no checksum).  Rejects values
    // that stage_chunk() could not have produced or that would break
    // downstream chunk geometry / allocation sizes.
    inline bool message_header_geometry_valid(
        message_header const& h, std::size_t mtu) noexcept
    {
        if (header_size >= mtu)
            return false;
        std::size_t const payload_size = mtu - header_size;
        if (payload_size == 0)
            return false;

        if (h.message_id == 0)
            return false;
        if (h.num_chunks == 0 || h.num_chunks > max_message_chunks)
            return false;
        if (h.chunk_index >= h.num_chunks)
            return false;

        std::uint64_t const total_size = message_total_size(h);
        if (h.size != total_size || h.data_size != total_size)
            return false;
        if (total_size > max_message_chunks * (std::uint64_t) payload_size)
            return false;

        std::uint64_t const offset =
            std::uint64_t(h.chunk_index) * payload_size;
        if (offset > total_size)
            return false;

        if (chunk_size_for(h.chunk_index, h.num_chunks, total_size,
                payload_size) > payload_size)
            return false;

        std::uint64_t const expected_chunks =
            (total_size + payload_size - 1) / payload_size;
        if (h.num_chunks != (total_size == 0 ? 1 : expected_chunks))
            return false;

        return true;
    }

    // Extract + fully validate a received page (geometry + payload
    // checksum).  Fills 'chunk_size' only on success; the caller must not
    // trust any header field after a false return.  'use_checksum' makes
    // the payload checksum optional (geometry and message-id/sequence
    // cross-checks always run); sender and receiver must agree on it.
    inline bool validate_message_page(unsigned char const* page,
        std::size_t mtu, std::size_t& chunk_size,
        bool use_checksum = true) noexcept
    {
        message_header header;
        std::memcpy(&header, page, sizeof(header));

        if (!message_header_geometry_valid(header, mtu))
            return false;

        std::size_t const payload_size = mtu - header_size;
        std::uint64_t const total_size = message_total_size(header);
        chunk_size = chunk_size_for(
            header.chunk_index, header.num_chunks, total_size, payload_size);

        return !use_checksum ||
            header.checksum == page_checksum(page + header_size, chunk_size);
    }
}    // namespace hpx::parcelset::policies::mailbox

#endif
