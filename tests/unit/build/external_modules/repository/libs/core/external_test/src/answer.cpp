//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/external_test/answer.hpp>
#include <hpx/modules/futures.hpp>

namespace hpx::external_test {

    hpx::future<int> answer()
    {
        return hpx::make_ready_future(HPX_EXTERNAL_TEST_ANSWER);
    }

    external_test_library_value library_value()
    {
        return {EXTERNAL_TEST_LIBRARY_VERSION};
    }
}    // namespace hpx::external_test
