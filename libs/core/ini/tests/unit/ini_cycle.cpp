//  Copyright (c) 2026 LSUDOKU
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Cyclic references in ini values (a = $[b], b = $[a]) used to recurse until
// the stack overflowed. Expansion stops at a fixed depth and throws
// hpx::error::bad_parameter instead.

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/testing.hpp>

#include <string>
#include <vector>

namespace {

    template <typename F>
    void test_throws_bad_parameter(F&& f)
    {
        bool caught = false;
        try
        {
            f();
        }
        catch (hpx::exception const& e)
        {
            caught = e.get_error() == hpx::error::bad_parameter;
        }
        HPX_TEST(caught);
    }

}    // namespace

void test_mutual_reference()
{
    hpx::util::section sec;
    sec.add_entry("a", "$[b]");
    sec.add_entry("b", "$[a]");

    test_throws_bad_parameter([&sec]() { sec.get_entry("a"); });
    test_throws_bad_parameter([&sec]() { sec.get_entry("b"); });
    test_throws_bad_parameter([&sec]() { sec.expand("$[a]"); });
}

void test_parse()
{
    // the way --hpx:ini and configuration files set a value
    hpx::util::section sec;
    sec.parse("test.ini", std::vector<std::string>{"a=$[b]", "b=$[a]"}, false);

    test_throws_bad_parameter([&sec]() { sec.get_entry("a"); });
}

void test_normal_expansion()
{
    hpx::util::section sec;
    sec.add_entry("x.value", "value");
    sec.add_entry("a.copy", "$[x.value]");
    sec.add_entry("a.chain", "$[a.copy]");

    HPX_TEST_EQ(sec.get_entry("a.copy"), std::string("value"));
    HPX_TEST_EQ(sec.get_entry("a.chain"), std::string("value"));

    // an expansion still works after a cyclic one has thrown
    sec.add_entry("cyc.a", "$[cyc.b]");
    sec.add_entry("cyc.b", "$[cyc.a]");
    test_throws_bad_parameter([&sec]() { sec.get_entry("cyc.a"); });
    HPX_TEST_EQ(sec.expand("$[x.value]"), std::string("value"));
}

int main()
{
    test_mutual_reference();
    test_parse();
    test_normal_expansion();
    return hpx::util::report_errors();
}
