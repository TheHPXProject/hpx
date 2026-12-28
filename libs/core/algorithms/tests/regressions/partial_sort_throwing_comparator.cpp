//  Copyright (c) 2026 Arpit Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// partial_sort used to terminate the program if the comparison function threw
// while the pivot element was selected.

#include <hpx/algorithm.hpp>
#include <hpx/exception.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <stdexcept>
#include <vector>

template <typename Sort>
void test_throw(std::size_t size, Sort&& sort)
{
    // the first comparisons select the pivot element
    for (int throw_at : {1, 2, 3, 20})
    {
        std::vector<int> values;
        for (std::size_t i = 0; i != size; ++i)
        {
            values.push_back(static_cast<int>((i * 7919) % 10007));
        }

        std::atomic<int> count(0);
        auto comp = [&count, throw_at](int lhs, int rhs) {
            if (++count == throw_at)
            {
                throw std::runtime_error("comparison failed");
            }
            return lhs < rhs;
        };

        bool caught = false;
        try
        {
            sort(values, comp);
        }
        catch (hpx::exception_list const& e)
        {
            caught = true;
            HPX_TEST_EQ(e.size(), std::size_t(1));
        }
        HPX_TEST(caught);
    }
}

template <typename ExPolicy>
void test_policy(ExPolicy policy, std::size_t size)
{
    test_throw(size, [&](std::vector<int>& values, auto comp) {
        hpx::partial_sort(
            policy, values.begin(), values.begin() + 50, values.end(), comp);
    });
}

int hpx_main()
{
    // larger ranges select the pivot differently
    for (std::size_t size : {100, 10000})
    {
        test_throw(size, [](std::vector<int>& values, auto comp) {
            hpx::partial_sort(
                values.begin(), values.begin() + 50, values.end(), comp);
        });
        test_policy(hpx::execution::seq, size);
        test_policy(hpx::execution::par, size);
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
