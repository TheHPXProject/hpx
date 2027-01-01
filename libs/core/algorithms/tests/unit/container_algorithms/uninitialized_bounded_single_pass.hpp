//  Copyright (c) 2026 praykaria31
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/modules/errors.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <forward_list>
#include <ios>
#include <iterator>
#include <memory>
#include <sstream>
#include <stdexcept>

#include "test_utils.hpp"

namespace test {
    template <typename Transfer>
    void uninitialized_pair_single_pass(Transfer const& transfer)
    {
        using iterator = std::istream_iterator<int>;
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

        std::allocator<value> alloc;
        auto* dest = alloc.allocate(3);
        HPX_TEST(transfer(iterator{}, iterator{}, dest) == dest);
        std::istringstream input("1 2 3");
        auto* end = transfer(iterator(input), iterator{}, dest);
        HPX_TEST(end == dest + 3);
        for (auto* it = dest; it != end; ++it)
            HPX_TEST_EQ(it->number, static_cast<int>(it - dest) + 1);
        std::destroy(dest, end);

        std::istringstream failure("1 -1 3");
        HPX_TEST_THROW(
            transfer(iterator(failure), iterator{}, dest), hpx::exception_list);
        HPX_TEST_EQ(count_instances::instance_count.load(), std::size_t(0));

        // Extraction fails while incrementing past the first constructed value.
        std::istringstream broken("1 invalid");
        broken.exceptions(std::ios::failbit);
        HPX_TEST_THROW(
            transfer(iterator(broken), iterator{}, dest), hpx::exception_list);
        HPX_TEST_EQ(count_instances::instance_count.load(), std::size_t(0));
        alloc.deallocate(dest, 3);
    }

    template <typename Transfer>
    void uninitialized_bounded_single_pass(Transfer const& transfer)
    {
        using iterator = std::istream_iterator<int>;
        std::allocator<int> alloc;
        auto* dest = alloc.allocate(4);
        auto check_case = [&](char const* input, std::size_t capacity,
                              std::size_t expected, int next) {
            std::istringstream stream(input);
            auto result =
                transfer(iterator(stream), iterator{}, dest, dest + capacity);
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

        check_case("1 2 3", 0, 0, 1);
        check_case("1 2 3 4 5", 2, 2, 3);
        check_case("1 2 3", 4, 3, 0);
        alloc.deallocate(dest, 4);

        struct throwing_value : count_instances
        {
            explicit throwing_value(int value)
              : number(value)
            {
                if (value == 2)
                    throw std::runtime_error("construction failed");
            }
            ~throwing_value() noexcept(false) {}

            int number;
        };

        std::allocator<throwing_value> values;
        auto* storage = values.allocate(3);
        // An unsized forward range also uses the bounded construction loop.
        std::forward_list<int> source{3, 4, 5};
        auto empty = transfer(source.begin(), source.end(), storage, storage);
        HPX_TEST(empty.in == source.begin());
        HPX_TEST(empty.out == storage);
        HPX_TEST_EQ(count_instances::instance_count.load(), std::size_t(0));

        auto result =
            transfer(source.begin(), source.end(), storage, storage + 2);
        HPX_TEST(result.in == std::next(source.begin(), 2));
        HPX_TEST(result.out == storage + 2);
        HPX_TEST_EQ(storage[0].number, 3);
        HPX_TEST_EQ(storage[1].number, 4);
        std::destroy(storage, result.out);

        std::istringstream broken("1 invalid");
        broken.exceptions(std::ios::failbit);
        HPX_TEST_THROW(
            transfer(iterator(broken), iterator{}, storage, storage + 3),
            hpx::exception_list);
        HPX_TEST_EQ(count_instances::instance_count.load(), std::size_t(0));

        std::istringstream stream("1 2 3");
        HPX_TEST_THROW(
            transfer(iterator(stream), iterator{}, storage, storage + 3),
            hpx::exception_list);
        HPX_TEST_EQ(count_instances::instance_count.load(), std::size_t(0));
        values.deallocate(storage, 3);
    }
}    // namespace test
