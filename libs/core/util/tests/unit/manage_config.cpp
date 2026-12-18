//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/testing.hpp>
#include <hpx/modules/util.hpp>

#include <cstddef>
#include <string>

namespace {

    void test_basic_entries()
    {
        hpx::util::manage_config const cfg(
            {" hpx.foo! = bar ", "hpx.empty = "});

        HPX_TEST_EQ(cfg.config_.size(), std::size_t(2));
        HPX_TEST_EQ(cfg.config_.at("hpx.foo"), "bar");
        HPX_TEST_EQ(cfg.config_.at("hpx.empty"), "");
    }

    void test_empty_key()
    {
        hpx::util::manage_config const cfg({"=value"});

        HPX_TEST_EQ(cfg.config_.size(), std::size_t(1));
        HPX_TEST_EQ(cfg.config_.at(""), "value");
    }

    void test_entry_without_equals()
    {
        hpx::util::manage_config const cfg({"hpx.flag"});

        HPX_TEST_EQ(cfg.config_.size(), std::size_t(1));
        HPX_TEST_EQ(cfg.config_.at("hpx.flag"), "");
    }
}    // namespace

int main()
{
    test_basic_entries();
    test_empty_key();
    test_entry_without_equals();

    return hpx::util::report_errors();
}
