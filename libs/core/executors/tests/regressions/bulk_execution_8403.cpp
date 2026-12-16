//  Copyright (c) 2026 Anurag Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// #8403: Bulk execution spawns too few tasks when an executor asks for more
// cores than the pool has

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <vector>

int hpx_main()
{
    constexpr std::size_t num_pus = 8;

    auto exec = hpx::execution::experimental::with_processing_units_count(
        hpx::execution::parallel_executor{}, num_pus);

    std::vector<int> v(10000, 1);
    std::atomic<std::size_t> sum{0};

    hpx::for_each(hpx::execution::par.on(exec), v.begin(), v.end(),
        [&sum](int value) { sum += value; });

    HPX_TEST_EQ(sum.load(), v.size());
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
