//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx_main.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <functional>
#include <type_traits>
#include <utility>
#include <vector>

template <typename ExecutionCategory>
struct recording_executor
{
    using execution_category = ExecutionCategory;

    explicit recording_executor(std::atomic<std::size_t>& calls)
      : calls_(calls)
    {
    }

    bool operator==(recording_executor const& rhs) const noexcept
    {
        return &calls_.get() == &rhs.calls_.get();
    }

    recording_executor const& context() const noexcept
    {
        return *this;
    }

    template <typename F, typename... Ts>
    decltype(auto) sync_execute(F&& f, Ts&&... ts) const
    {
        calls_.get().fetch_add(1, std::memory_order_relaxed);
        return std::invoke(std::forward<F>(f), std::forward<Ts>(ts)...);
    }

private:
    std::reference_wrapper<std::atomic<std::size_t>> calls_;
};

namespace hpx::execution::experimental {
    template <typename ExecutionCategory>
    struct is_one_way_executor<recording_executor<ExecutionCategory>>
      : std::true_type
    {
    };
}    // namespace hpx::execution::experimental

#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

template <typename ExPolicy>
void test_shift(ExPolicy policy, std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<int> values(8,
        hpx::explicit_container_layout(
            {3, 5}, {localities.front(), localities.back()}));

    for (std::size_t i = 0; i != values.size(); ++i)
    {
        values[i] = static_cast<int>(i + 1);
    }

    auto result = hpx::shift_left(policy, values.begin(), values.end(), 2);
    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
    {
        HPX_TEST(result.get() == values.begin() + 6);
    }
    else
    {
        HPX_TEST(result == values.begin() + 6);
    }

    for (std::size_t i = 0; i != 6; ++i)
    {
        HPX_TEST_EQ(static_cast<int>(values[i]), static_cast<int>(i + 3));
    }

    for (std::size_t i = 0; i != values.size(); ++i)
    {
        values[i] = static_cast<int>(i + 1);
    }

    auto partial =
        hpx::shift_left(policy, values.begin() + 1, values.begin() + 7, 2);
    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
    {
        HPX_TEST(partial.get() == values.begin() + 5);
    }
    else
    {
        HPX_TEST(partial == values.begin() + 5);
    }

    HPX_TEST_EQ(static_cast<int>(values[0]), 1);
    for (std::size_t i = 1; i != 5; ++i)
    {
        HPX_TEST_EQ(static_cast<int>(values[i]), static_cast<int>(i + 3));
    }
    HPX_TEST_EQ(static_cast<int>(values[7]), 8);

    auto zero = hpx::shift_left(policy, values.begin(), values.end(), 0);
    auto large = hpx::shift_left(policy, values.begin(), values.end(), 8);
    auto larger = hpx::shift_left(policy, values.begin(), values.end(), 9);
    auto negative = hpx::shift_left(policy, values.begin(), values.end(), -1);
    auto empty =
        hpx::shift_left(policy, values.begin() + 2, values.begin() + 2, 1);
    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
    {
        HPX_TEST(zero.get() == values.end());
        HPX_TEST(large.get() == values.begin());
        HPX_TEST(larger.get() == values.begin());
        HPX_TEST(negative.get() == values.end());
        HPX_TEST(empty.get() == values.begin() + 2);
    }
    else
    {
        HPX_TEST(zero == values.end());
        HPX_TEST(large == values.begin());
        HPX_TEST(larger == values.begin());
        HPX_TEST(negative == values.end());
        HPX_TEST(empty == values.begin() + 2);
    }

    HPX_TEST_EQ(static_cast<int>(values[0]), 1);
    HPX_TEST_EQ(static_cast<int>(values[1]), 4);
    HPX_TEST_EQ(static_cast<int>(values[7]), 8);
}

void test_without_policy(std::vector<hpx::id_type> const& localities)
{
    hpx::partitioned_vector<int> values(8,
        hpx::explicit_container_layout(
            {3, 5}, {localities.back(), localities.front()}));

    for (std::size_t i = 0; i != values.size(); ++i)
    {
        values[i] = static_cast<int>(i + 1);
    }

    HPX_TEST(
        hpx::shift_left(values.begin(), values.end(), 3) == values.begin() + 5);
    for (std::size_t i = 0; i != 5; ++i)
    {
        HPX_TEST_EQ(static_cast<int>(values[i]), static_cast<int>(i + 4));
    }
}

void test_scheduler_policy(std::vector<hpx::id_type> const& localities)
{
    namespace ex = hpx::execution::experimental;
    namespace tt = hpx::this_thread::experimental;
    auto executor =
        ex::explicit_scheduler_executor(ex::thread_pool_scheduler{});
    auto policy = hpx::execution::par(hpx::execution::task).on(executor);

    hpx::partitioned_vector<int> values(8,
        hpx::explicit_container_layout(
            {3, 5}, {localities.front(), localities.back()}));
    for (std::size_t i = 0; i != values.size(); ++i)
    {
        values[i] = static_cast<int>(i + 1);
    }

    auto operation = hpx::shift_left(policy, values.begin(), values.end(), 2);
    HPX_TEST_EQ(static_cast<int>(values[0]), 1);
    auto result = tt::sync_wait(std::move(operation));
    HPX_TEST(hpx::get<0>(result.value()) == values.begin() + 6);
    for (std::size_t i = 0; i != 6; ++i)
    {
        HPX_TEST_EQ(static_cast<int>(values[i]), static_cast<int>(i + 3));
    }
}

int main()
{
    auto const localities = hpx::find_all_localities();
    test_without_policy(localities);
    test_shift(hpx::execution::seq, localities);
    test_shift(hpx::execution::par, localities);
    test_shift(hpx::execution::par_unseq, localities);
    test_shift(hpx::execution::seq(hpx::execution::task), localities);
    test_shift(hpx::execution::par(hpx::execution::task), localities);
    test_shift(hpx::execution::unseq(hpx::execution::task), localities);
    test_shift(hpx::execution::par_unseq(hpx::execution::task), localities);
    test_shift(hpx::execution::seq.on(hpx::execution::sequenced_executor{}),
        localities);
    test_shift(hpx::execution::seq(hpx::execution::task)
                   .on(hpx::execution::sequenced_executor{}),
        localities);
    test_shift(hpx::execution::par.on(hpx::execution::parallel_executor{}),
        localities);
    std::atomic<std::size_t> unseq_calls{0};
    test_shift(hpx::execution::unseq.on(
                   recording_executor<hpx::execution::sequenced_execution_tag>{
                       unseq_calls}),
        localities);
    HPX_TEST(unseq_calls.load() != 0);
    std::atomic<std::size_t> par_unseq_calls{0};
    test_shift(hpx::execution::par_unseq.on(
                   recording_executor<hpx::execution::parallel_execution_tag>{
                       par_unseq_calls}),
        localities);
    HPX_TEST(par_unseq_calls.load() != 0);
    test_scheduler_policy(localities);
    return hpx::util::report_errors();
}
