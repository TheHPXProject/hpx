//  Copyright (c) 2027 Aneek Das
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <cstdlib>
#include <exception>
#include <utility>

// A joinable thread move-assigned to itself calls terminate(). This test
// leaves the process with std::_Exit, so it lives in a file of its own and
// the other thread tests can still check that the runtime shuts down.
void test_self_move_assign_joinable_terminates()
{
    std::set_terminate([] { std::_Exit(hpx::util::report_errors()); });

    hpx::thread t([] {});
    HPX_TEST(t.joinable());

    hpx::thread* const self = &t;
    t = std::move(*self);

    HPX_TEST(false);
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    test_self_move_assign_joinable_terminates();

    hpx::local::finalize();
    return hpx::util::report_errors();
}

///////////////////////////////////////////////////////////////////////////////
int main(int argc, char* argv[])
{
    // Initialize and run HPX
    return hpx::local::init(hpx_main, argc, argv);
}
