//  Copyright (c) 2026 Arpit Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Assigning a section replaces what the section held before. It used to keep
// the entries and sections the assigned section doesn't have.

#include <hpx/config.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/testing.hpp>

#include <string>

void test_replaces_contents()
{
    hpx::util::section target;
    target.add_entry("old", "1");
    target.add_entry("both", "1");
    target.add_entry("sec.old", "1");
    target.add_entry("old_sec.entry", "1");

    hpx::util::section source;
    source.add_entry("both", "2");
    source.add_entry("sec.entry", "2");

    target = source;

    HPX_TEST(!target.has_entry("old"));
    HPX_TEST(!target.has_entry("sec.old"));
    HPX_TEST(!target.has_section("old_sec"));
    HPX_TEST_EQ(target.get_entry("both"), std::string("2"));
    HPX_TEST_EQ(target.get_entry("sec.entry"), std::string("2"));

    // the source is unchanged
    HPX_TEST_EQ(source.get_entry("both"), std::string("2"));
    HPX_TEST_EQ(source.get_entry("sec.entry"), std::string("2"));
}

void test_assign_empty()
{
    hpx::util::section target;
    target.add_entry("sec.entry", "1");

    target = hpx::util::section();

    HPX_TEST(target.get_entries().empty());
    HPX_TEST(target.get_sections().empty());
}

void test_self_assignment()
{
    hpx::util::section sec;
    sec.add_entry("sec.entry", "1");

    hpx::util::section const& same = sec;
    sec = same;

    HPX_TEST_EQ(sec.get_entry("sec.entry"), std::string("1"));
}

// the assigned section is part of the one it replaces
void test_assign_own_section()
{
    hpx::util::section sec;
    sec.add_entry("entry", "1");
    sec.add_entry("sec.inner.entry", "2");

    sec = *sec.get_section("sec");

    HPX_TEST(!sec.has_entry("entry"));
    HPX_TEST(!sec.has_section("sec"));
    HPX_TEST_EQ(sec.get_entry("inner.entry"), std::string("2"));
}

int main()
{
    test_replaces_contents();
    test_assign_empty();
    test_self_assignment();
    test_assign_own_section();

    return hpx::util::report_errors();
}
