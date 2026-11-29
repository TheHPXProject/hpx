//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

// A re-entrant stop(false) from an exit callback must return without starting
// distributed teardown (runtime_distributed::stop() has an
// is_current_on_exit_functions_owner() guard), so the remaining exit callbacks
// still run and only the outer stop(true) performs the teardown.
bool reentrant_stop_returned = false;
bool second_exit_callback_ran = false;
hpx::runtime* runtime_before_reentrant_stop = nullptr;

int hpx_main()
{
    HPX_TEST(hpx::register_on_exit([] {
        runtime_before_reentrant_stop = hpx::get_runtime_ptr();
        hpx::get_runtime().stop(false);
        reentrant_stop_returned = true;
    }));
    HPX_TEST(hpx::register_on_exit([] {
        // get_runtime_ptr() is only cleared in deinit_global_data(), which runs
        // on the stop_helper() path: seeing the same non-null runtime here
        // means the re-entrant stop(false) above did not start teardown.
        second_exit_callback_ran =
            hpx::get_runtime_ptr() == runtime_before_reentrant_stop &&
            runtime_before_reentrant_stop != nullptr;
    }));

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    HPX_TEST(reentrant_stop_returned);
    HPX_TEST(second_exit_callback_ran);

    return hpx::util::report_errors();
}
