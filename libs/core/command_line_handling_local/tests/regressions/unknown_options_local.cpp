//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Command line options that nobody has registered are refused, unless
// hpx.commandline.allow_unknown is set.

#include <hpx/config.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/testing.hpp>

#include <string>
#include <vector>

bool invoked = false;

int hpx_main(hpx::program_options::variables_map&)
{
    invoked = true;
    return hpx::local::finalize();
}

// Returns whether hpx_main has run. HPX has to report an error if it hasn't.
bool runs(char* name, std::string option, std::vector<std::string> cfg = {})
{
    hpx::program_options::options_description desc("options");
    desc.add_options()(
        "known", hpx::program_options::value<int>(), "a registered option");

    cfg.emplace_back("hpx.os_threads=2");

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc;
    init_args.cfg = cfg;

    char* argv[] = {name, option.data(), nullptr};

    invoked = false;
    int const result = hpx::local::init(hpx_main, 2, argv, init_args);
    HPX_TEST_EQ(result == 0, invoked);

    return invoked;
}

int main(int, char* argv[])
{
    HPX_TEST(runs(argv[0], "--known=1"));

    HPX_TEST(!runs(argv[0], "--unknown=1"));
    HPX_TEST(
        runs(argv[0], "--unknown=1", {"hpx.commandline.allow_unknown!=1"}));

    // comes last, as HPX can't be started again after this error
    HPX_TEST(!runs(argv[0], "--known=text"));

    return hpx::util::report_errors();
}
