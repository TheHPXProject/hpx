//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Functions can be registered as (pre-)shutdown functions while the runtime
// runs the list of that phase already, e.g. by a function of that list, or by
// another thread (a library initializing itself while the locality
// disconnects). Those functions have to run as well, in the same phase, after
// the ones registered before them. Registering them must not race with the
// runtime running the list either (the lists are taken out under the lock that
// guards adding to them, see runtime_support::run_shutdown_phase()).

#include <hpx/init.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <vector>

// The order in which the functions ran: 1 and 2 are pre-shutdown functions, 3
// and 4 shutdown functions. The runtime runs them one after the other, and
// main() reads the vector only after hpx::init() has returned.
std::vector<int> order;
std::atomic<int> registered_late_count(0);

void record(int id)
{
    order.push_back(id);
}

int hpx_main()
{
    // A pre-shutdown function that registers another one while the list of
    // pre-shutdown functions runs.
    hpx::register_pre_shutdown_function([] {
        record(1);
        hpx::register_pre_shutdown_function([] {
            record(2);
            // relaxed: only read by main() after hpx::init() has returned,
            // which synchronizes with the end of the runtime.
            registered_late_count.fetch_add(1, std::memory_order_relaxed);
        });
    });

    // The same for the shutdown functions.
    hpx::register_shutdown_function([] {
        record(3);
        hpx::register_shutdown_function([] {
            record(4);
            // relaxed: see above
            registered_late_count.fetch_add(1, std::memory_order_relaxed);
        });
    });

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);

    // Both late functions ran, each in its own phase, after the function
    // that registered it.
    HPX_TEST_EQ(registered_late_count.load(std::memory_order_relaxed), 2);
    HPX_TEST(order == std::vector<int>({1, 2, 3, 4}));

    return hpx::util::report_errors();
}
