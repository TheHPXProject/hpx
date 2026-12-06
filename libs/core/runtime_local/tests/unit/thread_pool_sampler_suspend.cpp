//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The thread pool sampler takes no samples while the runtime is suspended,
// continues after the runtime resumes, can't be started while the runtime is
// suspended, and can be stopped then.

#include <hpx/config.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstdint>
#include <thread>

using namespace std::chrono_literals;

namespace {

    // waits on this thread, which is not an HPX thread, for up to 10 s
    template <typename F>
    bool wait_for(F const& done)
    {
        auto const end = std::chrono::steady_clock::now() + 10s;
        while (!done())
        {
            if (std::chrono::steady_clock::now() > end)
                return false;
            std::this_thread::sleep_for(1ms);
        }
        return true;
    }

    std::uint64_t samples()
    {
        return hpx::threads::get_thread_pool_sampler_statistics().samples;
    }

    // the interval is 1 ms: no sample in 50 intervals while suspended
    void test_suspend_resume()
    {
        HPX_TEST(wait_for([] { return samples() != 0; }));

        hpx::local::suspend();
        std::uint64_t const before = samples();
        std::uint64_t const sequence =
            hpx::threads::get_thread_pool_sampler_snapshot().at(0).sequence;

        std::this_thread::sleep_for(50ms);

        HPX_TEST(hpx::threads::is_thread_pool_sampler_running());
        HPX_TEST_EQ(samples(), before);
        HPX_TEST_EQ(
            hpx::threads::get_thread_pool_sampler_snapshot().at(0).sequence,
            sequence);

        hpx::local::resume();
        HPX_TEST(wait_for([before] { return samples() > before; }));
    }

    void test_start_while_suspended()
    {
        hpx::threads::stop_thread_pool_sampler();

        hpx::local::suspend();
        hpx::error_code ec(hpx::throwmode::lightweight);
        HPX_TEST(!hpx::threads::start_thread_pool_sampler(1ms, 1, ec));
        HPX_TEST_EQ(ec.value(), static_cast<int>(hpx::error::invalid_status));
        HPX_TEST(!hpx::threads::is_thread_pool_sampler_running());
        hpx::local::resume();

        HPX_TEST(hpx::threads::start_thread_pool_sampler(1ms));
        HPX_TEST(wait_for([] { return samples() != 0; }));
    }

    void test_stop_while_suspended()
    {
        hpx::local::suspend();
        hpx::threads::stop_thread_pool_sampler();
        HPX_TEST(!hpx::threads::is_thread_pool_sampler_running());
        hpx::local::resume();
    }
}    // namespace

int main(int argc, char* argv[])
{
    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.thread_pool_sampler.enable=1",
        "hpx.thread_pool_sampler.interval=1000"};
    HPX_TEST(hpx::local::start(nullptr, argc, argv, init_args));

    test_suspend_resume();
    test_suspend_resume();
    test_start_while_suspended();
    test_stop_while_suspended();

    // left running across a suspend and resume: the runtime stops it
    HPX_TEST(hpx::threads::start_thread_pool_sampler(1ms));
    hpx::local::suspend();
    hpx::local::resume();

    hpx::post([] { hpx::local::finalize(); });
    HPX_TEST_EQ(hpx::local::stop(), 0);
    HPX_TEST(!hpx::threads::is_thread_pool_sampler_running());

    return hpx::util::report_errors();
}
