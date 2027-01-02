//  Copyright (c) 2026 Suchi Shah
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/testing.hpp>
#include <hpx/modules/util.hpp>

#include <map>
#include <string>

namespace {

    // minimal stand-in for a configuration section
    struct test_config
    {
        std::map<std::string, std::string> entries;

        std::string get_entry(
            std::string const& key, std::string const& dflt) const
        {
            auto const it = entries.find(key);
            return it != entries.end() ? it->second : dflt;
        }
    };

    // a valid number is converted
    void test_valid_number()
    {
        test_config const cfg{{{"threads", "4"}}};

        HPX_TEST_EQ(hpx::util::get_entry_as<int>(cfg, "threads", 7), 4);
    }

    // a missing or empty entry returns the default value
    void test_missing_or_empty()
    {
        test_config const cfg{{{"threads", ""}}};

        HPX_TEST_EQ(hpx::util::get_entry_as<int>(cfg, "threads", 7), 7);
        HPX_TEST_EQ(hpx::util::get_entry_as<int>(cfg, "missing", 7), 7);
    }

    // an entry that is not a valid number returns the default value
    void test_invalid_number()
    {
        test_config const cfg{{{"text", "abc"}, {"mixed", "4abc"}}};
        HPX_TEST_EQ(hpx::util::get_entry_as<int>(cfg, "text", 7), 7);
        HPX_TEST_EQ(hpx::util::get_entry_as<int>(cfg, "mixed", 7), 7);
    }
}    // namespace

int main()
{
    test_valid_number();
    test_missing_or_empty();
    test_invalid_number();
    return hpx::util::report_errors();
}
