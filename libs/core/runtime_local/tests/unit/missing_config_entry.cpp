//  Copyright (c) 2026 Arpit Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Asking the configuration of a running runtime for a missing entry or section
// has to throw. The handlers the runtime installs for exceptions read the
// configuration themselves, so it must not be locked anymore at that point.

#include <hpx/init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <string>

template <typename F>
void test_missing(std::string const& name, hpx::error expected, F&& f)
{
    hpx::error caught = hpx::error::success;
    std::string what;
    try
    {
        f(name);
    }
    catch (hpx::exception const& e)
    {
        caught = e.get_error();
        what = e.what();
    }
    HPX_TEST(caught == expected);

    // the message names what was looked for
    std::string const last = name.substr(name.find_last_of('.') + 1);
    HPX_TEST(what.find(last) != std::string::npos);

    // the configuration is still usable
    hpx::set_config_entry("missing_config_entry.test", name);
    HPX_TEST_EQ(hpx::get_config_entry("missing_config_entry.test", ""), name);
}

int hpx_main()
{
    hpx::util::section& cfg = hpx::get_runtime().get_config();
    hpx::util::section const& const_cfg = cfg;

    // no section, unknown section, known section, known nested section
    for (std::string const name :
        {"no_such_name", "no_such_section.name", "hpx.no_such_name",
            "hpx.no_such_section.name", "hpx.stacks.no_such_name"})
    {
        test_missing(name, hpx::error::bad_parameter,
            [&](std::string const& n) { cfg.get_entry(n); });
        test_missing(name, hpx::error::bad_parameter,
            [&](std::string const& n) { cfg.get_section(n); });
        test_missing(name, hpx::error::bad_parameter,
            [&](std::string const& n) { const_cfg.get_section(n); });
    }

    // changing entries that don't exist
    for (std::string const name : {"no_such_name", "hpx.no_such_name"})
    {
        test_missing(name, hpx::error::no_success,
            [&](std::string const& n) { cfg.parse("test", n + "=1"); });
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
