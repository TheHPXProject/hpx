//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// With HPX_WITH_VERIFY_LOCKS, an HPX thread that suspends while it holds a
// lock is reported to the registered locks error handler. With
// HPX_WITH_VERIFY_LOCKS_BACKTRACE, hpx::util::held_locks_backtrace() says
// where the lock was taken: the lock registration keeps the return addresses
// of where each lock was taken, and they are turned into symbols only then.

#include <hpx/init.hpp>
#include <hpx/modules/lock_registration.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <mutex>
#include <string>

// What the error handler was told, written and read on the same HPX thread.
int errors_reported = 0;
std::string where_taken;

void record_error()
{
    ++errors_reported;
    where_taken = hpx::util::held_locks_backtrace();
}

int hpx_main()
{
    // the runtime's handler throws, this one records the report instead
    hpx::util::set_registered_locks_error_handler(&record_error);

    // without a lock held, yielding is fine
    hpx::this_thread::yield();
    HPX_TEST_EQ(errors_reported, 0);

    // a spinlock registers itself while it is held
    {
        hpx::spinlock mtx;
        std::unique_lock<hpx::spinlock> l(mtx);
        hpx::this_thread::yield();
    }
    HPX_TEST_EQ(errors_reported, 1);

#if defined(HPX_HAVE_VERIFY_LOCKS_BACKTRACE)
    // where the lock was taken, with the symbols resolved for the report
    HPX_TEST_NEQ(where_taken.find("a lock that is held was taken at:"),
        std::string::npos);
    HPX_TEST_NEQ(where_taken.find("register_lock"), std::string::npos);
#else
    HPX_TEST(where_taken.empty());
#endif

    // the lock is released, and nothing is held anymore
    HPX_TEST(hpx::util::held_locks_backtrace().empty());

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    // lock detection is off by default in some configurations
    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.lock_detection=1"};

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
