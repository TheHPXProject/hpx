//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// when_any and when_some have to notice a future that becomes ready while they
// still attach to the other ones. They missed it if the attaching thread was
// pending at that moment, which happens while it waits for the lock of a future
// that many threads attach to at once: the returned future never became ready.
//
// Here many tasks wait at the same time, each for a future of its own that is
// made ready right away, and for one they all share that is never ready.

#include <hpx/config.hpp>

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstddef>
#include <utility>
#include <vector>

constexpr std::size_t num_rounds = 600;
constexpr std::size_t num_tasks = 64;

// Far more than a round takes. With it, a missed future is reported. The test
// still doesn't end then, as the thread of when_any or when_some is suspended
// for good.
constexpr std::chrono::seconds time_limit(20);

// wait_for_both takes a future and the shared one, and returns a future that
// has to become ready with the first of them. Returns whether all did.
template <typename F>
bool all_noticed(F const& wait_for_both, hpx::shared_future<void> const& never)
{
    std::vector<hpx::promise<void>> promises(num_tasks);
    std::vector<hpx::future<bool>> noticed;
    noticed.reserve(num_tasks);

    for (hpx::promise<void>& p : promises)
    {
        noticed.push_back(
            hpx::async([&wait_for_both, &never, f = p.get_future()]() mutable {
                auto any = wait_for_both(std::move(f), never);
                return any.wait_for(time_limit) == hpx::future_status::ready;
            }));
        hpx::post([&p] { p.set_value(); });
    }

    bool result = true;
    for (hpx::future<bool>& f : noticed)
    {
        result = f.get() && result;
    }
    return result;
}

template <typename F>
void test(F const& wait_for_both, hpx::shared_future<void> const& never)
{
    bool result = true;
    for (std::size_t i = 0; result && i != num_rounds; ++i)
    {
        result = all_noticed(wait_for_both, never);
    }
    HPX_TEST(result);
}

int hpx_main()
{
    // one for each test, as those waiting for it stay attached to it
    {
        hpx::promise<void> p;
        test(
            [](hpx::future<void>&& f, hpx::shared_future<void> const& never) {
                return hpx::when_any(std::move(f), never);
            },
            p.get_future().share());
        p.set_value();
    }
    {
        hpx::promise<void> p;
        test(
            [](hpx::future<void>&& f, hpx::shared_future<void> const& never) {
                return hpx::when_some(1, std::move(f), never);
            },
            p.get_future().share());
        p.set_value();
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
