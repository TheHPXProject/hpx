//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

import HPX.Core;

#if defined(HPX_HAVE_CXX_MODULE_STD)
import std;
#else
#include <iostream>
#endif

int hpx_main()
{
    auto f = hpx::async([] { return 42; });
    int result = f.get();
    std::cout << "HPX Bazel module test result: " << result << '\n';
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    return hpx::local::init(hpx_main, argc, argv);
}
