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

#include "test_utils.hpp"

namespace test {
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
            {
                if (value == 2)
                    throw std::runtime_error("construction failed");
            }
        };

        std::allocator<throwing_value> values;
        auto* storage = values.allocate(3);
        std::istringstream stream("1 2 3");
        HPX_TEST_THROW(
            transfer(iterator(stream), iterator{}, storage, storage + 3),
            hpx::exception_list);
        HPX_TEST_EQ(count_instances::instance_count.load(), std::size_t(0));
        values.deallocate(storage, 3);
    }
}    // namespace test
