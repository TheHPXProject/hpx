//  Copyright (c) 2026 Anna-Lena Roth
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The header message of the MPI parcelport: with HPX_WITH_PARCEL_PROFILING it
// has the id of the first parcel and the number of parcels at fixed byte
// offsets, as tools outside of HPX read them from the message. And it is never
// larger than the buffer that the receiver has for it. Nothing is sent here.

#include <hpx/config.hpp>

#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/parcelport_mpi/header.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

using buffer_type = hpx::parcelset::parcel_buffer<>;
using header = hpx::parcelset::policies::mpi::header;

constexpr std::size_t fixed_size = sizeof(header::header_format_t);

// a message with this many bytes of data and zero-copy chunks
buffer_type make_buffer(std::size_t size, std::uint32_t num_zero_copy_chunks)
{
    buffer_type buffer;
    buffer.data_.assign(size, 'x');
    buffer.data_size_ = size;
    buffer.num_chunks_ =
        buffer_type::count_chunks_type(num_zero_copy_chunks, 0);
    buffer.transmission_chunks_.resize(num_zero_copy_chunks);
    return buffer;
}

// the header message as the sender creates it
std::vector<char> make_message(
    buffer_type const& buffer, std::size_t zero_copy_threshold)
{
    std::vector<char> message(header::get_header_size(
        buffer, header::get_max_header_size(zero_copy_threshold)));

    header const h(buffer, message.data(), message.size());
    HPX_TEST(h.valid());
    HPX_TEST_EQ(h.size(), message.size());
    return message;
}

void test_message_size()
{
    for (std::size_t const threshold : {std::size_t(0), std::size_t(16),
             fixed_size - 1, fixed_size, fixed_size + 1, std::size_t(8192)})
    {
        // the size of the receive buffers
        std::size_t const max_size = header::get_max_header_size(threshold);
        HPX_TEST_LTE(fixed_size, max_size);
        HPX_TEST_LTE(threshold, max_size);

        for (std::size_t const size : {1, 20, 300, 8100, 9000})
        {
            for (std::uint32_t const num_chunks : {0, 1, 4})
            {
                std::vector<char> const message =
                    make_message(make_buffer(size, num_chunks), threshold);
                HPX_TEST_LTE(message.size(), max_size);
            }
        }
    }
}

#if defined(HPX_HAVE_PARCEL_PROFILING)
std::uint64_t read_uint64(std::vector<char> const& message, std::size_t offset)
{
    HPX_TEST_LTE(offset + sizeof(std::uint64_t), message.size());

    std::uint64_t value = 0;
    std::memcpy(&value, message.data() + offset, sizeof(value));
    return value;
}

void test_parcel_id(std::size_t size, std::uint32_t num_zero_copy_chunks)
{
    constexpr std::uint64_t msb = 0x0123456789abcdef;
    constexpr std::uint64_t lsb = 0xfedcba9876543210;

    buffer_type buffer = make_buffer(size, num_zero_copy_chunks);
    buffer.parcel_id_msb_ = msb;
    buffer.parcel_id_lsb_ = lsb;
    buffer.num_parcels_ = 3;

    // these offsets are documented, don't change them
    std::vector<char> message = make_message(buffer, 8192);
    HPX_TEST_EQ(read_uint64(message, 8), msb);
    HPX_TEST_EQ(read_uint64(message, 16), lsb);
    HPX_TEST_EQ(read_uint64(message, 24), std::uint64_t(3));

    header const received(message.data());
    HPX_TEST_EQ(received.parcel_id_msb(), msb);
    HPX_TEST_EQ(received.parcel_id_lsb(), lsb);
    HPX_TEST_EQ(received.num_parcels(), std::uint64_t(3));

    // the tag of the further messages, set by the sender
    received.set_tag(42);
    int tag = 0;
    std::memcpy(&tag, message.data() + 4, sizeof(tag));
    HPX_TEST_EQ(tag, 42);

    // a buffer that is used again doesn't keep the id of the last message
    buffer.clear();
    buffer.data_.assign(size, 'x');
    message = make_message(buffer, 8192);
    HPX_TEST_EQ(read_uint64(message, 8), std::uint64_t(0));
    HPX_TEST_EQ(read_uint64(message, 16), std::uint64_t(0));
    HPX_TEST_EQ(read_uint64(message, 24), std::uint64_t(0));
}
#endif

int main()
{
    test_message_size();

#if defined(HPX_HAVE_PARCEL_PROFILING)
    test_parcel_id(20, 0);      // the data is part of the header message
    test_parcel_id(20, 2);      // and the table of the zero-copy chunks
    test_parcel_id(9000, 0);    // the data is sent on its own
#endif

    return hpx::util::report_errors();
}
