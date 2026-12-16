//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// 'char' is signed on some platforms (x86-64) and unsigned on others (RISC-V,
// ARM). The type information written with it must not depend on that, otherwise
// these platforms can't exchange strings.

#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// the same numbers on all platforms
constexpr int int8_type = 3;
constexpr int uint8_type = 4;
constexpr int char_type = 18;
constexpr int array_flag = 0x80;

// Serialize the value, return the type information in front of its data.
template <typename T>
int written_type(T const& value, std::string_view const data)
{
    std::vector<char> buffer;
    {
        hpx::serialization::output_archive oarchive(buffer);
        oarchive << value;
    }

    auto const it =
        std::search(buffer.begin(), buffer.end(), data.begin(), data.end());
    HPX_TEST(it != buffer.begin() && it != buffer.end());

    T loaded{};
    hpx::serialization::input_archive iarchive(buffer, buffer.size());
    iarchive >> loaded;
    HPX_TEST(loaded == value);

    return it != buffer.begin() && it != buffer.end() ?
        static_cast<std::uint8_t>(*(it - 1)) :
        0;
}

void test_single_values()
{
    HPX_TEST_EQ(written_type('x', "x"), char_type);
    HPX_TEST_EQ(written_type(static_cast<signed char>('x'), "x"), int8_type);
    HPX_TEST_EQ(written_type(static_cast<unsigned char>('x'), "x"), uint8_type);
}

void test_arrays()
{
    constexpr int char_array = char_type | array_flag;

    std::string const text("some text");
    HPX_TEST_EQ(written_type(text, text), char_array);
    HPX_TEST_EQ(written_type(std::vector<char>(text.begin(), text.end()), text),
        char_array);

    // all values, also those that are negative if 'char' is signed
    std::string all;
    for (int i = 0; i != 256; ++i)
        all.push_back(static_cast<char>(i));
    HPX_TEST_EQ(written_type(all, all), char_array);
}

int main()
{
    test_single_values();
    test_arrays();

    return hpx::util::report_errors();
}
