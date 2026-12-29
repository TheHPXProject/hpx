//  Copyright (c) 2026 Khushvendra Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// decode_chunks() and decode_chunks_zero_copy() rebuild a parcel's
// serialization_chunk table from the transmission chunks received from the
// sending side. Each zero-copy chunk is placed at
// chunks[transmission_chunks_[i].first], where first comes from the wire. A
// first index past the end of the table must make the decode fail with a
// serialization_error, not write out of bounds.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/modules/errors.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

// receive buffers as the parcelports fill them in: holding the data of the
// zero-copy chunks, or the chunks that data is received into afterwards
using buffer_type =
    hpx::parcelset::parcel_buffer<std::vector<char>, std::vector<char>>;
using zero_copy_buffer_type = hpx::parcelset::parcel_buffer<std::vector<char>>;

constexpr std::size_t chunk_size = 8;

// One zero-copy chunk and no other chunks: the rebuilt table has a single
// entry, so the only valid first index is 0.
template <typename Buffer>
void add_one_zero_copy_chunk(Buffer& buffer, std::uint64_t first)
{
    buffer.num_chunks_ = typename Buffer::count_chunks_type(1, 0);
    buffer.transmission_chunks_.assign(
        1, typename Buffer::transmission_chunk_type(first, chunk_size));
}

// Returns whether decode() fails with a serialization_error.
template <typename F>
bool is_rejected(F&& decode)
{
    try
    {
        decode();
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_EQ(e.get_error(), hpx::error::serialization_error);
        return true;
    }
    return false;
}

void test_decode_chunks_checks_index()
{
    auto const rejects = [](std::uint64_t first) {
        buffer_type buffer;
        add_one_zero_copy_chunk(buffer, first);
        buffer.chunks_.assign(1, std::vector<char>(chunk_size, 'x'));
        return is_rejected(
            [&] { (void) hpx::parcelset::decode_chunks(buffer); });
    };

    HPX_TEST(!rejects(0));
    HPX_TEST(rejects(1));
}

void test_decode_chunks_zero_copy_checks_index()
{
    auto const rejects = [](std::uint64_t first) {
        zero_copy_buffer_type buffer;
        add_one_zero_copy_chunk(buffer, first);
        buffer.chunks_.assign(
            1, hpx::serialization::create_pointer_chunk(nullptr, chunk_size));
        return is_rejected(
            [&] { (void) hpx::parcelset::decode_chunks_zero_copy(buffer); });
    };

    HPX_TEST(!rejects(0));
    HPX_TEST(rejects(1));
}

int main()
{
    test_decode_chunks_checks_index();
    test_decode_chunks_zero_copy_checks_index();
    return hpx::util::report_errors();
}

#else

int main()
{
    return 0;
}

#endif
