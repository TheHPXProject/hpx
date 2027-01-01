//  Copyright (c) 2022 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// (c) Copyright John R. Bandela 2001.

// See http://www.boost.org for updates, documentation, and revision history.

#include <hpx/modules/string_util.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <array>
#include <iterator>
#include <string>
#include <vector>

int main()
{
    using namespace hpx::string_util;

    // Use tokenizer
    {
        std::string const test_string = ";;Hello|world||-foo--bar;yow;baz|";
        std::string answer[] = {"Hello", "world", "foo", "bar", "yow", "baz"};
        using Tok = tokenizer<char_separator<char>>;
        char_separator<char> sep("-;|");
        Tok t(test_string, sep);
        HPX_TEST(std::equal(t.begin(), t.end(), answer));

        tokenizer const ptr_tokens(
            test_string.data(), test_string.data() + test_string.size(), sep);
        HPX_TEST(std::ranges::equal(ptr_tokens, answer));
    }

    {
        std::string const test_string = ";;Hello|world||-foo--bar;yow;baz|";
        std::string answer[] = {"", "", "Hello", "|", "world", "|", "", "|", "",
            "foo", "", "bar", "yow", "baz", "|", ""};
        using Tok = tokenizer<char_separator<char>>;
        char_separator<char> sep("-;", "|", empty_token_policy::keep);
        Tok t(test_string, sep);
        HPX_TEST(std::equal(t.begin(), t.end(), answer));
    }

    {
        std::string const test_string = "This,,is, a.test..";
        std::string answer[] = {"This", "is", "a", "test"};
        using Tok = tokenizer<char_delimiters_separator<char>>;
        Tok t(test_string);
        HPX_TEST(std::equal(t.begin(), t.end(), answer));
    }

    {
        std::string const test_string =
            "Field 1,\"embedded,comma\",quote \\\", escape \\\\";
        std::string answer[] = {
            "Field 1", "embedded,comma", "quote \"", " escape \\"};
        using Tok = tokenizer<escaped_list_separator<char>>;
        Tok t(test_string);
        HPX_TEST(std::equal(t.begin(), t.end(), answer));
    }

    {
        std::string const test_string = ",1,;2\\\";3\\;,4,5^\\,\'6,7\';";
        std::string answer[] = {
            "", "1", "", "2\"", "3;", "4", "5\\", "6,7", ""};
        using Tok = tokenizer<escaped_list_separator<char>>;
        escaped_list_separator<char> sep("\\^", ",;", "\"\'");
        Tok t(test_string, sep);
        HPX_TEST(std::equal(t.begin(), t.end(), answer));
    }

    {
        std::string const test_string = "12252001";
        std::string answer[] = {"12", "25", "2001"};
        using Tok = tokenizer<offset_separator>;
        std::array<int, 3> offsets = {{2, 2, 4}};
        offset_separator func(offsets.begin(), offsets.end());
        Tok t(test_string, func);
        HPX_TEST(std::equal(t.begin(), t.end(), answer));

        tokenizer const ptr_tokens(
            test_string.data(), test_string.data() + test_string.size(), func);
        HPX_TEST(std::ranges::equal(ptr_tokens, answer));
    }

    // Use token_iterator_generator
    {
        std::string const test_string = "This,,is, a.test..";
        std::string answer[] = {"This", "is", "a", "test"};
        using Iter =
            token_iterator_generator<char_delimiters_separator<char>>::type;
        Iter begin = make_token_iterator<std::string>(test_string.begin(),
            test_string.end(), char_delimiters_separator<char>());
        Iter end;
        HPX_TEST(std::equal(begin, end, answer));
    }

    {
        std::string const test_string =
            "Field 1,\"embedded,comma\",quote \\\", escape \\\\";
        std::string answer[] = {
            "Field 1", "embedded,comma", "quote \"", " escape \\"};
        using Iter =
            token_iterator_generator<escaped_list_separator<char>>::type;
        Iter begin = make_token_iterator<std::string>(test_string.begin(),
            test_string.end(), escaped_list_separator<char>());
        Iter begin_c(begin);
        Iter end;
        HPX_TEST(std::equal(begin, end, answer));

        while (begin_c != end)
        {
            HPX_TEST(begin_c.at_end() == 0);
            ++begin_c;
        }
        HPX_TEST(begin_c.at_end());
    }

    {
        std::string const test_string = "12252001";
        std::string answer[] = {"12", "25", "2001"};
        using Iter = token_iterator_generator<offset_separator>::type;
        std::array<int, 3> offsets = {{2, 2, 4}};
        offset_separator func(offsets.begin(), offsets.end());
        Iter begin = make_token_iterator<std::string>(
            test_string.begin(), test_string.end(), func);
        Iter end = make_token_iterator<std::string>(
            test_string.end(), test_string.end(), func);
        HPX_TEST(std::equal(begin, end, answer));
    }

    // Test copying
    {
        std::string const test_string = "abcdef";
        token_iterator_generator<offset_separator>::type beg, end, other;
        std::array<int, 3> ar = {{1, 2, 3}};
        offset_separator f(ar.begin(), ar.end());
        beg = make_token_iterator<std::string>(
            test_string.begin(), test_string.end(), f);

        ++beg;
        other = beg;
        ++other;

        HPX_TEST(*beg == "bc");
        HPX_TEST(*other == "def");

        other = make_token_iterator<std::string>(
            test_string.begin(), test_string.end(), f);

        HPX_TEST(*other == "a");
    }

    // Test non-default constructed char_separator
    {
        std::string const test_string = "how,are you, doing";
        std::string answer[] = {"how", ",", "are you", ",", " doing"};
        tokenizer t(
            test_string, char_delimiters_separator<char>(true, ",", ""));
        HPX_TEST(std::equal(t.begin(), t.end(), answer));
    }

    // offset_separator with return_partial_last = false suppresses trailing
    // partial tokens of any length < c, including length c - 1
    {
        std::string const s = "abcde";
        offset_separator sep({3}, true, false);
        tokenizer<offset_separator> t(s, sep);
        std::vector<std::string> const tokens(t.begin(), t.end());
        std::vector<std::string> const expected = {"abc"};
        HPX_TEST(tokens == expected);
    }
    {
        std::string const s = "abXY";
        offset_separator sep({2, 3}, false, false);
        tokenizer<offset_separator> t(s, sep);
        std::vector<std::string> const tokens(t.begin(), t.end());
        std::vector<std::string> const expected = {"ab"};
        HPX_TEST(tokens == expected);
    }
    {
        std::string const s = "abcdef";
        offset_separator sep({3}, true, false);
        tokenizer<offset_separator> t(s, sep);
        std::vector<std::string> const tokens(t.begin(), t.end());
        std::vector<std::string> const expected = {"abc", "def"};
        HPX_TEST(tokens == expected);
    }
    {
        std::string const s = "abcde";
        offset_separator sep({3}, true, true);
        tokenizer<offset_separator> t(s, sep);
        std::vector<std::string> const tokens(t.begin(), t.end());
        std::vector<std::string> const expected = {"abc", "de"};
        HPX_TEST(tokens == expected);
    }

    // char_separator::reset() resets m_output_done so reusing a separator
    // with empty_token_policy::keep preserves leading empty tokens
    {
        char_separator<char> sep(",", "", empty_token_policy::keep);
        std::string const s1 = "x";
        auto it = s1.begin();
        std::string tok;
        HPX_TEST(sep(it, s1.end(), tok));
        HPX_TEST_EQ(tok, std::string("x"));

        // Direct reset() reuse
        sep.reset();
        std::string const s2 = ",a";
        auto it2 = s2.begin();
        HPX_TEST(sep(it2, s2.end(), tok));
        HPX_TEST_EQ(tok, std::string(""));

        // Reusing a separator whose m_output_done is true in a new tokenizer
        tokenizer<char_separator<char>> t(s2, sep);
        std::vector<std::string> const tokens(t.begin(), t.end());
        std::vector<std::string> const expected = {"", "a"};
        HPX_TEST(tokens == expected);
    }

    // Default char_separator and char_delimiters_separator must handle
    // non-ASCII (high-bit) bytes safely on platforms with signed char
    {
        std::string const utf8 = "word\xC3\xA9, \xE2\x9C\x93!";
        {
            tokenizer<char_separator<char>> t(utf8);
            std::vector<std::string> const tokens(t.begin(), t.end());
            std::vector<std::string> const expected = {
                "word\xC3\xA9", ",", "\xE2\x9C\x93", "!"};
            HPX_TEST(tokens == expected);
        }
        {
            tokenizer<char_delimiters_separator<char>> t(utf8);
            std::vector<std::string> const tokens(t.begin(), t.end());
            std::vector<std::string> const expected = {
                "word\xC3\xA9", "\xE2\x9C\x93"};
            HPX_TEST(tokens == expected);
        }
    }

    return hpx::util::report_errors();
}
