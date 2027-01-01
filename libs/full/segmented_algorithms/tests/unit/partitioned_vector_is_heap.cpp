//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx_main.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <functional>
#include <vector>

#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

namespace {

    template <typename Policy>
    void test_policy(Policy policy, hpx::partitioned_vector<int>& values)
    {
        auto const first = values.begin();
        auto const last = values.end();
        auto result = hpx::is_heap(policy, first, last);
        if constexpr (hpx::is_async_execution_policy_v<Policy>)
            HPX_TEST(!result.get());
        else
            HPX_TEST(!result);
    }

    void test_heap(std::vector<hpx::id_type> const& localities)
    {
        hpx::partitioned_vector<int> values(10, 5,
            hpx::explicit_container_layout(
                {2, 3, 5}, {localities[0], localities[1], localities[0]}));

        HPX_TEST(hpx::is_heap(values.begin(), values.end()));
        HPX_TEST(hpx::ranges::is_heap(values.begin(), values.end()));
        HPX_TEST(hpx::is_heap(values.begin(), values.begin()));

        values[2] = 6;
        HPX_TEST(!hpx::is_heap(values.begin(), values.end()));
        test_policy(hpx::execution::seq, values);
        test_policy(hpx::execution::par, values);
        test_policy(hpx::execution::seq(hpx::execution::task), values);
        test_policy(hpx::execution::par(hpx::execution::task), values);
        HPX_TEST(!hpx::ranges::is_heap(values.begin(), values.end()));

        values[2] = 5;
        HPX_TEST(hpx::is_heap(values.begin(), values.end()));
        HPX_TEST(hpx::ranges::is_heap(values.begin(), values.end(),
            std::less<>{}, [](int value) { return value / 10; }));
        HPX_TEST(hpx::ranges::is_heap(hpx::execution::par(hpx::execution::task),
            values.begin(), values.end())
                .get());

        // The heap root is the first iterator of the requested subrange.
        values[0] = 0;
        HPX_TEST(!hpx::is_heap(values.begin(), values.end()));
        HPX_TEST(hpx::is_heap(values.begin() + 1, values.end()));
    }
}    // namespace

int main()
{
    auto const localities = hpx::find_all_localities();
    HPX_TEST(localities.size() >= 2);
    if (localities.size() < 2)
        return hpx::util::report_errors();

    test_heap(localities);
    return hpx::util::report_errors();
}
