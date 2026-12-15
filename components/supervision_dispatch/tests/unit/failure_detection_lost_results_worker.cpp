//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Helper for the failure_detection_lost_results test, which launches this
// executable as an additional locality. It takes part in supervision until the
// test makes it crash.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>

#include <hpx/supervision_dispatch.hpp>

#include "failure_detection_lost_results_actions.hpp"

int hpx_main()
{
    hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(
        test_poll_timeout);
    hpx::supervision::init(hpx::launch::sync);

    // stays connected until it crashes
    return 0;
}

int main(int argc, char* argv[])
{
    hpx::init_params init_args;
    init_args.mode = hpx::runtime_mode::connect;

    return hpx::init(argc, argv, init_args);
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
