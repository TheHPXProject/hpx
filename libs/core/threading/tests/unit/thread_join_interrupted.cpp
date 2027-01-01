//  Copyright (c) 2027 Arpit Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Interrupting a thread that waits in hpx::thread::join leaves the joined
// thread detached, its hpx::thread object may be destroyed before it exits.
// The joined thread used to lock the mutex of that object when it exited.

#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <new>

void test_join_interrupted()
{
    std::atomic<bool> may_exit(false);
    std::atomic<bool> has_exited(false);
    std::atomic<bool> interrupted(false);

    // The object lives in this buffer, which is overwritten after the object
    // was destroyed: nothing may use it anymore.
    alignas(hpx::thread) std::array<std::byte, sizeof(hpx::thread)> buffer;
    auto* joined = new (buffer.data()) hpx::thread([&] {
        while (!may_exit)
        {
            hpx::this_thread::yield();
        }
    });
    hpx::thread::id const joined_id = joined->get_id();

    hpx::thread joining([&] {
        try
        {
            joined->join();
        }
        catch (hpx::thread_interrupted const&)
        {
            interrupted = true;
        }
    });

    // join() detaches the thread right before it starts to wait
    while (joined->joinable())
    {
        hpx::this_thread::yield();
    }

    // runs after the callback that join() has added
    HPX_TEST(hpx::threads::add_thread_exit_callback(
        joined_id.native_handle(), [&] { has_exited = true; }));

    joining.interrupt();
    joining.join();
    HPX_TEST(interrupted);

    std::destroy_at(joined);
    std::fill(buffer.begin(), buffer.end(), std::byte(0xff));

    may_exit = true;

    auto const give_up =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!has_exited && std::chrono::steady_clock::now() < give_up)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    HPX_TEST_MSG(has_exited, "the joined thread has used the destroyed object");

    // Without the fix the thread waits for the mutex that was here, this
    // releases it so that the test ends.
    std::fill(buffer.begin(), buffer.end(), std::byte(0));
    while (!has_exited)
    {
        hpx::this_thread::yield();
    }
}

int hpx_main()
{
    test_join_interrupted();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
