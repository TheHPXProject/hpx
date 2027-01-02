//  Copyright (c) 2026 Janay Bhanushali
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The length of a compute::vector is read from the message. If it is larger
// than what the message holds, loading has to fail before memory is allocated
// for it.

#include <hpx/config.hpp>
#include <hpx/config/endian.hpp>
#include <hpx/modules/compute_local.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <complex>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <string>
#include <type_traits>
#include <vector>

using hpx::serialization::archive_flags;

// about 11 trillion, or 4 billion where std::size_t can't hold that
constexpr std::size_t wrong_length = static_cast<std::size_t>(
    sizeof(std::size_t) == 8 ? 0xa0001000100 : 0xfffffff0);

constexpr std::uint32_t all_flags[] = {0,
#if !defined(HPX_SERIALIZATION_HAVE_ALL_TYPES_ARE_BITWISE_SERIALIZABLE)
#if defined(HPX_SERIALIZATION_HAVE_SUPPORTS_ENDIANESS)
    static_cast<std::uint32_t>(hpx::endian::native == hpx::endian::big ?
            archive_flags::endian_little :
            archive_flags::endian_big),
#endif
    // loads the elements one by one, as does another byte order
    static_cast<std::uint32_t>(archive_flags::disable_array_optimization)
#endif
};

// takes no space in the archive
struct nothing
{
    nothing() = default;
    // not trivially copyable: a vector must not save it as raw bytes
    nothing(nothing const&) {}
    nothing& operator=(nothing const&)
    {
        return *this;
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

// The message has a wrong length and the given elements. The vector must not
// have got memory for more than max_capacity elements.
template <typename T>
void test_wrong_length(std::size_t const length, std::uint32_t const flags,
    std::vector<T> const& elements, std::size_t const max_capacity)
{
    std::vector<char> buffer;
    {
        hpx::serialization::output_archive oarchive(buffer, flags);
        oarchive << length;
        for (T const& element : elements)
        {
            oarchive << element;
        }
    }

    hpx::compute::vector<T> v;
    hpx::error result = hpx::error::success;
    try
    {
        hpx::serialization::input_archive iarchive(buffer);
        iarchive >> v;
    }
    catch (hpx::exception const& e)
    {
        result = e.get_error();
    }
    catch (std::exception const&)
    {
        // std::bad_alloc, std::length_error
        result = hpx::error::out_of_memory;
    }
    HPX_TEST_EQ(static_cast<int>(result),
        static_cast<int>(hpx::error::serialization_error));
    HPX_TEST_LTE(v.capacity(), max_capacity);
}

template <typename T>
void test_wrong_lengths(T const& value)
{
    std::vector<T> const elements(3, value);

    // no message in this test is longer than this
    constexpr std::size_t max_capacity = 1000;

    for (std::uint32_t const flags : all_flags)
    {
        // could be allocated: the length itself has to be checked
        test_wrong_length<T>(1000000, flags, elements, max_capacity);
        test_wrong_length<T>(wrong_length, flags, elements, max_capacity);
        test_wrong_length<T>(wrong_length, flags, {}, max_capacity);
        test_wrong_length<T>(~std::size_t(0), flags, elements, max_capacity);
        if constexpr (sizeof(T) != 1)
        {
            // the size in bytes overflows to less than the message holds
            test_wrong_length<T>(
                ~std::size_t(0) / sizeof(T) + 2, flags, elements, max_capacity);
        }
    }
}

template <typename T>
void test_round_trip(std::size_t const size, T const& value)
{
    for (std::uint32_t const flags : all_flags)
    {
        hpx::compute::vector<T> const in(size, value);
        std::vector<char> buffer;
        {
            hpx::serialization::output_archive oarchive(buffer, flags);
            oarchive << in << std::uint32_t(42);
        }

        // what the vector held before is replaced
        hpx::compute::vector<T> out(2, value);
        std::uint32_t next = 0;
        hpx::serialization::input_archive iarchive(buffer);
        iarchive >> out >> next;

        HPX_TEST_EQ(out.size(), size);
        HPX_TEST_EQ(next, std::uint32_t(42));

        // nothing has no values to compare
        if constexpr (!std::is_same_v<T, nothing>)
        {
            for (std::size_t i = 0; i != out.size(); ++i)
            {
                HPX_TEST(out[i] == value);
            }
        }
    }
}

template <typename T>
void test_round_trips(T const& value)
{
    for (std::size_t const size :
        {std::size_t(0), std::size_t(1), std::size_t(2), std::size_t(1000)})
    {
        test_round_trip(size, value);
    }
}

int main()
{
    test_wrong_lengths(1.5);
    test_wrong_lengths('a');
    test_wrong_lengths(true);
    test_wrong_lengths(std::complex<double>(1.5, 2.5));
    test_wrong_lengths(std::string("abc"));
    test_wrong_lengths(std::string());

    test_round_trips(1.5);
    test_round_trips('a');
    test_round_trips(true);
    test_round_trips(std::complex<double>(1.5, 2.5));
    test_round_trips(std::string("abc"));
    test_round_trips(std::string());

    // a valid message can have more elements than bytes
    test_round_trips(nothing());

    return hpx::util::report_errors();
}
