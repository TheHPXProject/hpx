//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <ranges>
#include <set>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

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

struct char_sized_shape
{
    std::array<int, 2> values{{1, 2}};

    auto begin() const noexcept
    {
        return values.begin();
    }

    auto end() const noexcept
    {
        return values.end();
    }

    char size() const noexcept
    {
        return 2;
    }
};

static_assert(std::ranges::sized_range<char_sized_shape>);

struct reference_value_sender
{
    using sender_concept = ex::sender_t;

    std::atomic<int>* value;

    template <typename Env>
    static consteval auto get_completion_signatures() noexcept
    {
        return ex::completion_signatures<ex::set_value_t(std::atomic<int>&)>{};
    }

    ex::empty_env get_env() const noexcept
    {
        return {};
    }

    template <typename Receiver>
    struct operation_state
    {
        using operation_state_concept = ex::operation_state_t;

        std::decay_t<Receiver> receiver;
        std::atomic<int>* value;

        void start() & noexcept
        {
            ex::set_value(std::move(receiver), *value);
        }
    };

    template <typename Receiver>
    auto connect(Receiver&& receiver) const
    {
        return operation_state<Receiver>{
            std::forward<Receiver>(receiver), value};
    }
};

struct throwing_move_value
{
    throwing_move_value() = default;
    throwing_move_value(throwing_move_value const&) = delete;
    throwing_move_value(throwing_move_value&&)
    {
        throw std::runtime_error("bulk value move");
    }
};

struct throwing_move_sender
{
    using sender_concept = ex::sender_t;

    throwing_move_value* value;

    template <typename Env>
    static consteval auto get_completion_signatures() noexcept
    {
        return ex::completion_signatures<ex::set_value_t(
            throwing_move_value&&)>{};
    }

    ex::empty_env get_env() const noexcept
    {
        return {};
    }

    template <typename Receiver>
    struct operation_state
    {
        using operation_state_concept = ex::operation_state_t;

        std::decay_t<Receiver> receiver;
        throwing_move_value* value;

        void start() & noexcept
        {
            ex::set_value(std::move(receiver), std::move(*value));
        }
    };

    template <typename Receiver>
    auto connect(Receiver&& receiver) const
    {
        return operation_state<Receiver>{
            std::forward<Receiver>(receiver), value};
    }
};

int hpx_main()
{
    ex::thread_pool_scheduler scheduler;

    std::atomic<int> referenced_value{0};
    int reference_completions = 0;
    hpx::this_thread::experimental::sync_wait(
        ex::starts_on(scheduler, reference_value_sender{&referenced_value}) |
        ex::bulk(4, [](int, std::atomic<int>& value) { ++value; }) |
        ex::then([&](std::atomic<int>& value) {
            HPX_TEST(&value == &referenced_value);
            ++reference_completions;
        }));
    HPX_TEST_EQ(referenced_value.load(), 4);
    HPX_TEST_EQ(reference_completions, 1);

    // An exception before launching workers must release their reserved
    // work state and reach the receiver.
    throwing_move_value throwing_value;
    int throwing_value_calls = 0;
    HPX_TEST_THROW(
        hpx::this_thread::experimental::sync_wait(
            ex::bulk(scheduler, throwing_move_sender{&throwing_value}, 4,
                [&](int, throwing_move_value&) { ++throwing_value_calls; })),
        std::runtime_error);
    HPX_TEST_EQ(throwing_value_calls, 0);

    // The range-size check must accept narrow integral size() results.
    std::atomic<int> char_shape_sum{0};
    char_sized_shape char_shape;
    hpx::this_thread::experimental::sync_wait(ex::bulk(scheduler, ex::just(),
        char_shape, [&](int value) { char_shape_sum.fetch_add(value); }));
    HPX_TEST_EQ(char_shape_sum.load(), 3);

    // A copy-only callable must retain the HPX bulk sender's lvalue path.
    int copy_only_calls = 0;
    copy_only_work copy_only(copy_only_calls);
    auto copy_only_sender = ex::bulk(ex::just(), 10, copy_only);
    hpx::this_thread::experimental::sync_wait(copy_only_sender);
    HPX_TEST_EQ(copy_only_calls, 10);

    auto unscheduled_sender = ex::bulk(ex::just(), 2, [](int) {});
    static_assert(!has_unscheduled_thread_pool_bulk_transform<
        decltype(unscheduled_sender)>);
    hpx::this_thread::experimental::sync_wait(unscheduled_sender);

    // The thread-pool sender uses 32-bit queue indices. Large shapes must
    // fail instead of reporting success without invoking the callback.
    int large_shape_calls = 0;
    HPX_TEST_THROW(hpx::this_thread::experimental::sync_wait(
                       ex::starts_on(scheduler, ex::just()) |
                       ex::bulk(std::uint64_t{1} << 32,
                           [&](std::uint64_t) { ++large_shape_calls; })),
        std::length_error);
    HPX_TEST_EQ(large_shape_calls, 0);

    // Check full-range coverage without processing billions of elements.
    std::mutex boundary_mutex;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> ranges;
    auto record_boundary = [&](std::uint32_t first, std::uint32_t last) {
        std::lock_guard lock(boundary_mutex);
        ranges.emplace_back(first, last);
    };
    hpx::this_thread::experimental::sync_wait(
        ex::starts_on(scheduler, ex::just()) |
        ex::bulk_chunked(ex::par, (std::numeric_limits<std::uint32_t>::max)(),
            record_boundary));
    std::sort(ranges.begin(), ranges.end());
    std::uint64_t covered = 0;
    for (auto const& [first, last] : ranges)
    {
        HPX_TEST_EQ(first, covered);
        HPX_TEST(last > first);
        covered = last;
    }
    HPX_TEST_EQ(covered, (std::numeric_limits<std::uint32_t>::max)());

    auto fail_element = [](std::uint32_t) {
        throw std::runtime_error("bulk boundary");
    };
    HPX_TEST_THROW(
        hpx::this_thread::experimental::sync_wait(
            ex::starts_on(scheduler, ex::just()) |
            ex::bulk_unchunked(ex::par,
                (std::numeric_limits<std::uint32_t>::max)(), fail_element)),
        hpx::exception_list);
    HPX_TEST_THROW(hpx::this_thread::experimental::sync_wait(
                       ex::starts_on(scheduler, ex::just()) |
                       ex::bulk((std::numeric_limits<std::uint32_t>::max)(),
                           fail_element)),
        hpx::exception_list);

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
