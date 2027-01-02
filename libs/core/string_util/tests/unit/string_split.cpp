//  Copyright (c) 2020      ETH Zurich
//  Copyright (c) 2002-2003 Pavol Droba
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/string_util.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <iostream>
#include <list>
#include <string>
#include <vector>

namespace {

    struct is_dash
    {
        bool operator()(char c) const noexcept
        {
            return c == '-';
        }

        bool operator()(wchar_t c) const noexcept
        {
            return c == L'-';
        }
    };

    template <typename Char>
    void test_character_predicate()
    {
        using string_type = std::basic_string<Char>;
        string_type const input{'a', '-', '-', 'b'};
        std::vector<string_type> tokens;

        hpx::string_util::split(tokens, input, is_dash{},
            hpx::string_util::token_compress_mode::on);

        HPX_TEST_EQ(tokens.size(), std::size_t(2));
        HPX_TEST(tokens[0] == string_type{'a'});
        HPX_TEST(tokens[1] == string_type{'b'});

        hpx::string_util::split(tokens, input, is_dash{},
            hpx::string_util::token_compress_mode::off);

        HPX_TEST_EQ(tokens.size(), std::size_t(3));
        HPX_TEST(tokens[0] == string_type{'a'});
        HPX_TEST(tokens[1].empty());
        HPX_TEST(tokens[2] == string_type{'b'});
    }
}    // namespace

