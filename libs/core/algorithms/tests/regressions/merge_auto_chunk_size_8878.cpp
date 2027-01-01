//  Copyright (c) 2026 vivs24307-maker
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// #8878: merge failed to compile with executor parameters that measure a
// testing chunk first (auto_chunk_size, persistent_auto_chunk_size). Its loop
// body runs on the chunks of its reshape function, which the testing chunk
// doesn't go through.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstddef>
#include <functional>
#include <numeric>
#include <random>
#include <type_traits>
#include <vector>

using vec = std::vector<int>;

struct chunk_observer
{
    template <typename Executor>
    void collect_execution_parameters(Executor&&, std::size_t count,
        std::size_t cores, std::size_t, std::size_t chunk_size) noexcept
    {
        count_ = count;
        cores_ = cores;
        chunk_size_ = chunk_size;
    }

    std::size_t count_ = 0;
    std::size_t cores_ = 0;
    std::size_t chunk_size_ = 0;
};

namespace hpx::execution::experimental {
    template <>
    struct is_executor_parameters<chunk_observer> : std::true_type
    {
    };
}    // namespace hpx::execution::experimental

void test_merge_chunk_count()
{
    namespace ex = hpx::execution;
    namespace exp = hpx::execution::experimental;

    vec a(50000);
    vec b(50000);
    vec result(a.size() + b.size());
    std::iota(a.begin(), a.end(), 0);
    std::iota(b.begin(), b.end(), 50000);
    vec expected(result.size());
    std::merge(a.begin(), a.end(), b.begin(), b.end(), expected.begin());

    auto const chunk_count = [&](auto parameters, auto comp,
                                 bool expect_multiple,
                                 bool expect_at_most_one_per_core) {
        chunk_observer observer;
        auto params =
            exp::join_executor_parameters(parameters, std::ref(observer));
        std::fill(result.begin(), result.end(), -1);
        hpx::merge(ex::par.with(params), a.begin(), a.end(), b.begin(), b.end(),
            result.begin(), comp);

        HPX_TEST_LT(std::size_t(0), observer.chunk_size_);
        HPX_TEST(result == expected);
        if (observer.chunk_size_ == 0)
        {
            return std::size_t(0);
        }
        auto const chunks =
            (observer.count_ + observer.chunk_size_ - 1) / observer.chunk_size_;
        if (expect_multiple)
        {
            HPX_TEST_LT(observer.cores_, chunks);
        }
        if (expect_at_most_one_per_core)
        {
            HPX_TEST_LTE(chunks, observer.cores_);
        }
        return chunks;
    };

    auto const less = std::less<int>{};
    auto const short_auto = chunk_count(
        exp::auto_chunk_size(std::chrono::microseconds(1)), less, true, false);
    auto const long_auto = chunk_count(
        exp::auto_chunk_size(std::chrono::seconds(1)), less, false, false);
    auto const short_persistent = chunk_count(
        exp::persistent_auto_chunk_size(
            std::chrono::nanoseconds(10), std::chrono::microseconds(1)),
        less, true, false);
    auto const long_persistent =
        chunk_count(exp::persistent_auto_chunk_size(
                        std::chrono::nanoseconds(10), std::chrono::seconds(1)),
            less, false, false);

    chunk_count(exp::auto_chunk_size(), hpx::large_task(less), false, true);
    chunk_count(
        exp::persistent_auto_chunk_size(), hpx::large_task(less), false, true);

    // With four cores, the search bound must not reduce 100 elements to a
    // single chunk when an expensive comparator asks for one per core.
    vec small_a(50);
    vec small_b(50);
    vec small_result(100, -1);
    vec small_expected(100);
    std::iota(small_a.begin(), small_a.end(), 0);
    std::iota(small_b.begin(), small_b.end(), 50);
    std::merge(small_a.begin(), small_a.end(), small_b.begin(), small_b.end(),
        small_expected.begin());
    chunk_observer small_observer;
    auto small_params = exp::join_executor_parameters(
        exp::auto_chunk_size(), std::ref(small_observer));
    hpx::merge(ex::par.with(small_params), small_a.begin(), small_a.end(),
        small_b.begin(), small_b.end(), small_result.begin(),
        hpx::large_task(less));
    HPX_TEST(small_result == small_expected);
    HPX_TEST_NEQ(std::size_t(0), small_observer.chunk_size_);
    if (small_observer.chunk_size_ != 0)
    {
        auto const small_chunks =
            (small_observer.count_ + small_observer.chunk_size_ - 1) /
            small_observer.chunk_size_;
        HPX_TEST_EQ(small_chunks, small_observer.cores_);
    }

    auto const medium_auto = chunk_count(
        exp::auto_chunk_size(), hpx::medium_task(less), true, false);
    auto const medium_persistent = chunk_count(
        exp::persistent_auto_chunk_size(), hpx::medium_task(less), true, false);
    auto const min_search_chunk =
        std::size_t(16) * std::bit_width(a.size() + b.size());
    auto const max_search_chunks =
        (a.size() + b.size() + min_search_chunk - 1) / min_search_chunk;
    HPX_TEST_LTE(medium_auto, max_search_chunks);
    HPX_TEST_LTE(medium_persistent, max_search_chunks);

    HPX_TEST_LT(long_auto, short_auto);
    HPX_TEST_LT(long_persistent, short_persistent);
}

