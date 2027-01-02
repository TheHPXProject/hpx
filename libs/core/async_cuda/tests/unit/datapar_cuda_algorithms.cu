//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The datapar algorithms compiled by nvcc, see datapar_cuda.cpp.

// (first, it has to provide the packs without the other headers)
#include <hpx/experimental/emulate_simd.hpp>

#include "datapar_cuda_algorithms.hpp"

void test_cuda_source()
{
    test_policies<int>();
    test_policies<double>();
}
