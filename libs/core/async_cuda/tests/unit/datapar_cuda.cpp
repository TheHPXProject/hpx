//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The same algorithms called from a C++ source, with the packs of the
// configured datapar backend, and from a CUDA source, with the emulated ones,
// in one program.

#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include "datapar_cuda_algorithms.hpp"

void test_cuda_source();

int hpx_main()
{
    test_policies<int>();
    test_policies<double>();
    test_cuda_source();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
