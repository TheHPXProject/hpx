//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::report_error on an HPX thread is a fatal error: the thread pools stop
// running HPX threads and the runtime stops. This test makes sure the runtime
// stops while other HPX threads are still waiting (here hpx_main) and that
// hpx::init rethrows the reported exception (distributed runtime, with
// networking).

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <exception>
#include <stdexcept>
#include <string>
#include <vector>

constexpr char const* error_message =
    "report_error_stop_distributed: fatal error";

int hpx_main(int, char**)
{
    // never made ready: hpx_main stays suspended until the runtime stops
    hpx::promise<void> p;
    hpx::future<void> f = p.get_future();

    hpx::post([]() {
        hpx::report_error(
            std::make_exception_ptr(std::runtime_error(error_message)));
    });

    f.get();

    HPX_TEST_MSG(false, "hpx_main should not have continued");
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    bool caught = false;
    try
    {
        // make sure networking is enabled
        hpx::init_params init_args;
        init_args.cfg = {"hpx.expect_connecting_localities=1"};

        hpx::init(hpx_main, argc, argv, init_args);
    }
    catch (std::runtime_error const& e)
    {
        caught = true;
        HPX_TEST_EQ(std::string(e.what()), std::string(error_message));
    }

    HPX_TEST(caught);
    return hpx::util::report_errors();
}
