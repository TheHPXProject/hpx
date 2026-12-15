//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A continuation that runs inline (hpx::launch::sync) when a trigger fires may
// use the trigger again: the trigger's lock is released before. This used to
// deadlock.

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/lcos_local.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>

void trigger_set_reenters_get_future()
{
    hpx::lcos::local::base_trigger<> trigger;

    hpx::future<void> next;
    std::size_t generation = 0;
    hpx::future<void> f = trigger.get_future().then(
        hpx::launch::sync, [&](hpx::future<void>&& fired) {
            fired.get();
            next = trigger.get_future(&generation);
        });

    trigger.set();
    f.get();

    // the next round waits for the next set
    HPX_TEST(next.valid());
    HPX_TEST(!next.is_ready());
    HPX_TEST_EQ(generation, std::size_t(2));
    HPX_TEST_EQ(trigger.generation(), std::size_t(2));

    trigger.set();
    next.get();
}

int hpx_main()
{
    trigger_set_reenters_get_future();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
