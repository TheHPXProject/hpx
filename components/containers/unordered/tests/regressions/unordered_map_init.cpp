//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Creating an unordered_map added partitions to its list of partitions while
// continuations were already writing to that list, which corrupted memory if
// the list had to grow.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_finalize.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/include/unordered_map.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <vector>

HPX_REGISTER_UNORDERED_MAP(int, double)

int hpx_main()
{
    constexpr int num_maps = 200;
    constexpr std::size_t num_partitions = 65;
    constexpr int num_values = 10;

    std::vector<hpx::id_type> const here = {hpx::find_here()};

    for (int i = 0; i != num_maps; ++i)
    {
        hpx::unordered_map<int, double> m(
            hpx::container_layout(num_partitions, here));

        for (int key = 0; key != num_values; ++key)
        {
            m.set_value(hpx::launch::sync, key, key + 0.5);
        }
        for (int key = 0; key != num_values; ++key)
        {
            HPX_TEST_EQ(m.get_value(hpx::launch::sync, key), key + 0.5);
        }
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
#endif
