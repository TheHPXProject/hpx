//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The parcelport has registered itself, and the runtime has created it

#include <hpx/hpx_init.hpp>
#include <hpx/modules/parcelport_external_test.hpp>
#include <hpx/modules/testing.hpp>

int hpx_main()
{
    HPX_TEST_EQ(
        hpx::parcelset::policies::external_test::created_parcelports(), 1);
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
