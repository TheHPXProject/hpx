//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx_main.hpp>
#include <hpx/modules/external_test.hpp>

int main()
{
    bool const success =
        hpx::external_test::answer().get() == HPX_EXTERNAL_TEST_ANSWER &&
        hpx::external_test::library_value().value ==
            EXTERNAL_TEST_LIBRARY_VERSION;
    return success ? 0 : 1;
}
