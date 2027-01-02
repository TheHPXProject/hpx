//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An input archive knows the byte order of the data it reads, whether the
// output archive was given one or not: the receiver of an archive in the other
// byte order converts the values only if it sees that the orders differ.

#include <hpx/config.hpp>

#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <bit>
#include <cstdint>
#include <vector>

void test_byte_order(std::uint32_t const flags, bool const big)
{
    std::vector<char> buffer;
    {
        hpx::serialization::output_archive oar(buffer, flags);
        std::uint32_t const value = 0x01020304;
        std::vector<std::uint64_t> const values{1, 0x0102030405060708, 3};
        oar << value << values;
    }

    hpx::serialization::input_archive iar(buffer);
    HPX_TEST_EQ(iar.endian_big(), big);
    HPX_TEST_EQ(iar.endian_little(), !big);

    std::uint32_t value = 0;
    std::vector<std::uint64_t> values;
    iar >> value >> values;
    HPX_TEST_EQ(value, static_cast<std::uint32_t>(0x01020304));
    HPX_TEST((values == std::vector<std::uint64_t>{1, 0x0102030405060708, 3}));
}

int main()
{
    bool const native_big = std::endian::native == std::endian::big;

    // no byte order given: the native one
    test_byte_order(0, native_big);

    // the native byte order given
    test_byte_order(static_cast<std::uint32_t>(native_big ?
                            hpx::serialization::archive_flags::endian_big :
                            hpx::serialization::archive_flags::endian_little),
        native_big);

#if defined(HPX_SERIALIZATION_HAVE_SUPPORTS_ENDIANESS) &&                      \
    !defined(HPX_SERIALIZATION_HAVE_ALL_TYPES_ARE_BITWISE_SERIALIZABLE)
    // the other byte order: the values are converted (with all types bitwise
    // serializable, the values can't be converted)
    test_byte_order(static_cast<std::uint32_t>(native_big ?
                            hpx::serialization::archive_flags::endian_little :
                            hpx::serialization::archive_flags::endian_big),
        !native_big);
#endif

    return hpx::util::report_errors();
}
