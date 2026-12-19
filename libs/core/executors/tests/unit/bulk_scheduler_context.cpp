//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <set>
#include <thread>
#include <utility>

namespace ex = hpx::execution::experimental;

template <typename Sender>
concept has_unscheduled_thread_pool_bulk_transform = requires(Sender&& sender) {
    ex::thread_pool_domain<hpx::launch>{}.transform_sender(
        ex::set_value_t{}, std::forward<Sender>(sender), ex::empty_env{});
};

struct copy_only_work
{
    int* calls;

    explicit copy_only_work(int& calls_) noexcept
      : calls(&calls_)
    {
    }

    copy_only_work(copy_only_work const&) = default;
    copy_only_work(copy_only_work&&) = delete;

    void operator()(int) const noexcept
    {
        ++*calls;
    }
};

int hpx_main()
{
    ex::thread_pool_scheduler scheduler;

    // A copy-only callable uses the generic sender's lvalue path.
    int copy_only_calls = 0;
    copy_only_work copy_only(copy_only_calls);
    auto copy_only_sender = ex::bulk(ex::just(), 10, copy_only);
    hpx::this_thread::experimental::sync_wait(copy_only_sender);
    HPX_TEST_EQ(copy_only_calls, 10);

    auto unscheduled_sender = ex::bulk(ex::just(), 2, [](int) {});
    static_assert(!has_unscheduled_thread_pool_bulk_transform<
        decltype(unscheduled_sender)>);
    hpx::this_thread::experimental::sync_wait(unscheduled_sender);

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

    if (hpx::get_num_worker_threads() > 1)
    {
        check_parallel(ex::starts_on(scheduler, ex::just()) |
            ex::bulk_chunked(ex::par, 100, work));
        check_parallel(ex::starts_on(scheduler, ex::just()) |
            ex::bulk_unchunked(ex::par, 100, work_one));
        check_parallel(
            ex::starts_on(scheduler, ex::just()) | ex::bulk(100, work_one));

        check_parallel(ex::on(
            scheduler, ex::just() | ex::bulk_chunked(ex::par, 100, work)));
        check_parallel(ex::on(scheduler,
            ex::just() | ex::bulk_unchunked(ex::par, 100, work_one)));
        check_parallel(ex::on(scheduler, ex::just() | ex::bulk(100, work_one)));
    }

    hpx::this_thread::experimental::sync_wait(ex::on(scheduler,
        ex::just() | ex::bulk_chunked(ex::par, 100, [](int, int) noexcept {})));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
