//  Copyright (c) 2026 Hartmut Kaiser
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The page format of the mailbox parcelports: checksums and the validation of
// headers.

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/parcelport_mailbox.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace mailbox = hpx::parcelset::policies::mailbox;

constexpr std::size_t mtu = 256;
constexpr std::size_t payload = mtu - mailbox::header_size;

mailbox::message_header make_header(
    std::uint64_t size, std::uint32_t num_chunks, std::uint32_t index)
{
    return mailbox::message_header{size, size, num_chunks, index,
        static_cast<std::uint32_t>(size & 0xFFFFFFFF),
        static_cast<std::uint32_t>(size >> 32), 1, 0};
}

void test_checksum()
{
    std::vector<std::uint64_t> buffer(400);
    auto* const data = reinterpret_cast<unsigned char*>(buffer.data());
    for (std::size_t i = 0; i != buffer.size(); ++i)
        buffer[i] = (i + 1) * 0x9e3779b97f4a7c15ull;    // all different

    // blocks of 1024 bytes, words of 8 bytes, and what remains
    for (std::size_t const size : {1, 7, 8, 9, 100, 1024, 1025, 1032, 3191})
    {
        std::uint32_t const expected = mailbox::page_checksum(data, size);

        // every bit counts
        for (std::size_t bit = 0; bit != 8 * size; ++bit)
        {
            data[bit / 8] ^= 1 << (bit % 8);
            HPX_TEST_NEQ(expected, mailbox::page_checksum(data, size));
            data[bit / 8] ^= 1 << (bit % 8);
        }
        HPX_TEST_EQ(expected, mailbox::page_checksum(data, size));

        // what follows doesn't
        data[size] ^= 1;
        HPX_TEST_EQ(expected, mailbox::page_checksum(data, size));
        data[size] ^= 1;

        HPX_TEST_NEQ(expected, mailbox::page_checksum(data, size - 1));
    }

    // the order of words matters, within a block and across blocks
    std::size_t const size = buffer.size() * 8;
    std::uint32_t const expected = mailbox::page_checksum(data, size);
    for (std::size_t const i : {1, 127, 128, 256, 399})
    {
        std::swap(buffer[0], buffer[i]);
        HPX_TEST_NEQ(expected, mailbox::page_checksum(data, size));
        std::swap(buffer[0], buffer[i]);
    }

    // data that has not arrived
    std::vector<std::uint64_t> const zeros(400);
    HPX_TEST_NEQ(mailbox::page_checksum(
                     reinterpret_cast<unsigned char const*>(zeros.data()), 8),
        mailbox::page_checksum(
            reinterpret_cast<unsigned char const*>(zeros.data()), 16));
}

void test_geometry()
{
    auto valid = [](mailbox::message_header const& h) {
        return mailbox::message_header_geometry_valid(h, mtu);
    };

    HPX_TEST(valid(make_header(0, 1, 0)));
    HPX_TEST(valid(make_header(1, 1, 0)));
    HPX_TEST(valid(make_header(payload, 1, 0)));
    HPX_TEST(valid(make_header(payload + 1, 2, 0)));
    HPX_TEST(valid(make_header(payload + 1, 2, 1)));

    HPX_TEST(!valid(make_header(payload + 1, 1, 0)));    // too few pages
    HPX_TEST(!valid(make_header(payload, 2, 0)));        // too many
    HPX_TEST(!valid(make_header(payload + 1, 2, 2)));    // no such page
    HPX_TEST(!valid(make_header(1, 0, 0)));

    // the largest message
    std::uint64_t const max_size = mailbox::max_message_chunks * payload;
    std::uint32_t const max_chunks = mailbox::max_message_chunks;
    HPX_TEST(valid(make_header(max_size, max_chunks, max_chunks - 1)));
    HPX_TEST(!valid(make_header(max_size + 1, max_chunks + 1, 0)));

    auto h = make_header(1, 1, 0);
    h.message_id = 0;
    HPX_TEST(!valid(h));

    h = make_header(1, 1, 0);
    h.data_size = 2;
    HPX_TEST(!valid(h));

    h = make_header(1, 1, 0);
    h.total_size_high = 1;
    HPX_TEST(!valid(h));

    // no room for data
    HPX_TEST(!mailbox::message_header_geometry_valid(
        make_header(1, 1, 0), mailbox::header_size));
}

void test_page()
{
    std::vector<unsigned char> page(mtu, 42);
    auto h = make_header(payload + 10, 2, 1);
    h.checksum = mailbox::page_checksum(page.data() + mailbox::header_size, 10);
    std::memcpy(page.data(), &h, sizeof(h));

    std::size_t size = 0;
    HPX_TEST(mailbox::validate_message_page(page.data(), mtu, size));
    HPX_TEST_EQ(size, std::size_t(10));

    // what follows the data of the page doesn't matter
    page[mailbox::header_size + 10] ^= 1;
    HPX_TEST(mailbox::validate_message_page(page.data(), mtu, size));

    page[mailbox::header_size + 9] ^= 1;
    HPX_TEST(!mailbox::validate_message_page(page.data(), mtu, size));
    HPX_TEST(mailbox::validate_message_page(page.data(), mtu, size, false));
}

