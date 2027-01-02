//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/runtime_distributed.hpp>

#include <iostream>

int add_one(int x)
{
    return x + 1;
}

HPX_PLAIN_ACTION(add_one, add_one_action)

int hpx_main()
{
    auto f = hpx::async<add_one_action>(hpx::find_here(), 41);
    int result = f.get();
    std::cout << "HPX Bazel static full test result: " << result << '\n';
    if (result != 42)
    {
        hpx::finalize();
        return 1;
    }
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    return hpx::init(argc, argv);
}
