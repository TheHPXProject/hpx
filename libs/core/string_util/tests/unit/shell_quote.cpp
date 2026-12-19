//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/string_util.hpp>
#include <hpx/modules/testing.hpp>

#include <string>

int main()
{
    using hpx::string_util::shell_quote;

    HPX_TEST_EQ(shell_quote(""), std::string(R"('')"));
    HPX_TEST_EQ(shell_quote("plain"), std::string(R"('plain')"));
    HPX_TEST_EQ(shell_quote("a b"), std::string(R"('a b')"));
    HPX_TEST_EQ(shell_quote(R"($HOME;"*"\)"), std::string(R"('$HOME;"*"\')"));
    HPX_TEST_EQ(shell_quote("it's"), std::string(R"('it'\''s')"));
    HPX_TEST_EQ(shell_quote("'"), std::string(R"(''\''')"));

    // into a buffer
    char buffer[16] = {};
    char* const end = shell_quote("it's", buffer);
    HPX_TEST_EQ(std::string(buffer, end), shell_quote("it's"));

    return hpx::util::report_errors();
}
