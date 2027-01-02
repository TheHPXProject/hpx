//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verify that the backtrace HPX records when a thread is suspended can be
// retrieved completely while the thread stays suspended. With
// HPX_WITH_THREAD_FULLBACKTRACE_ON_SUSPENSION=ON only the first character of it
// was returned. This test is built only if
// HPX_WITH_THREAD_BACKTRACE_ON_SUSPENSION=ON.

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/thread.hpp>

#include <string>

int hpx_main()
{
    hpx::promise<hpx::threads::thread_id_ref_type> started;
    hpx::promise<void> resume;

    // Explicitly disable inline execution, the thread has to be suspended on
    // its own.
    hpx::future<void> f = hpx::async(
        hpx::launch::task, [&started, resumed = resume.get_future()]() mutable {
            started.set_value(hpx::threads::get_self_id());
            resumed.get();
        });

    // The reference keeps the thread alive while it is looked at below.
    hpx::threads::thread_id_ref_type const id = started.get_future().get();

    // The backtrace is recorded right before the thread is suspended, and is
    // removed again once it was resumed. The thread can't be resumed before the
    // promise is set below.
    hpx::util::yield_while([&]() {
        return hpx::threads::get_thread_state(id.noref()).state() !=
            hpx::threads::thread_schedule_state::suspended;
    });

    std::string const backtrace =
        hpx::threads::get_thread_id_data(id)->backtrace();

    // The contents depend on the platform and on the available symbols. Any
    // frame needs more than one character, though. Nothing is recorded if HPX
    // was configured with HPX_WITH_THREAD_BACKTRACE_DEPTH=0.
    if constexpr (HPX_HAVE_THREAD_BACKTRACE_DEPTH != 0)
    {
        HPX_TEST_LT(static_cast<std::string::size_type>(1), backtrace.size());
    }
    else
    {
        HPX_TEST(backtrace.empty());
    }

#if defined(HPX_HAVE_THREAD_FULLBACKTRACE_ON_SUSPENSION)
    // The recorded text has to be returned unchanged.
    HPX_TEST_EQ(
        backtrace, std::string(hpx::threads::get_thread_backtrace(id.noref())));
#endif

    resume.set_value();
    f.get();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
