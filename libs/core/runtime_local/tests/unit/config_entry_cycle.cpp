//  Copyright (c) 2026 Arpit Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A cyclic reference in the configuration of a running runtime has to be
// reported as well. The handlers the runtime installs for exceptions read the
// configuration themselves, which is locked while an entry is expanded.

#include <hpx/init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <string>

void test_cycle(std::string const& a, std::string const& b)
{
    hpx::set_config_entry(a, "$[" + b + "]");
    hpx::set_config_entry(b, "$[" + a + "]");

    hpx::error caught = hpx::error::success;
    try
    {
        hpx::get_config_entry(a, "");
    }
    catch (hpx::exception const& e)
    {
        caught = e.get_error();
    }
    HPX_TEST(caught == hpx::error::bad_parameter);

    // the configuration is still usable
    hpx::set_config_entry(b, "value");
    HPX_TEST_EQ(hpx::get_config_entry(a, ""), std::string("value"));
}

int hpx_main()
{
    test_cycle("cycle_a", "cycle_b");
    test_cycle("cycle.a", "cycle.b");

    // an entry that is read while an exception is thrown
    std::string const attach = hpx::get_config_entry("hpx.attach_debugger", "");
    test_cycle("hpx.attach_debugger", "cycle.c");
    hpx::set_config_entry("hpx.attach_debugger", attach);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
