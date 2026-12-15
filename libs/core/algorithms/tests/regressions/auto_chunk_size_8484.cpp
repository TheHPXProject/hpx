//  Copyright (c) 2026 LSUDOKO
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// With auto_chunk_size(n) where n is at least the number of elements, the
// chunk used for measuring ran past the end of the sequence, and if it covered
// all elements the chunk size was calculated for zero elements, which divided
// by zero (see #8484).

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <numeric>
#include <vector>

constexpr std::size_t num_elements = 10;

template <typename ExPolicy>
void test_auto_chunk_size(ExPolicy&& policy)
{
    // the algorithms get only the first num_elements elements
    std::vector<int> v(10 * num_elements, 0);
    auto const first = v.begin();
    auto const last = v.begin() + num_elements;

    hpx::for_each(policy, first, last, [](int& x) { ++x; });
    HPX_TEST_EQ(
        std::count(first, last, 1), static_cast<std::ptrdiff_t>(num_elements));
    HPX_TEST_EQ(std::count(last, v.end(), 0),
        static_cast<std::ptrdiff_t>(v.size() - num_elements));

    hpx::fill(policy, first, last, 2);
    HPX_TEST_EQ(
        std::count(first, last, 2), static_cast<std::ptrdiff_t>(num_elements));
    HPX_TEST_EQ(std::count(last, v.end(), 0),
        static_cast<std::ptrdiff_t>(v.size() - num_elements));

    HPX_TEST_EQ(hpx::reduce(policy, first, last, 0),
        static_cast<int>(2 * num_elements));

    std::atomic<std::size_t> calls(0);
    hpx::experimental::for_loop(
        policy, std::size_t(0), num_elements, [&](std::size_t) { ++calls; });
    HPX_TEST_EQ(calls.load(), num_elements);
}

int hpx_main()
{
    using hpx::execution::par;
    using hpx::execution::experimental::auto_chunk_size;
    using hpx::execution::experimental::persistent_auto_chunk_size;

    // the test chunk covers exactly all elements
    test_auto_chunk_size(par.with(auto_chunk_size(num_elements)));

    // the test chunk is larger than the sequence
    test_auto_chunk_size(par.with(auto_chunk_size(10 * num_elements)));
    test_auto_chunk_size(par.with(persistent_auto_chunk_size(
        std::chrono::microseconds(200), 10 * num_elements)));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
