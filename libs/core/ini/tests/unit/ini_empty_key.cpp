//  Copyright (c) 2026 LSUDOKO
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// See #8504. An expansion with an empty key and a default, "$[:default]" or
// "${:default}", expands to the default. It used to loop until the memory ran
// out.

#include <hpx/config.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/testing.hpp>

#include <string>

void test_add_entry()
{
    hpx::util::section sec;
    sec.add_entry("a.bracket", "$[:x]");
    sec.add_entry("a.brace", "${:x}");
    sec.add_entry("a.empty_default", "$[:]");
    sec.add_entry("a.inside", "before $[:x] after");

    HPX_TEST_EQ(sec.get_entry("a.bracket"), std::string("x"));
    HPX_TEST_EQ(sec.get_entry("a.brace"), std::string("x"));
    HPX_TEST_EQ(sec.get_entry("a.empty_default"), std::string());
    HPX_TEST_EQ(sec.get_entry("a.inside"), std::string("before x after"));
}

void test_parse()
{
    // the way --hpx:ini and configuration files set a value
    hpx::util::section sec;
    sec.parse("<test>", "a.value! = $[:x]");

    HPX_TEST_EQ(sec.get_entry("a.value"), std::string("x"));
}

void test_expand()
{
    hpx::util::section sec;

    HPX_TEST_EQ(sec.expand("$[:x]"), std::string("x"));
    HPX_TEST_EQ(sec.expand("${:x}"), std::string("x"));
    HPX_TEST_EQ(sec.get_entry("a.missing", "$[:x]"), std::string("x"));

    // a key with a default still works, and so does an escaped ':'
    sec.add_entry("x.value", "value");
    HPX_TEST_EQ(sec.expand("$[x.value:y]"), std::string("value"));
    HPX_TEST_EQ(sec.expand("$[x.missing:y]"), std::string("y"));
    HPX_TEST_EQ(sec.expand("$[x\\:y]"), std::string());
}

int main()
{
    test_add_entry();
    test_parse();
    test_expand();

    return hpx::util::report_errors();
}
