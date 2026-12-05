//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The thread pool watchdog is off by default, and it can be started and
// stopped repeatedly, from several threads at once, while tasks run, and left
// running when the runtime shuts down; nothing may hang or crash, and no
// watchdog thread may be left behind.

#include <hpx/config.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#if defined(__linux__) && defined(HPX_WITH_PTHREAD_SETNAME_NP)
#include <filesystem>
#endif

using namespace std::chrono_literals;

///////////////////////////////////////////////////////////////////////////////
template <typename Pred>
bool wait_for(Pred&& pred, std::chrono::seconds timeout = 10s)
{
    auto const start = std::chrono::steady_clock::now();
    while (!pred())
    {
        if (std::chrono::steady_clock::now() - start > timeout)
            return false;
        hpx::this_thread::sleep_for(1ms);
    }
    return true;
}

#if defined(__linux__) && defined(HPX_WITH_PTHREAD_SETNAME_NP)
bool has_thread_named(std::string const& name)
{
    for (auto const& task :
        std::filesystem::directory_iterator("/proc/self/task"))
    {
        std::ifstream comm(task.path() / "comm");
        std::string n;
        if (std::getline(comm, n) && n == name)
            return true;
    }
    return false;
}

// A joined thread can still be listed in /proc for a moment.
bool no_thread_named(std::string const& name)
{
    auto const start = std::chrono::steady_clock::now();
    while (has_thread_named(name))
    {
        if (std::chrono::steady_clock::now() - start > 10s)
            return false;
        std::this_thread::sleep_for(1ms);
    }
    return true;
}
#endif

void test_stopped()
{
    HPX_TEST(!hpx::threads::is_thread_pool_watchdog_running());
    HPX_TEST(hpx::threads::get_thread_pool_watchdog_snapshot().empty());
    auto const stats = hpx::threads::get_thread_pool_watchdog_statistics();
    HPX_TEST_EQ(stats.samples, std::uint64_t(0));
    HPX_TEST_EQ(stats.total_time.count(), std::int64_t(0));
#if defined(__linux__) && defined(HPX_WITH_PTHREAD_SETNAME_NP)
    HPX_TEST(no_thread_named("pool-watchdog"));
#endif
}

///////////////////////////////////////////////////////////////////////////////
// Off by default: no thread, no samples.
void test_disabled_by_default()
{
    HPX_TEST_EQ(hpx::get_config_entry("hpx.thread_pool_watchdog.enable", ""),
        std::string("0"));
    test_stopped();

    // stopping a watchdog that doesn't run does nothing
    hpx::threads::stop_thread_pool_watchdog();
    test_stopped();
}

void test_start_stop()
{
    HPX_TEST(hpx::threads::start_thread_pool_watchdog(100us));
    HPX_TEST(hpx::threads::is_thread_pool_watchdog_running());

    // a second start doesn't replace the running watchdog
    HPX_TEST(!hpx::threads::start_thread_pool_watchdog(1s));

    HPX_TEST(wait_for([] {
        return !hpx::threads::get_thread_pool_watchdog_snapshot().empty();
    }));
#if defined(__linux__) && defined(HPX_WITH_PTHREAD_SETNAME_NP)
    HPX_TEST(has_thread_named("pool-watchdog"));
#endif

    hpx::threads::stop_thread_pool_watchdog();
    test_stopped();
    hpx::threads::stop_thread_pool_watchdog();
    test_stopped();
}

void test_bad_interval()
{
    for (auto interval : {0us, -1us})
    {
        bool caught = false;
        try
        {
            hpx::threads::start_thread_pool_watchdog(interval);
        }
        catch (hpx::exception const& e)
        {
            caught = true;
            HPX_TEST_EQ(e.get_error(), hpx::error::bad_parameter);
        }
        HPX_TEST(caught);
        test_stopped();
    }
}

// Starts, stops and reads from several threads at once, while other tasks
// run; nothing may hang or crash, and in the end it runs or it doesn't.
void test_concurrent_start_stop()
{
    std::atomic<bool> stop(false);

    std::vector<hpx::future<void>> load;
    for (std::size_t i = 0; i != hpx::get_num_worker_threads(); ++i)
    {
        load.push_back(hpx::async([&stop] {
            while (!stop.load())
            {
                std::vector<hpx::future<void>> fs;
                for (int j = 0; j != 100; ++j)
                    fs.push_back(hpx::async([] {}));
                hpx::wait_all(fs);
            }
        }));
    }

    std::vector<hpx::future<void>> users;
    for (int i = 0; i != 4; ++i)
    {
        users.push_back(hpx::async([i] {
            for (int j = 0; j != 100; ++j)
            {
                switch ((i + j) % 4)
                {
                case 0:
                    hpx::threads::start_thread_pool_watchdog(
                        std::chrono::microseconds(50 + j));
                    break;
                case 1:
                    hpx::threads::stop_thread_pool_watchdog();
                    break;
                case 2:
                    for (auto const& s :
                        hpx::threads::get_thread_pool_watchdog_snapshot())
                    {
                        HPX_TEST_EQ(s.workers.size(),
                            hpx::resource::get_num_threads(s.pool_name));
                    }
                    break;
                default:
                    hpx::this_thread::sleep_for(100us);
                    break;
                }
            }
        }));
    }
    hpx::wait_all(users);

    stop = true;
    hpx::wait_all(load);

    hpx::threads::stop_thread_pool_watchdog();
    test_stopped();
}

int hpx_main()
{
    test_disabled_by_default();
    test_start_stop();
    test_bad_interval();
    test_concurrent_start_stop();

    // left running: the runtime stops it when it shuts down
    HPX_TEST(hpx::threads::start_thread_pool_watchdog(100us));
    hpx::this_thread::sleep_for(10ms);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);

    test_stopped();

    // no runtime: the watchdog can't start
    bool caught = false;
    try
    {
        hpx::threads::start_thread_pool_watchdog(1ms);
    }
    catch (hpx::exception const& e)
    {
        caught = true;
        HPX_TEST_EQ(e.get_error(), hpx::error::invalid_status);
    }
    HPX_TEST(caught);
    test_stopped();

    // a second runtime in the same process starts and stops its own watchdog
    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.thread_pool_watchdog.enable=1",
        "hpx.thread_pool_watchdog.interval=100"};
    HPX_TEST_EQ(
        hpx::local::init(
            [] {
                HPX_TEST(hpx::threads::is_thread_pool_watchdog_running());
                HPX_TEST(wait_for([] {
                    return !hpx::threads::get_thread_pool_watchdog_snapshot()
                                .empty();
                }));
                return hpx::local::finalize();
            },
            argc, argv, init_args),
        0);
    test_stopped();

    return hpx::util::report_errors();
}