// put_page_words: the page holds the header with the checksum, then the
// stream, then zeros up to a word; each word is written once, aligned, and a
// page that fits into the buffer is one call.
void test_put_page_words(std::vector<mailbox::page_piece> const& pieces,
    unsigned char const* stream, std::size_t size, bool checksum,
    mailbox::word_buffer& buffer, std::uint32_t expected)
{
    std::size_t const page_size = mailbox::header_size + size;
    std::size_t const page_words = (page_size + 7) / 8;

    // more than the page, to see that nothing is written after it
    std::vector<std::uint64_t> page(page_words + 2, ~std::uint64_t(0));
    std::vector<int> written(page.size());
    std::size_t calls = 0;

    mailbox::message_header header{};
    header.size = size;
    header.message_id = 42;
    header.checksum = 0x5a5a5a5a;    // replaced

    std::size_t const count = mailbox::put_page_words(header, pieces.data(),
        pieces.size(), checksum, buffer,
        [&](std::size_t offset, std::uint64_t const* w, std::size_t n) {
            HPX_TEST_EQ(
                reinterpret_cast<std::uintptr_t>(w) % 8, std::size_t(0));
            HPX_TEST_NEQ(n, std::size_t(0));
            HPX_TEST_LTE(offset + n, page_words);
            ++calls;
            for (std::size_t i = 0; i != n; ++i)
            {
                page[offset + i] = w[i];
                ++written[offset + i];
            }
        });

    HPX_TEST_EQ(count, page_size);
    for (std::size_t i = 0; i != page.size(); ++i)
        HPX_TEST_EQ(written[i], i < page_words ? 1 : 0);
    if (page_size <= sizeof(mailbox::word_buffer))
        HPX_TEST_EQ(calls, std::size_t(1));

    auto const* bytes = reinterpret_cast<unsigned char const*>(page.data());
    mailbox::message_header got;
    std::memcpy(&got, bytes, sizeof(got));
    HPX_TEST_EQ(got.size, header.size);
    HPX_TEST_EQ(got.message_id, header.message_id);
    HPX_TEST_EQ(got.checksum, expected);
    HPX_TEST(std::memcmp(bytes + mailbox::header_size, stream, size) == 0);
    for (std::size_t i = page_size; i != page_words * 8; ++i)
        HPX_TEST_EQ(bytes[i], 0);
}

// A page written from pieces (see mailbox::for_each_word): the stream of bytes
// cut into pieces of any size, each at any alignment.
void test_pieces()
{
    // the same numbers on every run. They are sizes and offsets, so they are
    // std::size_t: std::min takes them with the other sizes also where
    // std::uint64_t is another type (unsigned long long on macOS)
    std::uint64_t state = 0x853c49e6748fea9bull;
    auto const next = [&](std::size_t n) -> std::size_t {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<std::size_t>((state >> 33) % n);
    };

    // the buffer of a destination, see for_each_word
    mailbox::word_buffer buffer{};

    for (std::size_t const size :
        // 4048: a page with its header fills the buffer exactly
        {0, 1, 7, 8, 9, 100, 1024, 4048, 4095, 4096, 4097, 20000, 65488})
    {
        std::vector<std::uint64_t> words((size + 7) / 8 + 1);
        auto* const stream = reinterpret_cast<unsigned char*>(words.data());
        for (std::size_t i = 0; i != size; ++i)
            stream[i] = static_cast<unsigned char>(next(256));
        std::uint32_t const expected = mailbox::page_checksum(stream, size);

        // several ways of cutting: tiny pieces, larger ones, and one piece
        // that is aligned or not
        for (int cut = 0; cut != 6; ++cut)
        {
            std::size_t const largest = cut < 2 ? 9 : cut < 4 ? 5000 : size;
            std::vector<std::vector<std::uint64_t>> storage;
            std::vector<mailbox::page_piece> pieces;
            for (std::size_t done = 0; done != size;)
            {
                std::size_t const n = (std::min) (size - done,
                    cut >= 4 ? size : 1 + next(largest));
                // aligned (cut 4) or at a random distance from a word
                std::size_t const misaligned = cut == 4 ? 0 : next(8);
                storage.emplace_back((n + misaligned) / 8 + 2);
                auto* const p =
                    reinterpret_cast<unsigned char*>(storage.back().data()) +
                    misaligned;
                std::memcpy(p, stream + done, n);
                pieces.push_back({p, n});
                done += n;
            }

            // the words rebuild the stream, aligned words only; a stream
            // shorter than the buffer comes in one go
            std::vector<unsigned char> out;
            std::size_t calls = 0;
            std::uint64_t const tail = mailbox::for_each_word(pieces.data(),
                pieces.size(), buffer,
                [&](std::uint64_t const* w, std::size_t n) {
                    HPX_TEST_EQ(reinterpret_cast<std::uintptr_t>(w) % 8,
                        std::size_t(0));
                    HPX_TEST_NEQ(n, std::size_t(0));
                    ++calls;
                    auto const* b = reinterpret_cast<unsigned char const*>(w);
                    out.insert(out.end(), b, b + n * 8);
                });
            HPX_TEST_EQ(out.size(), size / 8 * 8);
            if (size <= sizeof(mailbox::word_buffer))
                HPX_TEST_EQ(calls, std::size_t(size >= 8 ? 1 : 0));
            unsigned char rest[8];
            std::memcpy(rest, &tail, 8);
            out.insert(out.end(), rest, rest + size % 8);
            // memcmp mustn't get the null pointer of an empty vector
            HPX_TEST(size == 0 || std::memcmp(out.data(), stream, size) == 0);
            for (std::size_t i = size % 8; i != 8; ++i)
                HPX_TEST_EQ(rest[i], 0);

            // and the checksum is that of the stream
            HPX_TEST_EQ(expected,
                mailbox::page_checksum(pieces.data(), pieces.size(), buffer));

            // a page written from the pieces, with and without the checksum
            for (bool const checksum : {true, false})
                test_put_page_words(pieces, stream, size, checksum, buffer,
                    checksum ? expected : 0);
        }
    }
}

int main()
{
    test_checksum();
    test_pieces();
    test_geometry();
    test_page();
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
