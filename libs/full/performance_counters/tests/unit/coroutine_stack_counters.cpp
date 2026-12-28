//  Copyright (c) 2026 Hammad Hashmi
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0.
//  (See accompanying file LICENSE_1_0.txt or copy at
//  http://www.boost.org/LICENSE_1_0.txt)

// The coroutine stack counters are incremented in hpx_core, where the stacks
// are reset. This executable and hpx_full (the performance counters) have to
// see the same count (#8958).

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/future.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/performance_counters.hpp>
#include <hpx/modules/coroutines.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>

#include <cstdint>

int hpx_main()
{
    // ASan builds don't reuse thread objects (see thread_queue.hpp), so no
    // stack is recycled there.
#if defined(HPX_HAVE_COROUTINE_COUNTERS) && !defined(HPX_HAVE_ADDRESS_SANITIZER)
    // Run the threads one after the other: with one worker, the scheduler
    // reuses their thread objects, which resets (recycles) their stacks.
    for (int i = 0; i != 1000; ++i)
    {
        hpx::async([] {}).get();
    }

    // read here, through the inline function of the context class
    std::uint64_t const recycles =
        hpx::threads::coroutine_type::impl_type::get_stack_recycle_count(false);
    HPX_TEST_LT(std::uint64_t(0), recycles);

    // read by hpx_full
    hpx::performance_counters::performance_counter counter(
        "/threads/count/stack-recycles");
    std::int64_t const counted =
        counter.get_value<std::int64_t>(hpx::launch::sync);
    HPX_TEST_LT(std::int64_t(0), counted);
    HPX_TEST_LTE(static_cast<std::int64_t>(recycles), counted);
#endif

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
#endif
