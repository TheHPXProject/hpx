//  Copyright (c) 2026 Hartmut Kaiser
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

int main()
{
    test_checksum();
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
