//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/init_runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <numeric>
#include <vector>

int hpx_main()
{
    std::vector<int> data(128);
    std::iota(data.begin(), data.end(), 1);

#if defined(HPX_HAVE_DATAPAR)
    hpx::for_each(
        hpx::execution::simd, data.begin(), data.end(), [](auto& v) { v *= 2; });
    hpx::for_each(hpx::execution::par_simd, data.begin(), data.end(),
        [](auto& v) { v += 1; });

    for (std::size_t i = 0; i < data.size(); ++i)
    {
        HPX_TEST_EQ(data[i], static_cast<int>((i + 1) * 2 + 1));
    }
#else
    hpx::for_each(
        hpx::execution::par, data.begin(), data.end(), [](int& v) { v *= 2; });
    for (std::size_t i = 0; i < data.size(); ++i)
    {
        HPX_TEST_EQ(data[i], static_cast<int>((i + 1) * 2));
    }
#endif

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX local runtime exited with non-zero status");
    return hpx::util::report_errors();
}
