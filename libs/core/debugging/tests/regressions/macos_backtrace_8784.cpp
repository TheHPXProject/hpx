//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/debugging.hpp>
#include <hpx/modules/testing.hpp>

#include <string>

int main()
{
    hpx::util::backtrace const trace(128);
    HPX_TEST(trace.return_address(0) != nullptr);
    HPX_TEST(trace.trace().find('\n') != std::string::npos);
    return hpx::util::report_errors();
}
