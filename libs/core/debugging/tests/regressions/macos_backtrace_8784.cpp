//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/debugging.hpp>
#include <hpx/modules/testing.hpp>

#include <sstream>
#include <string>

int main()
{
    hpx::util::backtrace const trace(128);
    HPX_TEST(trace.return_address(0) != nullptr);
    HPX_TEST(trace.trace().find('\n') != std::string::npos);
    hpx::util::backtrace const one(1);
    std::ostringstream out;
    one.trace(out);
    HPX_TEST_EQ(out.str(), one.trace());
    HPX_TEST(out.str().starts_with("1 frame:"));
    return hpx::util::report_errors();
}
