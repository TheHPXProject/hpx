//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An invalid hpx.thread_pool_watchdog.interval in the configuration leaves the
// watchdog off but lets the runtime start and the program run. An invalid
// interval passed to start_thread_pool_watchdog() is still an error.

#include <hpx/config.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <string>

using namespace std::chrono_literals;

int main(int argc, char* argv[])
{
    // not positive, longer than one hour, not a number
    for (char const* const interval : {"0", "-5", "3600000001", "abc", "100us"})
    {
        bool ran = false;

        hpx::local::init_params init_args;
        init_args.cfg = {"hpx.thread_pool_watchdog.enable=1",
            std::string("hpx.thread_pool_watchdog.interval=") + interval};
        HPX_TEST_EQ(
            hpx::local::init(
                [&ran] {
                    HPX_TEST(!hpx::threads::is_thread_pool_watchdog_running());
                    ran = hpx::async([] { return 42; }).get() == 42;

                    // with an error code, a direct call reports the error
                    // instead of throwing it
                    hpx::error_code ec;
                    HPX_TEST(
                        !hpx::threads::start_thread_pool_watchdog(0us, 1, ec));
                    HPX_TEST_EQ(ec.value(),
                        static_cast<int>(hpx::error::bad_parameter));
                    HPX_TEST(!hpx::threads::is_thread_pool_watchdog_running());

                    return hpx::local::finalize();
                },
                argc, argv, init_args),
            0);
        HPX_TEST_MSG(ran, std::string("interval=") + interval);
    }

    return hpx::util::report_errors();
}
