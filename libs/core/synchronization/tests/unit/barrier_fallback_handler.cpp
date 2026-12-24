//  Copyright (c) 2026 adhithyaragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Test: the HPX_CONTRACT_ASSERT checks in hpx::barrier invoke the violation
// handler and leave the barrier usable. Waiting on the same barrier from the
// handler detects reporting under its lock.

#include <hpx/barrier.hpp>
#include <hpx/contracts.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <string>
#include <utility>

namespace {

    std::atomic<int> handler_call_count = 0;
    std::string last_condition;

    hpx::barrier<>* lock_probe = nullptr;

    void recording_handler(hpx::contracts::contract_violation const& info)
    {
        ++handler_call_count;
        last_condition = info.condition();

        // deadlocks if the violation is reported while the lock is held, the
        // token of a phase that never existed makes wait() return immediately
        if (lock_probe != nullptr)
        {
            lock_probe->wait(static_cast<std::size_t>(-1));
        }
    }
}    // namespace

int hpx_main()
{
    hpx::contracts::set_violation_handler(recording_handler);

    // valid use does not invoke the handler
    {
        hpx::barrier<> b(2);
        [[maybe_unused]] auto token = b.arrive(2);
        b.arrive_and_drop();
        b.arrive_and_drop();
        HPX_TEST_EQ(handler_call_count.load(), 0);
    }

    // constructor: expected must not be negative
    {
        hpx::barrier<> b(-1);

        HPX_TEST_EQ(handler_call_count.load(), 1);
        HPX_TEST_EQ(last_condition,
            std::string("expected >= 0 && expected <= (max)()"));
    }

    // arrive: update must not exceed the expected count, the barrier is left
    // unchanged
    {
        hpx::barrier<> b(1);
        lock_probe = &b;
        auto token = b.arrive(2);
        lock_probe = nullptr;

        HPX_TEST_EQ(handler_call_count.load(), 2);
        HPX_TEST_EQ(last_condition, std::string("update <= old_arrived"));

        // returns immediately, as arrive_and_wait does for a rejected arrival
        b.wait(std::move(token));

        b.arrive_and_wait();
    }

    // arrive_and_wait: returns instead of blocking forever
    {
        hpx::barrier<> b(0);
        lock_probe = &b;
        b.arrive_and_wait();
        lock_probe = nullptr;

        HPX_TEST_EQ(handler_call_count.load(), 3);
        HPX_TEST_EQ(last_condition, std::string("update <= old_arrived"));
    }

    // arrive_and_drop: the expected count must be greater than zero
    {
        hpx::barrier<> b(0);
        lock_probe = &b;
        b.arrive_and_drop();
        lock_probe = nullptr;

        HPX_TEST_EQ(handler_call_count.load(), 4);
        HPX_TEST_EQ(last_condition, std::string("old_expected > 0"));
    }

    // arrive: update must be greater than zero
    {
        hpx::barrier<> b(1);
        [[maybe_unused]] auto token = b.arrive(0);

        HPX_TEST_EQ(handler_call_count.load(), 5);
        HPX_TEST_EQ(last_condition, std::string("update > 0"));

        b.arrive_and_wait();
        HPX_TEST_EQ(handler_call_count.load(), 5);
    }

    hpx::contracts::set_violation_handler(nullptr);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