int main()
{
    test_character_predicate<char>();
    test_character_predicate<wchar_t>();

    std::string str2("Xx-abc--xX-abb-xx");
    std::string str3("xx");
    std::string strempty("");
    char const* pch1 = "xx-abc--xx-abb";
    std::vector<std::string> tokens;

    // split tests
    hpx::string_util::split(tokens, str2, hpx::string_util::is_any_of("xX"),
        hpx::string_util::token_compress_mode::on);

    HPX_TEST_EQ(tokens.size(), std::size_t(4));
    HPX_TEST_EQ(tokens[0], std::string(""));
    HPX_TEST_EQ(tokens[1], std::string("-abc--"));
    HPX_TEST_EQ(tokens[2], std::string("-abb-"));
    HPX_TEST_EQ(tokens[3], std::string(""));

    hpx::string_util::split(tokens, str2, hpx::string_util::is_any_of("xX"),
        hpx::string_util::token_compress_mode::off);

    HPX_TEST_EQ(tokens.size(), std::size_t(7));
    HPX_TEST_EQ(tokens[0], std::string(""));
    HPX_TEST_EQ(tokens[1], std::string(""));
    HPX_TEST_EQ(tokens[2], std::string("-abc--"));
    HPX_TEST_EQ(tokens[3], std::string(""));
    HPX_TEST_EQ(tokens[4], std::string("-abb-"));
    HPX_TEST_EQ(tokens[5], std::string(""));
    HPX_TEST_EQ(tokens[6], std::string(""));

    hpx::string_util::split(tokens, pch1, hpx::string_util::is_any_of("x"),
        hpx::string_util::token_compress_mode::on);

    HPX_TEST_EQ(tokens.size(), std::size_t(3));
    HPX_TEST_EQ(tokens[0], std::string(""));
    HPX_TEST_EQ(tokens[1], std::string("-abc--"));
    HPX_TEST_EQ(tokens[2], std::string("-abb"));

    hpx::string_util::split(tokens, pch1, hpx::string_util::is_any_of("x"),
        hpx::string_util::token_compress_mode::off);

    HPX_TEST_EQ(tokens.size(), std::size_t(5));
    HPX_TEST_EQ(tokens[0], std::string(""));
    HPX_TEST_EQ(tokens[1], std::string(""));
    HPX_TEST_EQ(tokens[2], std::string("-abc--"));
    HPX_TEST_EQ(tokens[3], std::string(""));
    HPX_TEST_EQ(tokens[4], std::string("-abb"));

    hpx::string_util::split(tokens, str3, hpx::string_util::is_any_of(","),
        hpx::string_util::token_compress_mode::on);

    HPX_TEST_EQ(tokens.size(), std::size_t(1));
    HPX_TEST_EQ(tokens[0], std::string("xx"));

    hpx::string_util::split(tokens, str3, hpx::string_util::is_any_of(","),
        hpx::string_util::token_compress_mode::off);

    hpx::string_util::split(tokens, str3, hpx::string_util::is_any_of("xX"),
        hpx::string_util::token_compress_mode::on);

    HPX_TEST_EQ(tokens.size(), std::size_t(2));
    HPX_TEST_EQ(tokens[0], std::string(""));
    HPX_TEST_EQ(tokens[1], std::string(""));

    hpx::string_util::split(tokens, str3, hpx::string_util::is_any_of("xX"),
        hpx::string_util::token_compress_mode::off);

    HPX_TEST_EQ(tokens.size(), std::size_t(3));
    HPX_TEST_EQ(tokens[0], std::string(""));
    HPX_TEST_EQ(tokens[1], std::string(""));
    HPX_TEST_EQ(tokens[2], std::string(""));

    split(tokens, strempty, hpx::string_util::is_any_of(".:,;"),
        hpx::string_util::token_compress_mode::on);

    HPX_TEST(tokens.size() == 1);
    HPX_TEST(tokens[0] == std::string(""));

    split(tokens, strempty, hpx::string_util::is_any_of(".:,;"),
        hpx::string_util::token_compress_mode::off);

    HPX_TEST(tokens.size() == 1);
    HPX_TEST(tokens[0] == std::string(""));

    // If using a compiler that supports forwarding references, we should be
    // able to use rvalues, too
    hpx::string_util::split(tokens, std::string("Xx-abc--xX-abb-xx"),
        hpx::string_util::is_any_of("xX"),
        hpx::string_util::token_compress_mode::on);

    HPX_TEST_EQ(tokens.size(), std::size_t(4));
    HPX_TEST_EQ(tokens[0], std::string(""));
    HPX_TEST_EQ(tokens[1], std::string("-abc--"));
    HPX_TEST_EQ(tokens[2], std::string("-abb-"));
    HPX_TEST_EQ(tokens[3], std::string(""));

    hpx::string_util::split(tokens, std::string("Xx-abc--xX-abb-xx"),
        hpx::string_util::is_any_of("xX"),
        hpx::string_util::token_compress_mode::off);

    HPX_TEST_EQ(tokens.size(), std::size_t(7));
    HPX_TEST_EQ(tokens[0], std::string(""));
    HPX_TEST_EQ(tokens[1], std::string(""));
    HPX_TEST_EQ(tokens[2], std::string("-abc--"));
    HPX_TEST_EQ(tokens[3], std::string(""));
    HPX_TEST_EQ(tokens[4], std::string("-abb-"));
    HPX_TEST_EQ(tokens[5], std::string(""));
    HPX_TEST_EQ(tokens[6], std::string(""));

    // is_space with non-ASCII bytes (including 0xff) and wide strings
    hpx::string_util::split(tokens, std::string("alpha \t \xc3\xa9\xff\nbeta"),
        hpx::string_util::is_space{},
        hpx::string_util::token_compress_mode::on);
    HPX_TEST_EQ(tokens.size(), std::size_t(3));
    HPX_TEST_EQ(tokens[0], std::string("alpha"));
    HPX_TEST_EQ(tokens[1], std::string("\xc3\xa9\xff"));
    HPX_TEST_EQ(tokens[2], std::string("beta"));

    std::vector<std::wstring> wtokens;
    hpx::string_util::split(wtokens, std::wstring(L"one \t \u0100\ntwo"),
        hpx::string_util::is_space{},
        hpx::string_util::token_compress_mode::on);
    HPX_TEST_EQ(wtokens.size(), std::size_t(3));
    HPX_TEST(wtokens[0] == L"one");
    HPX_TEST(wtokens[1] == L"\u0100");
    HPX_TEST(wtokens[2] == L"two");

    // wide is_any_of(wchar_t const*) and non-narrowed Char predicate dispatch
    hpx::string_util::split(wtokens, std::wstring(L"a,b;\u20ac,c"),
        hpx::string_util::is_any_of(L",;"),
        hpx::string_util::token_compress_mode::off);
    HPX_TEST_EQ(wtokens.size(), std::size_t(4));
    HPX_TEST(wtokens[0] == L"a");
    HPX_TEST(wtokens[1] == L"b");
    HPX_TEST(wtokens[2] == L"\u20ac");
    HPX_TEST(wtokens[3] == L"c");

    std::basic_string<char32_t> const u32_sep{char32_t{0x80000001U}};
    auto const u32_pred = hpx::string_util::is_any_of(u32_sep);
    HPX_TEST(u32_pred(char32_t{0x80000001U}));
    HPX_TEST(!u32_pred(char32_t{0x00000001U}));

    return hpx::util::report_errors();
}
