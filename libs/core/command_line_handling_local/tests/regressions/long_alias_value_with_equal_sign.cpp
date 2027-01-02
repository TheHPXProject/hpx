//  Copyright (c) 2027 Arpit Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The value given to an alias of a long option may contain equal signs.

#include <hpx/config.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <string>
#include <vector>

int hpx_main()
{
    HPX_TEST_EQ(hpx::get_config_entry("hpx.test.first", ""), std::string("42"));
    HPX_TEST_EQ(
        hpx::get_config_entry("hpx.test.second", ""), std::string("a=b"));

    return hpx::local::finalize();
}

int main(int, char* argv[])
{
    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.commandline.aliases.--cfg!=--hpx:ini"};

    std::string first = "--cfg=hpx.test.first!=42";
    std::string second = "--cfg=hpx.test.second!=a=b";
    std::vector<char*> args = {argv[0], first.data(), second.data(), nullptr};

    HPX_TEST_EQ(hpx::local::init(hpx_main, static_cast<int>(args.size()) - 1,
                    args.data(), init_args),
        0);

    return hpx::util::report_errors();
}
