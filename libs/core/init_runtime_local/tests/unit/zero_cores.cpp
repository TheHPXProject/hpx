//  Copyright (c) 2026 Harshit Saini
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

int hpx_main()
{
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    // Disable binding so a missing check fails the test without hanging.
    for (auto const* option : {"--hpx:cores=0", "--hpx:ini=hpx.cores=0"})
    {
        hpx::local::init_params params;
        params.cfg = {option, "--hpx:bind=none"};
        HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, params), -1);
    }

    return hpx::util::report_errors();
}
