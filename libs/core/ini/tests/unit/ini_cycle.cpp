//  Copyright (c) 2026 Arpit Singh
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

#include <cstdlib>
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

    // nested key references
    sec.add_entry("x.name", "x.value");
    HPX_TEST_EQ(sec.expand("$[$[x.name]]"), std::string("value"));
    HPX_TEST_EQ(sec.expand("${HPX_INI_CYCLE_TEST_UNSET:$[x.value]}"),
        std::string("value"));

    // an expansion still works after a cyclic one has thrown
    sec.add_entry("cyc.a", "$[cyc.b]");
    sec.add_entry("cyc.b", "$[cyc.a]");
    test_throws_bad_parameter([&sec]() { sec.get_entry("cyc.a"); });
    HPX_TEST_EQ(sec.expand("$[x.value]"), std::string("value"));
}

void test_flat_expressions()
{
    hpx::util::section sec;
    sec.add_entry("x.value", "value");

    std::string braces;
    std::string brackets;
    std::string expected_braces;
    std::string expected_brackets;
    for (int i = 0; i != 100; ++i)
    {
        braces += "${:x}";
        brackets += "$[x.value]";
        expected_braces += 'x';
        expected_brackets += "value";
    }

    HPX_TEST_EQ(sec.expand(braces), expected_braces);
    HPX_TEST_EQ(sec.expand(brackets), expected_brackets);

    // add_entry and parse expand values through expand_only
    sec.add_entry("a.braces", braces);
    HPX_TEST_EQ(sec.get_entry("a.braces"), expected_braces);
    // Expand bracket siblings during insertion through the previous value.
    auto& x = *sec.get_section("x");
    x.add_entry("value", brackets);
    HPX_TEST_EQ(x.get_entry("value"), expected_brackets);

    sec.parse("test.ini", "a.parsed.braces=" + braces, false);
    HPX_TEST_EQ(sec.get_entry("a.parsed.braces"), expected_braces);
    x.add_entry("value", "value");
    x.parse("test.ini", "value=" + brackets, false);
    HPX_TEST_EQ(x.get_entry("value"), expected_brackets);
}

void test_empty_replacement()
{
#if defined(_WIN32)
    _putenv_s("HPX_INI_CYCLE_TEST_UNSET", "");
    _putenv_s("HPX_INI_CYCLE_TEST_VALUE", "value");
#else
    ::unsetenv("HPX_INI_CYCLE_TEST_UNSET");
    ::setenv("HPX_INI_CYCLE_TEST_VALUE", "value", 1);
#endif

    hpx::util::section sec;
    sec.add_entry("x.value", "value");
    std::string const brackets = "$[missing]$[x.value]";
    std::string const braces =
        "${HPX_INI_CYCLE_TEST_UNSET}${HPX_INI_CYCLE_TEST_VALUE}";
    HPX_TEST_EQ(sec.expand(brackets), std::string("value"));
    HPX_TEST_EQ(sec.expand(braces), std::string("value"));

    sec.add_entry("a.brackets", brackets);
    sec.add_entry("a.braces", braces);
    HPX_TEST_EQ(sec.get_entry("a.brackets"), std::string("value"));
    HPX_TEST_EQ(sec.get_entry("a.braces"), std::string("value"));

    sec.parse("test.ini", "a.parsed.brackets=" + brackets, false);
    sec.parse("test.ini", "a.parsed.braces=" + braces, false);
    HPX_TEST_EQ(sec.get_entry("a.parsed.brackets"), std::string("value"));
    HPX_TEST_EQ(sec.get_entry("a.parsed.braces"), std::string("value"));

    sec.add_entry("a.self", "");
    sec.add_entry("a.self", "$[a.self]$[a.self]$[x.value]");
    HPX_TEST_EQ(sec.get_entry("a.self"), std::string("value"));
    sec.add_entry("a.self", "");
    sec.parse("test.ini", "a.self=$[a.self]$[a.self]$[x.value]", false);
    HPX_TEST_EQ(sec.get_entry("a.self"), std::string("value"));

#if defined(_WIN32)
    _putenv_s("HPX_INI_CYCLE_TEST_VALUE", "");
#else
    ::unsetenv("HPX_INI_CYCLE_TEST_VALUE");
#endif
}

int main()
{
    test_mutual_reference();
    test_parse();
    test_normal_expansion();
    test_flat_expressions();
    test_empty_replacement();
    return hpx::util::report_errors();
}
