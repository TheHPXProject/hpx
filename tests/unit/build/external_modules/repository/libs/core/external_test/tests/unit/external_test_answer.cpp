//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/init.hpp>
#include <hpx/modules/external_test.hpp>
#include <hpx/modules/testing.hpp>

#include <string>

#if !defined(HPX_HAVE_MODULE_EXTERNAL_TEST)
#error "HPX doesn't know the external module"
#endif

int hpx_main()
{
    HPX_TEST_EQ(hpx::external_test::answer().get(), HPX_EXTERNAL_TEST_ANSWER);
    HPX_TEST_EQ(hpx::external_test::library_value().value,
        EXTERNAL_TEST_LIBRARY_VERSION);
    HPX_TEST_EQ(hpx::external_test::question(), std::string("unknown"));
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
