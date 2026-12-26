//  Copyright (c) 2026 Janay Bhanushali
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A container's length is read from the message. If it is larger than what the
// message holds, loading has to fail before memory is allocated for it.

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <valarray>
#include <vector>

// about 11 trillion, or 4 billion where std::size_t can't hold that: the length
// would be rejected before it gets to the checks tested here
constexpr std::uint64_t wrong_length =
    sizeof(std::size_t) == 8 ? 0xa0001000100 : 0xfffffff0;

// larger arrays are zero-copy chunks, independent of the build configuration
constexpr std::size_t zero_copy_threshold = 1024;

using hpx::serialization::archive_flags;
using hpx::serialization::detail::device_transport;

constexpr std::uint32_t no_flags = 0;
constexpr auto with_transport =
    static_cast<std::uint32_t>(archive_flags::enable_device_transport);

template <typename T, typename... Ts>
hpx::error load_message(std::uint32_t flags,
    std::vector<hpx::serialization::serialization_chunk>* chunks,
    Ts const&... data)
{
    std::vector<char> buffer;
    std::size_t size = 0;
    {
        hpx::serialization::output_archive oarchive(
            buffer, flags, chunks, nullptr, zero_copy_threshold);
        (oarchive << ... << data);
        size = oarchive.bytes_written();
    }

    hpx::error result = hpx::error::success;
    try
    {
        hpx::serialization::input_archive iarchive(buffer, size, chunks);
        if (flags & with_transport)
        {
            iarchive.get_extra_data<device_transport>();
        }
        T t;
        iarchive >> t;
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
    return result;
}

template <typename T, typename... Ts>
void test_wrong_length(Ts const&... data)
{
    HPX_TEST(load_message<T>(no_flags, nullptr, data...) ==
        hpx::error::serialization_error);
}

// A configured device transport is no reason to accept a wrong length if the
// marker says that it doesn't move the data.
void test_wrong_length_device_transport()
{
    HPX_TEST(
        load_message<std::vector<double>>(with_transport, nullptr, wrong_length,
            std::uint8_t(0)) == hpx::error::serialization_error);
}

// If the sender's transport moves the data but none is configured here, the
// error has to say so instead of reporting missing data.
void test_no_device_transport()
{
    std::vector<char> buffer;
    {
        hpx::serialization::output_archive oarchive(buffer, with_transport);
        oarchive << std::uint64_t(1000) << std::uint8_t(1);
    }

    std::string what;
    try
    {
        hpx::serialization::input_archive iarchive(buffer);
        std::vector<double> v;
        iarchive >> v;
    }
    catch (hpx::exception const& e)
    {
        what = e.what();
    }
    HPX_TEST(what.find("hpx.parcel.device_conduit") != std::string::npos);
}

// The data of another array is no reason to accept a wrong length.
void test_wrong_length_other_chunk()
{
    std::vector<char> buffer;
    std::vector<hpx::serialization::serialization_chunk> chunks;
    std::vector<double> const other(100000, 1.0);
    {
        hpx::serialization::output_archive oarchive(
            buffer, 0U, &chunks, nullptr, zero_copy_threshold);
        oarchive << std::uint64_t(other.size()) << other;
    }

    hpx::serialization::input_archive iarchive(buffer, buffer.size(), &chunks);
    std::uint64_t size = 0;
    iarchive >> size;

    bool caught = false;
    try
    {
        iarchive.check_array_size(other.size(), sizeof(double));
    }
    catch (hpx::exception const& e)
    {
        caught = e.get_error() == hpx::error::serialization_error;
    }
    HPX_TEST(caught);

    // it is accepted for the array it belongs to
    std::vector<double> loaded;
    iarchive >> loaded;
    HPX_TEST(loaded == other);
}

// A buffer keeps its old size and data if the new length is wrong.
void test_wrong_length_keeps_buffer()
{
    using buffer_type = hpx::serialization::serialize_buffer<double>;

    std::vector<char> buffer;
    {
        hpx::serialization::output_archive oarchive(buffer);
        oarchive << static_cast<std::size_t>(wrong_length)
                 << std::allocator<double>();
    }

    buffer_type loaded(3);
    double const* const data = loaded.data();

    bool caught = false;
    try
    {
        hpx::serialization::input_archive iarchive(buffer);
        iarchive >> loaded;
    }
    catch (hpx::exception const& e)
    {
        caught = e.get_error() == hpx::error::serialization_error;
    }
    HPX_TEST(caught);
    HPX_TEST_EQ(loaded.size(), std::size_t(3));
    HPX_TEST(loaded.data() == data);
}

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

template <typename T>
void test_round_trip(
    T const& in, bool use_chunks, std::uint32_t flags = no_flags)
{
    std::vector<char> buffer;
    std::vector<hpx::serialization::serialization_chunk> chunks;
    std::size_t size = 0;
    {
        hpx::serialization::output_archive oarchive(buffer, flags,
            use_chunks ? &chunks : nullptr, nullptr, zero_copy_threshold);
        oarchive << in;
        size = oarchive.bytes_written();
    }
    HPX_TEST_EQ(chunks.size() > 1, use_chunks);

    hpx::serialization::input_archive iarchive(
        buffer, size, use_chunks ? &chunks : nullptr);
    T out;
    iarchive >> out;
    HPX_TEST_EQ(out.size(), in.size());

    // nothing has no values to compare
    if constexpr (std::is_same_v<T, std::vector<double>> ||
        std::is_same_v<T, hpx::serialization::serialize_buffer<double>>)
    {
        HPX_TEST(std::equal(in.data(), in.data() + in.size(), out.data(),
            out.data() + out.size()));
    }
}

int main()
{
    test_wrong_length<std::string>(wrong_length);
    test_wrong_length<std::vector<std::uint64_t>>(wrong_length);
    test_wrong_length<std::vector<bool>>(wrong_length);
    test_wrong_length<std::vector<std::string>>(wrong_length);
    test_wrong_length<std::unordered_map<int, int>>(wrong_length);
    test_wrong_length<std::unordered_set<int>>(wrong_length);
    test_wrong_length<std::valarray<double>>(wrong_length);
    test_wrong_length<std::valarray<std::complex<double>>>(wrong_length);

    using buffer_type = hpx::serialization::serialize_buffer<double>;
    test_wrong_length<buffer_type>(
        static_cast<std::size_t>(wrong_length), std::allocator<double>());

    test_wrong_length_device_transport();
    test_no_device_transport();
    test_wrong_length_other_chunk();
    test_wrong_length_keeps_buffer();

    // no missing data stops loading elements that take no space
    test_wrong_length<std::vector<nothing>>(
        (std::numeric_limits<std::uint64_t>::max)());

    // valid messages with less data in the archive than elements
    test_round_trip(std::vector<nothing>(1000), false);
    test_round_trip(std::valarray<nothing>(1000), false);
    test_round_trip(std::vector<double>(100000, 1.0), true);
    test_round_trip(std::vector<double>(100000, 1.0), true, with_transport);
    test_round_trip(buffer_type(std::vector<double>(100000, 1.0).data(), 100000,
                        buffer_type::copy),
        true);

    return hpx::util::report_errors();
}
