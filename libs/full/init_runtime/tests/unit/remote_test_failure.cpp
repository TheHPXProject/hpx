//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// #8865: Failing tests inside of actions on other localities don't make a
// distributed test fail
//
// This test is expected to fail, on all localities: hpxrun.py reports success
// only if every process returns an error. The other localities have to do this
// by themselves, as main() is not executed there.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_main.hpp>
#include <hpx/modules/testing.hpp>

#include <iostream>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
int failing_test()
{
    HPX_TEST_MSG(false, "this failure is expected");
    return 42;
}
HPX_PLAIN_ACTION(failing_test, failing_test_action)

///////////////////////////////////////////////////////////////////////////////
int main()
{
    std::vector<hpx::id_type> const localities = hpx::find_remote_localities();
    bool ok = !localities.empty();

    for (hpx::id_type const& id : localities)
    {
        ok = failing_test_action()(id) == 42 && ok;
    }

    // Nothing has failed on this locality
    ok = hpx::util::report_errors() == 0 && ok;

    // The expected result is an error, so return success if anything is wrong
    if (!ok)
    {
        std::cerr << "unexpected failure on locality 0\n";
        return 0;
    }
    return 1;
}
#endif
