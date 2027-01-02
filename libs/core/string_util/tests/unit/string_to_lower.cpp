//  Copyright (c) 2020      ETH Zurich
//  Copyright (c) 2002-2003 Pavol Droba
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/string_util.hpp>
#include <hpx/modules/testing.hpp>

#include <string>

int main()
{
    std::string str1("AbCdEfG 123 xxxYYYzZzZ");
    std::string str2("");

    hpx::string_util::to_lower(str1);
    HPX_TEST(str1 == "abcdefg 123 xxxyyyzzzz");

    // to_lower is idempotent
    hpx::string_util::to_lower(str1);
    HPX_TEST(str1 == "abcdefg 123 xxxyyyzzzz");

    hpx::string_util::to_lower(str2);
    HPX_TEST(str2 == "");

    // non-ASCII / high-bit bytes (including 0xff) must remain intact without
    // signed-char undefined behavior in std::tolower
    std::string utf8_str("AbC \xc3\xa9\xff XyZ");
    hpx::string_util::to_lower(utf8_str);
    HPX_TEST_EQ(utf8_str, "abc \xc3\xa9\xff xyz");

    // wide strings must dispatch through std::towlower without narrowing UB
    std::wstring wstr(L"AbCdEf 123 \u03b1\u20ac XyZ");
    hpx::string_util::to_lower(wstr);
    HPX_TEST(wstr == L"abcdef 123 \u03b1\u20ac xyz");

    return hpx::util::report_errors();
}
