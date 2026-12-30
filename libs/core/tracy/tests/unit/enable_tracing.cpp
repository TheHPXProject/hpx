//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx.tracing.enabled=0 starts a program without recording, and the program can
// change that at any time, also while zones are open. This needs no Tracy
// server, so it can't check what is recorded.

#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/tracing.hpp>
#include <hpx/thread.hpp>

bool expected = true;

int hpx_main()
{
    // the value of the configuration
    HPX_TEST_EQ(hpx::tracing::is_tracing_enabled(), expected);

    {
        // Opened with one value and closed with the other one, on a task that
        // is suspended in between
        hpx::tracing::mark_event const zone("changed while open");
        hpx::tracing::enable_tracing(!expected);
        HPX_TEST_EQ(hpx::tracing::is_tracing_enabled(), !expected);

        hpx::tracing::mark_event const inner("opened after the change");
        hpx::this_thread::yield();
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    // the default, before HPX has read its configuration, and after
    HPX_TEST(hpx::tracing::is_tracing_enabled());
    HPX_TEST_EQ(hpx::init(argc, argv), 0);

    // Each start of the runtime takes its own configuration, whatever was set
    // before
    hpx::tracing::enable_tracing(true);
    hpx::init_params params;
    params.cfg = {"hpx.tracing.enabled=0"};
    expected = false;
    HPX_TEST_EQ(hpx::init(argc, argv, params), 0);

    return hpx::util::report_errors();
}
