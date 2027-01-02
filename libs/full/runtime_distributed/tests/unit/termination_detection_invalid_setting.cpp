//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The termination detection reads hpx.termination_detection.send_timeout only
// when the application shuts down, after the root locality has committed to
// the shutdown already. An invalid value found then would leave the shutdown
// unfinished, so the runtime rejects it when it starts: hpx::init() fails
// with hpx::error::bad_parameter before hpx_main runs.

#include <hpx/init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <string>
#include <vector>

// relaxed: only read by main() after hpx::init() has returned, which
// synchronizes with the end of the runtime.
std::atomic<bool> hpx_main_ran(false);

int hpx_main()
{
    hpx_main_ran.store(true, std::memory_order_relaxed);
    return hpx::finalize();
}

// Starts the runtime with the given value of the setting, returns the error
// hpx::init() failed with, or hpx::error::success.
hpx::error start_with(int argc, char* argv[], std::string const& value)
{
    hpx::init_params params;
    params.cfg = {"hpx.termination_detection.send_timeout=" + value};

    try
    {
        HPX_TEST_EQ(hpx::init(argc, argv, params), 0);
    }
    catch (hpx::exception const& e)
    {
        return e.get_error();
    }
    return hpx::error::success;
}

int main(int argc, char* argv[])
{
    // A negative number of milliseconds is rejected before hpx_main runs.
    HPX_TEST_EQ(start_with(argc, argv, "-1"), hpx::error::bad_parameter);
    HPX_TEST(!hpx_main_ran.load(std::memory_order_relaxed));

    return hpx::util::report_errors();
}
