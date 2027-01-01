//  Copyright (c) 2027 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/execution.hpp>
#include <hpx/hpx_main.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
#include <execution>
#endif
#include <numeric>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(HPX_HAVE_STATIC_LINKING)
HPX_REGISTER_PARTITIONED_VECTOR(int)
#endif

struct descending_key
{
    std::uint32_t failing_owner = hpx::naming::invalid_locality_id;

    bool operator()(int a, int b) const
    {
        if (failing_owner != hpx::naming::invalid_locality_id &&
            hpx::get_locality_id() == failing_owner)
            throw std::runtime_error("inplace_merge comparison on owner");
        return a / 10 > b / 10;
    }
};

template <typename Merge>
void test_merge(Merge merge, std::vector<int> input, std::ptrdiff_t first,
    std::ptrdiff_t middle, std::ptrdiff_t last, std::size_t partitions = 4)
{
    auto sites = hpx::find_all_localities();
    std::reverse(sites.begin(), sites.end());
    hpx::partitioned_vector<int> values(
        input.size(), 0, hpx::container_layout(partitions, sites));
    std::vector<std::size_t> indices(input.size());
    std::iota(indices.begin(), indices.end(), std::size_t{0});
    values.set_values(hpx::launch::sync, indices, input);
    std::inplace_merge(input.begin() + first, input.begin() + middle,
        input.begin() + last, descending_key{});
    merge(
        values.begin() + first, values.begin() + middle, values.begin() + last);
    HPX_TEST(values.get_values(hpx::launch::sync, indices) == input);
}

int main()
{
    using namespace hpx::execution;
    auto no_policy = [](auto first, auto middle, auto last) {
        hpx::inplace_merge(first, middle, last, descending_key{});
    };
    auto par_task = [](auto first, auto middle, auto last) {
        hpx::inplace_merge(par(task), first, middle, last, descending_key{})
            .get();
    };
    // The units digits distinguish equivalent keys and expose unstable ties.
    // The two sentinels outside the merged range must remain untouched.
    std::vector<int> const data = {
        99, 41, 32, 23, 24, 15, 46, 37, 28, 19, 7, 88};
    test_merge(no_policy, data, 1, 6, 11);
    test_merge(par_task, data, 1, 6, 11);
    test_merge(par_task, data, 1, 5, 5);
    test_merge(no_policy, data, 2, 2, 2);
    test_merge(no_policy, {11, 22, 33, 0, 0, 0, 0, 0}, 0, 1, 2);
    test_merge(
        par_task, {99, 41, 32, 23, 24, 15, 46, 37, 28, 19, 7, 88}, 4, 6, 11);

    // Equivalent keys straddle each destination partition boundary.
    constexpr std::ptrdiff_t half = 65537;
    std::vector<int> large(2 * half);
    for (std::ptrdiff_t i = 0; i < half; ++i)
    {
        auto const key = static_cast<int>(half - i);
        large[static_cast<std::size_t>(i)] = 10 * key + 1;
        large[static_cast<std::size_t>(half + i)] = 10 * key + 2;
    }
    test_merge(par_task, std::move(large), 0, half, 2 * half, 2);

    hpx::partitioned_vector<int> v(
        16, 1, hpx::container_layout(4, hpx::find_all_localities()));
#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
    test_merge(
        [](auto first, auto middle, auto last) {
            hpx::inplace_merge(
                std::execution::seq, first, middle, last, descending_key{});
        },
        data, 1, 6, 11);
#endif

    namespace ex = hpx::execution::experimental;
    auto future_executor = ex::scheduler_executor(
        ex::thread_pool_policy_scheduler(hpx::launch::async));
    v[7] = 2;
    auto future = hpx::inplace_merge(
        par(task).on(future_executor), v.begin(), v.begin() + 8, v.end());
    static_assert(std::is_same_v<decltype(future), hpx::future<void>>);
    future.get();
    HPX_TEST_EQ(static_cast<int>(v[7]), 1);
    HPX_TEST_EQ(static_cast<int>(v[15]), 2);

    v[15] = 1;
    auto scheduler = ex::explicit_scheduler_executor(
        ex::thread_pool_policy_scheduler(hpx::launch::async));
    v[7] = 2;
    auto sender = hpx::inplace_merge(
        par(task).on(scheduler), v.begin(), v.begin() + 8, v.end());
    static_assert(ex::is_sender_v<decltype(sender)>);
    HPX_TEST_EQ(static_cast<int>(v[7]), 2);
    HPX_TEST(hpx::this_thread::experimental::sync_wait(std::move(sender))
            .has_value());

    HPX_TEST_EQ(static_cast<int>(v[7]), 1);
    HPX_TEST_EQ(static_cast<int>(v[15]), 2);

    hpx::inplace_merge(seq(task), v.begin(), v.begin(), v.end()).get();
    hpx::inplace_merge(par, v.begin(), v.begin() + 8, v.end());
    // A comparator failure on a remote output owner must reach the caller.
    // Other owners may already have assembled their output, but none may
    // overwrite its input before all owners have finished the merge.
    std::vector<int> const alternating = {
        150, 130, 110, 90, 70, 50, 30, 10, 140, 120, 100, 80, 60, 40, 20, 0};
    std::vector<std::size_t> positions(alternating.size());
    std::iota(positions.begin(), positions.end(), std::size_t{0});
    v.set_values(hpx::launch::sync, positions, alternating);
    auto const owner =
        hpx::naming::get_locality_id_from_id(hpx::find_all_localities().back());
    auto failed = hpx::inplace_merge(
        par(task), v.begin(), v.begin() + 8, v.end(), descending_key{owner});
    bool caught = false;
    try
    {
        failed.get();
    }
    catch (hpx::exception_list const&)
    {
        caught = true;
    }
    HPX_TEST(caught);
    HPX_TEST(v.get_values(hpx::launch::sync, positions) == alternating);
    return hpx::util::report_errors();
}
#endif
