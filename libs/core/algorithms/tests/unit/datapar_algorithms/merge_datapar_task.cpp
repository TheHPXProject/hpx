//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::merge with simd(task)

#include "merge_datapar_tests.hpp"

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    set_seed(vm);

    using namespace hpx::execution;

    test_merge(simd(task));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    return run_merge_tests(argc, argv, hpx_main);
}
