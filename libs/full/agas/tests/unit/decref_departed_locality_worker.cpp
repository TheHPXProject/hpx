//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The worker locality of the decref_departed_locality test (see
// decref_departed_locality.cpp): it hosts the object whose id the test
// destroys, and leaves once the test asks it to.

#define HPX_HAVE_FORCE_NO_CXX_MODULES

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>

#include <atomic>
#include <chrono>
#include <string>
#include <vector>

namespace {

    // A flag that publishes no other data: relaxed accesses suffice.
    std::atomic<bool> leave_requested{false};
}    // namespace

// The object whose id the test destroys.
struct decref_departed_object
  : hpx::components::component_base<decref_departed_object>
{
};

using decref_departed_object_type =
    hpx::components::component<decref_departed_object>;
HPX_REGISTER_COMPONENT(decref_departed_object_type, decref_departed_object)

// Creates an object here and returns its id. Sending the id gives the test a
// part of the object's credit.
hpx::id_type make_object()
{
    return hpx::new_<decref_departed_object>(hpx::find_here()).get();
}
HPX_PLAIN_ACTION(make_object, decref_departed_make_object_action)

void leave()
{
    leave_requested.store(true, std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(leave, decref_departed_leave_action)

int hpx_main()
{
    while (!leave_requested.load(std::memory_order_relaxed))
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    hpx::disconnect();
    return 0;
}

int main(int argc, char* argv[])
{
    std::vector<std::string> const cfg = {
        // Make sure hpx_main above will be executed even if this is not the
        // console locality.
        "hpx.run_hpx_main!=1",

        // Make sure networking will not be disabled.
        "hpx.expect_connecting_localities!=1"};

    // Note: this uses runtime_mode::connect to instruct this locality to
    // connect to the existing HPX application
    hpx::init_params init_args;
    init_args.mode = hpx::runtime_mode::connect;
    init_args.cfg = cfg;

    return hpx::init(argc, argv, init_args);
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
