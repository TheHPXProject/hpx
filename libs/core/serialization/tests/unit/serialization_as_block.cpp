//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// serialize_as_block writes several scalars as one block of bytes. Writer and
// reader have to agree on the layout whatever the byte order of their
// machines: the choice between the block and the values one by one depends
// only on the archive's flags, and within the block each value is in the
// archive's byte order. This test writes with the flags of either byte order
// (only this machine's where the library doesn't convert) and with array
// optimization turned off, reads back, and checks where the bytes of a known
// value end up in the buffer.

#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <vector>

namespace {

    enum class colour : std::uint16_t
    {
        red = 0x0a0b,
        green = 0x0c0d,
    };

    // values whose bytes are all different, so that their order shows
    constexpr std::uint64_t value64 = 0x0102030405060708;
    constexpr std::uint32_t value32 = 0x11121314;
    constexpr colour value_colour = colour::green;

    // the bytes of value64 in big or little byte order
    std::vector<char> bytes_of_value64(bool const big)
    {
        std::vector<char> bytes;
        for (int i = 0; i != 8; ++i)
        {
            int const shift = big ? 8 * (7 - i) : 8 * i;
            bytes.push_back(static_cast<char>((value64 >> shift) & 0xff));
        }
        return bytes;
    }

    bool contains(std::vector<char> const& buffer, std::vector<char> const& b)
    {
        return std::search(buffer.begin(), buffer.end(), b.begin(), b.end()) !=
            buffer.end();
    }

    void round_trip(bool const big, bool const disable_array_optimization)
    {
        using hpx::serialization::archive_flags;

        std::uint32_t flags = static_cast<std::uint32_t>(
            big ? archive_flags::endian_big : archive_flags::endian_little);
        if (disable_array_optimization)
        {
            flags |= static_cast<std::uint32_t>(
                archive_flags::disable_array_optimization);
        }

        std::vector<char> buffer;
        std::size_t size = 0;
        {
            hpx::serialization::output_archive oarchive(buffer, flags);
            hpx::serialization::detail::serialize_as_block(
                oarchive, value64, value32, value_colour);
            oarchive.flush();
            size = oarchive.bytes_written();
        }

        // the reader takes the flags from what the writer stored
        std::uint64_t received64 = 0;
        std::uint32_t received32 = 0;
        colour received_colour = colour::red;
        {
            hpx::serialization::input_archive iarchive(buffer, size);
            hpx::serialization::detail::serialize_as_block(
                iarchive, received64, received32, received_colour);
        }

        HPX_TEST_EQ(received64, value64);
        HPX_TEST_EQ(received32, value32);
        HPX_TEST(received_colour == value_colour);

        // A block holds value64 in the archive's byte order, where the
        // archive converts at all; values one by one are in that order too
        // (the archive writes single values so)
#if defined(HPX_SERIALIZATION_HAVE_SUPPORTS_ENDIANESS)
        bool const archive_big = big;
#else
        bool const archive_big = std::endian::native == std::endian::big;
#endif
        HPX_TEST(contains(buffer, bytes_of_value64(archive_big)));
    }
}    // namespace

int main()
{
    // archives in the other byte order exist only where the serialization
    // library converts (it refuses such flags otherwise)
#if defined(HPX_SERIALIZATION_HAVE_SUPPORTS_ENDIANESS)
    std::vector<bool> const byte_orders = {false, true};
#else
    std::vector<bool> const byte_orders = {
        std::endian::native == std::endian::big};
#endif

    for (bool const big : byte_orders)
    {
        for (bool const disable_array_optimization : {false, true})
        {
            round_trip(big, disable_array_optimization);
        }
    }

    return hpx::util::report_errors();
}
