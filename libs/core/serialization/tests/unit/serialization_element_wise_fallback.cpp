//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Trivially copyable types without serialization functions of their own are
// serialized as raw bytes. Saving or loading them with array optimizations
// disabled (or with a different endianness) used to recurse until the stack
// overflowed. With array optimizations disabled they are still serialized as
// raw bytes; with a different endianness aggregates are serialized member by
// member, and other such types can't be converted.

#include <hpx/config.hpp>

#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <type_traits>
#include <vector>

// an aggregate
struct aggregate
{
    std::uint32_t id;
    double value;
    std::uint16_t tag;
};

static_assert(hpx::traits::is_bitwise_serializable_v<aggregate>);
static_assert(hpx::traits::has_struct_serialization_v<aggregate>);

bool operator==(aggregate const& lhs, aggregate const& rhs)
{
    return lhs.id == rhs.id && lhs.value == rhs.value && lhs.tag == rhs.tag;
}

// not an aggregate, but its constructor takes one argument per member, which
// makes has_struct_serialization_v true
class opaque
{
public:
    opaque() = default;

    opaque(std::int32_t a, float b)
      : a_(a)
      , b_(b)
    {
    }

    friend bool operator==(opaque const& lhs, opaque const& rhs)
    {
        return lhs.a_ == rhs.a_ && lhs.b_ == rhs.b_;
    }

private:
    std::int32_t a_ = 0;
    float b_ = 0.0f;
};

static_assert(hpx::traits::is_bitwise_serializable_v<opaque>);
static_assert(!std::is_aggregate_v<opaque>);

#if !defined(HPX_SERIALIZATION_HAVE_ALL_TYPES_ARE_BITWISE_SERIALIZABLE)
template <typename T>
T round_trip(T const& t, std::vector<char>& buffer, std::uint32_t flags)
{
    buffer.clear();
    {
        hpx::serialization::output_archive oar(buffer, flags);
        oar << t;
    }

    T result{};
    {
        hpx::serialization::input_archive iar(buffer);
        iar >> result;
    }
    return result;
}

void test_disabled_array_optimization()
{
    std::uint32_t const flags = static_cast<std::uint32_t>(
        hpx::serialization::archive_flags::disable_array_optimization);
    std::vector<char> buffer;

    aggregate const a{42, 2.5, 7};
    HPX_TEST(round_trip(a, buffer, flags) == a);

    opaque const o{-17, 1.5f};
    HPX_TEST(round_trip(o, buffer, flags) == o);

    // the elements of a vector are serialized one by one
    std::vector<aggregate> const va{{1, 1.0, 1}, {2, 2.0, 2}, {3, 3.0, 3}};
    HPX_TEST(round_trip(va, buffer, flags) == va);

    std::vector<opaque> const vo{{1, 1.0f}, {2, 2.0f}};
    HPX_TEST(round_trip(vo, buffer, flags) == vo);
}

#if defined(HPX_SERIALIZATION_HAVE_SUPPORTS_ENDIANESS)
void test_different_endianness()
{
    // the endianness that isn't the native one
    std::uint32_t const flags =
        static_cast<std::uint32_t>(std::endian::native == std::endian::little ?
                hpx::serialization::archive_flags::endian_big :
                hpx::serialization::archive_flags::endian_little);
    std::vector<char> buffer;

    aggregate const a{0x01020304, 2.5, 7};
    HPX_TEST(round_trip(a, buffer, flags) == a);

    // the member was written with the other endianness
    std::array<char, 4> foreign{{1, 2, 3, 4}};
    if constexpr (std::endian::native == std::endian::big)
    {
        std::reverse(foreign.begin(), foreign.end());
    }
    HPX_TEST(std::search(buffer.begin(), buffer.end(), foreign.begin(),
                 foreign.end()) != buffer.end());

    // the elements of a vector are converted one by one
    std::vector<aggregate> const va{{1, 1.0, 1}, {2, 2.0, 2}};
    HPX_TEST(round_trip(va, buffer, flags) == va);

    // the bytes of a type that isn't an aggregate can't be converted
    buffer.clear();
    hpx::serialization::output_archive oar(buffer, flags);
    opaque const o(1, 1.0f);
    HPX_TEST_THROW(oar << o, hpx::exception);
}
#endif
#endif

int main()
{
#if !defined(HPX_SERIALIZATION_HAVE_ALL_TYPES_ARE_BITWISE_SERIALIZABLE)
    // with all types bitwise serializable, array optimizations can't be
    // disabled
    test_disabled_array_optimization();
#if defined(HPX_SERIALIZATION_HAVE_SUPPORTS_ENDIANESS)
    test_different_endianness();
#endif
#endif

    return hpx::util::report_errors();
}
