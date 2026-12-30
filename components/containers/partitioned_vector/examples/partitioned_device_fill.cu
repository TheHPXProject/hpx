//  Copyright (c) 2026 Ryan Thomas
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/modules/thrust.hpp>

#include <hpx/components/containers/partitioned_vector_thrust/partitioned_vector_thrust.hpp>
#include <thrust/device_vector.h>

HPX_REGISTER_PARTITIONED_VECTOR(
    int, thrust::device_vector<int>, int_device_vector)

int hpx_main(int, char**)
{
    hpx::partitioned_vector<int, thrust::device_vector<int>> v(
        1024, hpx::container_layout(hpx::find_all_localities()));

    hpx::fill(hpx::thrust::thrust_device, v.begin(), v.end(), 1);
    return hpx::finalize();
}

int main(int argc, char** argv)
{
    return hpx::init(hpx_main, argc, argv);
}
