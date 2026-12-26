//  Copyright (c) 2026 Vaatsalya Srivastava
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/errors.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/util.hpp>

#include <regex>
#include <string>

namespace {
    // An invalid pattern must be reported through the error_code and
    // must not produce a result.
    void test_invalid_pattern(std::string const& pattern)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        std::string const result = hpx::util::regex_from_pattern(pattern, ec);

        HPX_TEST(ec);
        HPX_TEST_EQ(ec.value(), static_cast<int>(hpx::error::bad_parameter));
        HPX_TEST(result.empty());
    }

    void test_valid_pattern(
        std::string const& pattern, std::string const& expected_regex)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        std::string const result = hpx::util::regex_from_pattern(pattern, ec);

        HPX_TEST(!ec);
        HPX_TEST_EQ(result, expected_regex);
    }

    void test_matches(
        std::string const& pattern, std::string const& input, bool expected)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        std::string const result = hpx::util::regex_from_pattern(pattern, ec);

        HPX_TEST(!ec);
        HPX_TEST_EQ(std::regex_match(input, std::regex(result)), expected);
    }
}    // namespace

int main()
{
    // character set that is never closed because the pattern ends right
    // after the opening bracket
    test_invalid_pattern("[");
    test_invalid_pattern("foo[");

    // other unterminated or empty character sets
    test_invalid_pattern("[a");
    test_invalid_pattern("[!");
    test_invalid_pattern("[^");
    test_invalid_pattern("[]");
    test_invalid_pattern("[!]");
    test_invalid_pattern("[^]");
    test_invalid_pattern("[\\");
    test_invalid_pattern("[!\\");
    test_invalid_pattern("[^\\");
    test_invalid_pattern("[a\\");

    // a throwing call must throw bad_parameter
    HPX_TEST_THROW(hpx::util::regex_from_pattern("["), hpx::exception);
    HPX_TEST_THROW(hpx::util::regex_from_pattern("[!]"), hpx::exception);
    HPX_TEST_THROW(hpx::util::regex_from_pattern("[^]"), hpx::exception);

    // well-formed patterns keep working
    test_valid_pattern("[abc]", "[abc]");
    test_valid_pattern("[!abc]", "[^abc]");
    test_valid_pattern("[^abc]", "[^abc]");
    test_valid_pattern("foo*", "foo.*");

    // leading '^' or '!' negates, non-leading or escaped '^' is literal
    test_valid_pattern("[^a]", "[^a]");
    test_valid_pattern("[a^b]", "[a\\^b]");
    test_valid_pattern("[!^a]", "[^\\^a]");
    test_valid_pattern("[^^a]", "[^\\^a]");
    test_valid_pattern("[\\^a]", "[\\^a]");
    test_valid_pattern("[\\^]", "[\\^]");

    test_matches("[^a]", "a", false);
    test_matches("[^a]", "b", true);
    test_matches("[^a]", "^", true);
    test_matches("[a^b]", "^", true);
    test_matches("[a^b]", "c", false);
    test_matches("[!^a]", "^", false);
    test_matches("[!^a]", "a", false);
    test_matches("[!^a]", "b", true);
    test_matches("[^^a]", "^", false);
    test_matches("[^^a]", "a", false);
    test_matches("[^^a]", "b", true);
    test_matches("[\\^a]", "^", true);
    test_matches("[\\^a]", "a", true);
    test_matches("[\\^a]", "b", false);
    test_matches("[\\^]", "^", true);
    test_matches("[\\^]", "a", false);

    // unescaped '|' must be escaped so it matches literally
    test_valid_pattern("foo|bar", "foo\\|bar");
    test_matches("foo|bar", "foo|bar", true);
    test_matches("foo|bar", "foo", false);
    test_matches("foo|bar", "bar", false);

    // backslash escapes inside character sets
    test_valid_pattern("[a\\]b]", "[a\\]b]");
    test_valid_pattern("[\\]a]", "[\\]a]");
    test_valid_pattern("[!\\]a]", "[^\\]a]");
    test_valid_pattern("[a\\\\]", "[a\\\\]");
    test_valid_pattern("[a\\-z]", "[a\\-z]");
    test_valid_pattern("[\\d]", "[d]");

    test_matches("[a\\]b]", "]", true);
    test_matches("[a\\]b]", "a", true);
    test_matches("[a\\]b]", "c", false);
    test_matches("[!\\]a]", "]", false);
    test_matches("[!\\]a]", "b", true);
    test_matches("[a\\\\]", "\\", true);
    test_matches("[a\\-z]", "-", true);
    test_matches("[a\\-z]", "m", false);
    test_matches("[\\d]", "d", true);
    test_matches("[\\d]", "5", false);

    // backslash-escaped regex metacharacters must stay escaped
    test_valid_pattern("a\\.b", "a\\.b");
    test_valid_pattern("a\\*b", "a\\*b");
    test_valid_pattern("a\\?b", "a\\?b");
    test_valid_pattern("a\\\\b", "a\\\\b");
    test_valid_pattern("a\\[b\\]", "a\\[b\\]");
    test_valid_pattern("\\|", "\\|");
    test_valid_pattern("\\a", "a");

    test_matches("a\\.b", "axb", false);
    test_matches("a\\.b", "a.b", true);
    test_matches("a\\*b", "aaab", false);
    test_matches("a\\*b", "a*b", true);
    test_matches("a\\\\b", "a\\b", true);

    return hpx::util::report_errors();
}
