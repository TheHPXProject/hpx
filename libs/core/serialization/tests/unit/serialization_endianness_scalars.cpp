//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Enums, float and double are saved in the byte order of the archive, as
// integers are: saved with the other endianness, their bytes are those of an
// integer with the same bits, and they load back unchanged.

#include <hpx/config.hpp>

#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

#if defined(HPX_SERIALIZATION_HAVE_SUPPORTS_ENDIANESS)
enum class color : std::uint16_t
{
    red = 0x0102,
    green = 0x0304
};

enum plain : std::int32_t
{
    plain_value = 0x01020304
};

// the endianness that isn't the native one
std::uint32_t const other_endianness =
    static_cast<std::uint32_t>(std::endian::native == std::endian::little ?
            hpx::serialization::archive_flags::endian_big :
            hpx::serialization::archive_flags::endian_little);

template <typename T>
std::vector<char> save(T const& t)
{
    std::vector<char> buffer;
    hpx::serialization::output_archive oar(buffer, other_endianness);
    oar << t;
    return buffer;
}

template <typename T>
T load(std::vector<char>& buffer)
{
    T t{};
    hpx::serialization::input_archive iar(buffer);
    iar >> t;
    return t;
}

// a value ends its buffer with the same bytes as the integer with its bits
// (with type checking, the type tags in front of them differ), and loads back;
// for a vector, the last element is compared
template <typename T, typename Integer>
void test_value(T const& t, Integer const& bits, std::size_t const value_size)
{
    std::vector<char> buffer = save(t);
    std::vector<char> const expected = save(bits);
    HPX_TEST(buffer.size() >= value_size && expected.size() >= value_size &&
        std::equal(buffer.end() - value_size, buffer.end(),
            expected.end() - value_size));
    HPX_TEST(load<T>(buffer) == t);
}

template <typename T, typename Integer>
void test_value(T const& t, Integer const bits)
{
    static_assert(sizeof(T) == sizeof(Integer));
    test_value(t, bits, sizeof(T));
}

void test_scalars()
{
    test_value(color::red, static_cast<std::uint16_t>(color::red));
    test_value(plain_value, static_cast<std::int32_t>(plain_value));
    test_value(1.5f, std::bit_cast<std::uint32_t>(1.5f));
    test_value(-2.25, std::bit_cast<std::uint64_t>(-2.25));
}

#if !defined(HPX_SERIALIZATION_HAVE_ALL_TYPES_ARE_BITWISE_SERIALIZABLE)
void test_vectors()
{
    // the elements are saved one by one when the endianness differs
    std::vector<float> const vf{1.5f, -3.0f, 0.1f};
    std::vector<std::uint32_t> bf(vf.size());
    std::transform(vf.begin(), vf.end(), bf.begin(),
        [](float const f) { return std::bit_cast<std::uint32_t>(f); });
    test_value(vf, bf, sizeof(float));

    std::vector<double> const vd{2.5, -0.125};
    std::vector<std::uint64_t> const bd{std::bit_cast<std::uint64_t>(vd[0]),
        std::bit_cast<std::uint64_t>(vd[1])};
    test_value(vd, bd, sizeof(double));

    std::vector<color> const vc{color::red, color::green};
    std::vector<std::uint16_t> const bc{
        static_cast<std::uint16_t>(vc[0]), static_cast<std::uint16_t>(vc[1])};
    test_value(vc, bc, sizeof(color));
}
#endif
#endif

int main()
{
#if defined(HPX_SERIALIZATION_HAVE_SUPPORTS_ENDIANESS)
    test_scalars();
#if !defined(HPX_SERIALIZATION_HAVE_ALL_TYPES_ARE_BITWISE_SERIALIZABLE)
    test_vectors();
#endif
#endif

    return hpx::util::report_errors();
}
