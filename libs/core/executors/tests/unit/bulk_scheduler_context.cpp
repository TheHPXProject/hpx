//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <set>
#include <thread>
#include <utility>

namespace ex = hpx::execution::experimental;

int hpx_main()
{
    ex::thread_pool_scheduler scheduler;
    std::mutex mutex;
    std::condition_variable condition;
    std::set<std::thread::id> workers;
    int arrivals = 0;

    auto work = [&](int, int) {
        std::unique_lock lock(mutex);
        workers.insert(std::this_thread::get_id());
        ++arrivals;
        condition.notify_all();
        condition.wait_for(
            lock, std::chrono::seconds(1), [&] { return arrivals >= 2; });
    };

    auto work_one = [&](int) { work(0, 0); };
    auto check_parallel = [&](auto&& sender) {
        workers.clear();
        arrivals = 0;
        hpx::this_thread::experimental::sync_wait(
            std::forward<decltype(sender)>(sender));
        HPX_TEST(workers.size() > 1);
    };

    check_parallel(ex::starts_on(scheduler, ex::just()) |
        ex::bulk_chunked(ex::par, 100, work));
    check_parallel(ex::starts_on(scheduler, ex::just()) |
        ex::bulk_unchunked(ex::par, 100, work_one));
    check_parallel(
        ex::starts_on(scheduler, ex::just()) | ex::bulk(100, work_one));

    check_parallel(
        ex::on(scheduler, ex::just() | ex::bulk_chunked(ex::par, 100, work)));
    check_parallel(ex::on(
        scheduler, ex::just() | ex::bulk_unchunked(ex::par, 100, work_one)));
    check_parallel(ex::on(scheduler, ex::just() | ex::bulk(100, work_one)));

    hpx::this_thread::experimental::sync_wait(ex::on(scheduler,
        ex::just() | ex::bulk_chunked(ex::par, 100, [](int, int) noexcept {})));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