void test_estimate_exceeds_target()
{
    namespace exp = hpx::execution::experimental;

    hpx::execution::parallel_executor exec;
    auto const auto_params =
        exp::auto_chunk_size(std::chrono::nanoseconds(500));
    auto const persistent_params = exp::persistent_auto_chunk_size(
        std::chrono::nanoseconds(0), std::chrono::nanoseconds(500));

    HPX_TEST_EQ(auto_params.get_chunk_size(
                    exec, std::chrono::nanoseconds(1000), 4, 100000),
        std::size_t(25000));
    HPX_TEST_EQ(persistent_params.get_chunk_size(
                    exec, std::chrono::nanoseconds(1000), 4, 100000),
        std::size_t(25000));
    auto const two_microsecond_auto =
        exp::auto_chunk_size(std::chrono::microseconds(2));
    HPX_TEST_EQ(two_microsecond_auto.get_chunk_size(
                    exec, std::chrono::nanoseconds(1000), 4, 100000),
        std::size_t(2));
    auto const two_microsecond_persistent = exp::persistent_auto_chunk_size(
        std::chrono::nanoseconds(0), std::chrono::microseconds(2));
    HPX_TEST_EQ(two_microsecond_persistent.get_chunk_size(
                    exec, std::chrono::nanoseconds(1000), 4, 100000),
        std::size_t(2));
    HPX_TEST_EQ(two_microsecond_auto.get_chunk_size(
                    exec, hpx::chrono::picoseconds(500), 4, 100000),
        std::size_t(4000));
    HPX_TEST_EQ(two_microsecond_persistent.get_chunk_size(
                    exec, hpx::chrono::picoseconds(500), 4, 100000),
        std::size_t(4000));
    auto const long_target_auto = exp::auto_chunk_size(std::chrono::days(200));
    auto const long_target_persistent = exp::persistent_auto_chunk_size(
        std::chrono::seconds(1), std::chrono::days(200));
    HPX_TEST_EQ(long_target_auto.get_chunk_size(
                    exec, std::chrono::seconds(1), 4, 20000000),
        std::size_t(17280000));
    HPX_TEST_EQ(long_target_persistent.get_chunk_size(
                    exec, std::chrono::seconds(1), 4, 20000000),
        std::size_t(17280000));
    HPX_TEST_EQ(
        auto_params.get_chunk_size(exec, hpx::chrono::null_duration, 4, 100000),
        std::size_t(25000));
    HPX_TEST_EQ(persistent_params.get_chunk_size(
                    exec, hpx::chrono::null_duration, 4, 100000),
        std::size_t(25000));
}

template <typename Parameters>
void test_merge(Parameters const& params, vec const& a, vec const& b)
{
    namespace ex = hpx::execution;

    vec expected(a.size() + b.size());
    std::merge(a.begin(), a.end(), b.begin(), b.end(), expected.begin());

    {
        vec r(a.size() + b.size());
        auto const result = hpx::merge(ex::par.with(params), a.begin(), a.end(),
            b.begin(), b.end(), r.begin());
        HPX_TEST(result == r.end());
        HPX_TEST(r == expected);
    }
    {
        vec r(a.size() + b.size());
        auto const result =
            hpx::ranges::merge(ex::par.with(params), a, b, r.begin());
        HPX_TEST(result.out == r.end());
        HPX_TEST(r == expected);
    }
    {
        vec r(a.size() + b.size());
        auto f = hpx::merge(ex::par(ex::task).with(params), a.begin(), a.end(),
            b.begin(), b.end(), r.begin());
        HPX_TEST(f.get() == r.end());
        HPX_TEST(r == expected);
    }
}

int hpx_main()
{
    namespace exp = hpx::execution::experimental;

    test_merge_chunk_count();
    test_estimate_exceeds_target();

    std::mt19937 gen(42);
    std::uniform_int_distribution<int> dist(0, 100);

    for (std::size_t size : {0, 1, 2, 7, 100, 1000, 10007})
    {
        vec a(size);
        vec b(size / 2 + 1);
        std::generate(a.begin(), a.end(), [&] { return dist(gen); });
        std::generate(b.begin(), b.end(), [&] { return dist(gen); });
        std::sort(a.begin(), a.end());
        std::sort(b.begin(), b.end());

        test_merge(exp::auto_chunk_size(), a, b);
        test_merge(exp::auto_chunk_size(10), a, b);
        test_merge(exp::persistent_auto_chunk_size(), a, b);
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
