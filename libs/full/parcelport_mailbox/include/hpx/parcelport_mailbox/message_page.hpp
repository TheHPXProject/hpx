//  Copyright (c) 2023-2026 Christopher Taylor
//  Copyright (c) 2026 TheHPXProject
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

    // A part of the bytes of a page, see for_each_word: a page is written from
    // several of them when it isn't staged.
    struct page_piece
    {
        unsigned char const* data;
        std::size_t size;
    };

    // The buffer for_each_word gathers bytes in, 4 KB. It belongs to the
    // caller (mailbox_array keeps one per destination): on the stack of the
    // sending thread it would cost time, as HPX gives the pages of a
    // thread's stack back when the thread is recycled after it used more
    // than one page of it (see hpx.stacks.unbind_on_reset), a system call
    // and page faults, a few microseconds a message on some systems.
    using word_buffer = std::array<std::uint64_t, 512>;

    namespace detail {

        // The work of for_each_word and put_page_words: the bytes of the
        // pieces go to f as words, f(words, n), gathered in words where
        // they are short or not aligned. The first used bytes of words are
        // already taken (a multiple of a word, such as the room for a page's
        // header). Returns the number of bytes left in words, at most its
        // size and the whole words first: the caller hands them over. A full
        // buffer is only handed over when more bytes follow, so that a page
        // that fills it exactly, header included, stays one run.
        template <typename F>
        std::size_t gather_words(page_piece const* pieces,
            std::size_t num_pieces, word_buffer& words, std::size_t used, F& f)
        {
            constexpr std::size_t word = sizeof(std::uint64_t);
            constexpr std::size_t buffer_size = sizeof(word_buffer);
            HPX_ASSERT(used % word == 0 && used < buffer_size);
            void* const storage = words.data();
            auto* const buffer = static_cast<unsigned char*>(storage);

            // hands over the whole words in the buffer, keeps the rest
            auto const flush = [&]() {
                f(static_cast<std::uint64_t const*>(storage), used / word);
                std::memmove(buffer, buffer + used / word * word, used % word);
                used %= word;
            };

            for (std::size_t i = 0; i != num_pieces; ++i)
            {
                unsigned char const* data = pieces[i].data;
                std::size_t size = pieces[i].size;
                while (size != 0)
                {
                    // more bytes follow: make room for them
                    if (used == buffer_size)
                        flush();

                    // a long aligned run that starts at a word of the whole
                    // (the buffer holds whole words) is used where it is
                    if (reinterpret_cast<std::uintptr_t>(data) % word == 0 &&
                        size >= buffer_size && used % word == 0)
                    {
                        if (used != 0)
                            flush();
                        void const* const run = data;
                        std::size_t const n = size / word;
                        f(static_cast<std::uint64_t const*>(run), n);
                        data += n * word;
                        size -= n * word;
                        continue;
                    }
                    std::size_t const n = (std::min) (size, buffer_size - used);
                    std::memcpy(buffer + used, data, n);
                    used += n;
                    data += n;
                    size -= n;
                }
            }
            return used;
        }
    }    // namespace detail

    // Hands the bytes of the pieces, one after the other, to f as words, as
    // if they were in one buffer aligned to 8 bytes: f(words, n) gets n whole
    // words that are aligned. Returns the bytes after the last whole word in
    // the low bytes (in the order of memory) of a word that is zero
    // otherwise.
    //
    // Pieces may have any size and alignment. The words of an aligned run at
    // least as long as the buffer that starts at a word of the whole are
    // handed over where they are; all other bytes are gathered in the buffer
    // and handed over from there, once it is full or a long aligned run
    // follows. Every byte is read once from its memory and copied once at
    // most, and f is called as few times as possible.
    template <typename F>
    std::uint64_t for_each_word(page_piece const* pieces,
        std::size_t num_pieces, word_buffer& words, F&& f)
    {
        constexpr std::size_t word = sizeof(std::uint64_t);
        std::size_t const used =
            detail::gather_words(pieces, num_pieces, words, 0, f);
        if (used >= word)
            f(words.data(), used / word);

        void const* const storage = words.data();
        std::uint64_t tail = 0;
        std::memcpy(&tail,
            static_cast<unsigned char const*>(storage) + used / word * word,
            used % word);
        return tail;
    }

    // page_checksum computed as the words come: the words of the payload in
    // their order (add), then the bytes after the last whole word (result).
    // The same value as page_checksum of all bytes in one buffer.
    class checksum_stream
    {
    public:
        // size: the number of bytes of the whole payload
        explicit constexpr checksum_stream(std::size_t const size) noexcept
          : sum_(size)
        {
        }

        void add(std::uint64_t const* run, std::size_t n) noexcept
        {
            // page_checksum sums the words of each block of
            // checksum_keys.size() words, then mixes the sum in
            while (n != 0)
            {
                std::size_t const m =
                    (std::min) (n, detail::checksum_keys.size() - key_);
                block_ += hpx::transform_reduce(hpx::execution::seq, run,
                    run + m, detail::checksum_keys.data() + key_,
                    std::uint64_t(0), std::plus<>{}, detail::checksum_word{});
                run += m;
                n -= m;
                key_ += m;
                if (key_ == detail::checksum_keys.size())
                {
                    sum_ = detail::mix(sum_ + block_);
                    block_ = 0;
                    key_ = 0;
                }
            }
        }

        // tail: the bytes after the last whole word, as for_each_word
        // returns them
        std::uint32_t result(std::uint64_t const tail) const noexcept
        {
            std::uint64_t const sum =
                key_ != 0 ? detail::mix(sum_ + block_) : sum_;
            return static_cast<std::uint32_t>(detail::mix(sum + tail));
        }

    private:
        std::uint64_t sum_;
        std::uint64_t block_ = 0;    // the sum of the current block
        std::size_t key_ = 0;        // the next word's place in its block
    };

    // page_checksum of the bytes of the pieces, one after the other: the
    // same value as of the bytes in one buffer.
    inline std::uint32_t page_checksum(page_piece const* pieces,
        std::size_t num_pieces, word_buffer& words) noexcept
    {
        std::size_t size = 0;
        for (std::size_t i = 0; i != num_pieces; ++i)
            size += pieces[i].size;

        checksum_stream sum(size);
        std::uint64_t const tail = for_each_word(pieces, num_pieces, words,
            [&](std::uint64_t const* run, std::size_t const n) {
                sum.add(run, n);
            });
        return sum.result(tail);
    }

    // Writes a page from the pieces of its payload, in one pass over them:
    // put(offset, words, n) gets n aligned words for the page from word
    // offset on, the header at offset 0. The page is written up to the end of
    // its last word, the bytes after the payload are zero. Each word of the
    // page is written once. With checksum, the payload's checksum is
    // computed on the way (page_checksum) and goes into the header. Returns
    // the number of bytes of the page, header_size and those of the pieces.
    //
    // The header is written last, as it holds the checksum. A page that fits
    // into words, header included, is handed to put at once, with the
    // header; a longer one comes as several runs, then the header. The
    // receiver mustn't look at the page before it is published, so the
    // order of the runs doesn't matter. Runs are at most a word_buffer
    // long, so that the checksum and the write find the words in the cache.
    template <typename Put>
    std::size_t put_page_words(message_header header, page_piece const* pieces,
        std::size_t num_pieces, bool const checksum, word_buffer& words,
        Put&& put)
    {
        constexpr std::size_t word = sizeof(std::uint64_t);
        constexpr std::size_t header_words = header_size / word;
        constexpr std::size_t slice = std::tuple_size_v<word_buffer>;

        std::size_t size = 0;
        for (std::size_t i = 0; i != num_pieces; ++i)
            size += pieces[i].size;

        checksum_stream sum(size);
        std::size_t offset = 0;    // the words of the page handed over

        // a run of the page as gather_words hands it over. The words of the
        // header at its start are only room for it, they are neither summed
        // up nor written: the header is written at the end.
        auto run = [&](std::uint64_t const* w, std::size_t n) {
            while (n != 0)
            {
                std::size_t const m = (std::min) (n, slice);
                std::size_t const skip = offset < header_words ?
                    (std::min) (m, header_words - offset) :
                    0;
                if (m != skip)
                {
                    if (checksum)
                        sum.add(w + skip, m - skip);
                    put(offset + skip, w + skip, m - skip);
                }
                w += m;
                n -= m;
                offset += m;
            }
        };
        std::size_t used =
            detail::gather_words(pieces, num_pieces, words, header_size, run);

        // the bytes left in words: whole words, then the tail
        void* const storage = words.data();
        auto* const buffer = static_cast<unsigned char*>(storage);
        bool const header_in_words = offset == 0;
        if (checksum)
        {
            std::size_t const skip = header_in_words ? header_words : 0;
            sum.add(words.data() + skip, used / word - skip);
            std::uint64_t tail = 0;
            std::memcpy(&tail, buffer + used / word * word, used % word);
            header.checksum = sum.result(tail);
        }
        else
        {
            header.checksum = 0;
        }

        // the last word up to its end, with zeros
        std::memset(buffer + used, 0, (word - used % word) % word);
        used = (used + word - 1) / word * word;

        if (header_in_words)
        {
            // the whole page in one go
            std::memcpy(buffer, &header, header_size);
            put(0, words.data(), used / word);
        }
        else
        {
            if (used != 0)
                put(offset, words.data(), used / word);
            std::array<std::uint64_t, header_words> h;
            std::memcpy(h.data(), &header, header_size);
            put(0, h.data(), header_words);
        }
        return header_size + size;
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
