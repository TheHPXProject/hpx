//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <vector>
namespace selection_tests {
    inline auto make_source(std::vector<int> const& values,
        std::vector<hpx::id_type> const& localities)
    {
        hpx::partitioned_vector<int> source(
            values.size(), hpx::container_layout(12, localities));
        for (std::size_t i = 0; i != values.size(); ++i)
            source[i] = values[i];
        return source;
    }

    inline void check_values(hpx::partitioned_vector<int> const& actual,
        std::vector<int> const& expected)
    {
        for (std::size_t i = 0; i != expected.size(); ++i)
            HPX_TEST_EQ(static_cast<int>(actual[i]), expected[i]);
    }

    template <typename Algorithm, typename Check>
    void exercise(Algorithm algorithm, Check verify_range)
    {
        // Adjacent equivalent values span partitions. Unequal values within
        // the same decade also make the order of equivalent elements observable.
        std::vector<int> values{21, 20, 2, 2, 2, 13, 11, 2, 2, 22, 23, 24, 2, 2,
            3, 12, 13, 25, 2, 2, 2, 18, 11, 2};
        auto sequential = [&](auto... args) {
            static_assert(requires { hpx_invoke(algorithm, args...); });
            return algorithm(args...);
        };
        auto parallel = [&](auto... args) {
            static_assert(requires {
                hpx_invoke(algorithm, hpx::execution::par, args...);
            });
            return algorithm(hpx::execution::par, args...);
        };
        auto task = [&](auto... args) {
            return algorithm(hpx::execution::par(hpx::execution::task), args...)
                .get();
        };
        verify_range(sequential, values, 2, 0);
        verify_range(sequential, values, 1, 17);
        verify_range(parallel, values, 0, 24);
        verify_range(task, values, 1, 22);
        verify_range(task, std::vector<int>(24, 2), 0, 24);
        verify_range(parallel, std::vector<int>(24, 3), 0, 24);
    }
}    // namespace selection_tests
