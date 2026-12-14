//  Copyright (c) 2026 praykaria31
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/modules/errors.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <iterator>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <type_traits>

#include "test_utils.hpp"

namespace test {
    template <typename Transfer>
    void uninitialized_n_unbounded(Transfer const& transfer)
    {
        using iterator = std::istream_iterator<int, char,
            std::char_traits<char>, signed char>;
        struct value : count_instances
        {
            explicit value(int n)
              : number(n)
            {
                if (n < 0)
                    throw std::runtime_error("construction failed");
            }
            ~value() noexcept(false) {}
            int number;
        };

        // The count exceeds the range of the input difference type.
        constexpr std::size_t count = 256;
        std::ostringstream input;
        for (std::size_t i = 0; i != count + 2; ++i)
            input << i << ' ';

        std::allocator<value> alloc;
        auto* dest = alloc.allocate(count);
        auto check_case = [&](std::size_t n) {
            std::istringstream stream(input.str());
            auto result = transfer(iterator(stream), n, dest);
            auto* end = dest;
            if constexpr (std::is_pointer_v<decltype(result)>)
                end = result;
            else
            {
                HPX_TEST(result.first != iterator{} &&
                    *result.first == static_cast<int>(n));
                end = result.second;
            }
            HPX_TEST(end == dest + n);
            for (std::size_t i = 0; i != static_cast<std::size_t>(end - dest);
                ++i)
                HPX_TEST_EQ(dest[i].number, static_cast<int>(i));
            int next = -1;
            stream >> next;
            HPX_TEST_EQ(next, static_cast<int>(n + 1));
            std::destroy(dest, end);
        };
        check_case(0);
        check_case(count);

        std::istringstream failure("1 -1 3");
        HPX_TEST_THROW(
            transfer(iterator(failure), 3, dest), hpx::exception_list);
        HPX_TEST_EQ(count_instances::instance_count.load(), std::size_t(0));
        alloc.deallocate(dest, count);
    }

    template <typename Transfer>
    void uninitialized_n_single_pass(Transfer const& transfer)
    {
        using iterator = std::istream_iterator<int>;
        std::allocator<int> alloc;
        auto* dest = alloc.allocate(4);
        auto check_case = [&](char const* input, std::size_t count,
                              std::size_t expected, int next) {
            std::istringstream stream(input);
            auto result = transfer(iterator(stream), count, dest, dest + 4);
            HPX_TEST(result.out == dest + expected);
            for (std::size_t i = 0; i != expected; ++i)
            {
                HPX_TEST_EQ(dest[i], static_cast<int>(i + 1));
            }
            if (next == 0)
            {
                HPX_TEST(result.in == iterator{});
            }
            else
            {
                HPX_TEST(result.in != iterator{} && *result.in == next);
                int remaining = 0;
                stream >> remaining;
                HPX_TEST_EQ(remaining, next + 1);
            }
            std::destroy(dest, result.out);
        };

        check_case("1 2 3 4 5 6 7 8 9", 3, 3, 4);
        check_case("1 2 3", 3, 3, 0);
        check_case("1 2", 0, 0, 1);
        alloc.deallocate(dest, 4);

        struct throwing_value : count_instances
        {
            explicit throwing_value(int value)
            {
                if (value == 2)
                    throw std::runtime_error("construction failed");
            }
        };

        std::allocator<throwing_value> values;
        auto* storage = values.allocate(3);
        std::istringstream stream("1 2 3");
        HPX_TEST_THROW(
            transfer(iterator(stream), std::size_t(3), storage, storage + 3),
            hpx::exception_list);
        HPX_TEST_EQ(count_instances::instance_count.load(), std::size_t(0));
        values.deallocate(storage, 3);
    }
}    // namespace test
