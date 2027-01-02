//  Copyright (c) 2027 praykaria31
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/init_runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <concepts>
#include <cstddef>
#include <forward_list>
#include <iterator>
#include <numeric>
#include <ranges>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

struct stencil_element
{
    bool selected;
};

template <typename Partition>
void test_outputs(Partition partition)
{
    for (std::size_t const count : {0, 513})
    {
        for (int const pattern : {0, 1, 2})
        {
            std::vector<int> payload(count);
            std::iota(payload.begin(), payload.end(), 0);
            std::vector<stencil_element> stencil(count);
            std::vector<long> expected_true;
            std::vector<long> expected_false;
            for (std::size_t i = 0; i != count; ++i)
            {
                bool const selected = pattern == 2 || (pattern == 1 && i % 2);
                stencil[i].selected = selected;
                (selected ? expected_true : expected_false)
                    .push_back(payload[i]);
            }

            // Only the final size of each partition is writable.
            std::vector<long> selected(expected_true.size(), -1);
            std::vector<long> rejected(expected_false.size(), -1);
            std::atomic<std::size_t> calls{0};
            auto pred = [&calls](bool value) {
                calls.fetch_add(1, std::memory_order_relaxed);
                return value;
            };
            auto result = partition(payload.cbegin(), payload.cend(),
                stencil.cbegin(), selected.begin(), rejected.begin(), pred,
                &stencil_element::selected);
            HPX_TEST(result.in == payload.cend());
            HPX_TEST(result.out1 == selected.end());
            HPX_TEST(result.out2 == rejected.end());
            HPX_TEST(selected == expected_true);
            HPX_TEST(rejected == expected_false);
            HPX_TEST_EQ(calls.load(), count);
        }
    }
}

template <typename Policy>
void test_exceptions(Policy policy)
{
    std::vector<int> payload(513);
    std::vector<stencil_element> stencil(payload.size(), {true});
    std::vector<long> selected(payload.size());
    std::vector<long> rejected(payload.size());
    try
    {
        auto result = hpx::ranges::partition_copy(
            policy, payload.begin(), payload.end(), stencil.begin(),
            selected.begin(), rejected.begin(),
            [](bool) -> bool { throw std::runtime_error("stencil predicate"); },
            &stencil_element::selected);
        if constexpr (hpx::is_async_execution_policy_v<Policy>)
        {
            result.get();
        }
        HPX_TEST(false);
    }
    catch (hpx::exception_list const& errors)
    {
        HPX_TEST(errors.size() != 0);
    }
}

template <bool MoveOnlyPayload>
void test_move_only_input()
{
    std::istringstream stream(MoveOnlyPayload ? "10 20 30 40" : "0 1 0 1");
    auto input = std::views::istream<int>(stream);
    using iterator = decltype(input.begin());
    static_assert(std::input_iterator<iterator>);
    static_assert(!std::copy_constructible<iterator>);

    int payload[] = {10, 20, 30, 40};
    int stencil[] = {0, 1, 0, 1};
    std::vector<int> selected(2);
    std::vector<int> rejected(2);
    int calls = 0;
    auto pred = [&calls](int value) {
        ++calls;
        return value != 0;
    };
    auto check = [&](auto result, auto const& end) {
        HPX_TEST(result.in == end);
        HPX_TEST(result.out1 == selected.end());
        HPX_TEST(result.out2 == rejected.end());
    };
    if constexpr (MoveOnlyPayload)
    {
        auto result = hpx::ranges::partition_copy(input.begin(), input.end(),
            std::begin(stencil), selected.begin(), rejected.begin(), pred);
        static_assert(std::same_as<decltype(result),
            hpx::ranges::partition_copy_result<iterator,
                std::vector<int>::iterator, std::vector<int>::iterator>>);
        check(std::move(result), input.end());
    }
    else
    {
        check(
            hpx::ranges::partition_copy(std::begin(payload), std::end(payload),
                input.begin(), selected.begin(), rejected.begin(), pred),
            std::end(payload));
    }
    HPX_TEST((selected == std::vector<int>{20, 40}));
    HPX_TEST((rejected == std::vector<int>{10, 30}));
    HPX_TEST_EQ(calls, 4);
}

int hpx_main()
{
    namespace ex = hpx::execution;
    auto parallel = ex::par.with(ex::experimental::static_chunk_size(37));

    test_outputs(
        [](auto... args) { return hpx::ranges::partition_copy(args...); });
    test_outputs([](auto... args) {
        return hpx::ranges::partition_copy(ex::seq, args...);
    });
    test_outputs([parallel](auto... args) {
        return hpx::ranges::partition_copy(parallel, args...);
    });
    test_outputs([](auto... args) {
        return hpx::ranges::partition_copy(ex::seq(ex::task), args...).get();
    });
    test_outputs([parallel](auto... args) {
        return hpx::ranges::partition_copy(parallel(ex::task), args...).get();
    });

    std::forward_list<int> payload{1, 2, 3, 4, 5};
    std::forward_list<char> stencil{'n', 'y', 'y', 'n', 'y'};
    std::forward_list<long> selected(3);
    std::vector<long> rejected(2);
    auto result = hpx::ranges::partition_copy(
        ex::par.with(ex::experimental::static_chunk_size(1)), payload.begin(),
        payload.end(), stencil.begin(), selected.begin(), rejected.begin(),
        [](char value) { return value == 'y'; });
    HPX_TEST(result.in == payload.end());
    HPX_TEST(result.out1 == selected.end());
    HPX_TEST(result.out2 == rejected.end());
    HPX_TEST((selected == std::forward_list<long>{2, 3, 5}));
    HPX_TEST((rejected == std::vector<long>{1, 4}));

    std::vector<long> appended_true;
    std::vector<long> appended_false;
    auto appended = hpx::ranges::partition_copy(payload.begin(), payload.end(),
        stencil.begin(), std::back_inserter(appended_true),
        std::back_inserter(appended_false),
        [](char value) { return value == 'y'; });
    HPX_TEST(appended.in == payload.end());
    HPX_TEST((appended_true == std::vector<long>{2, 3, 5}));
    HPX_TEST((appended_false == std::vector<long>{1, 4}));

    test_move_only_input<true>();
    test_move_only_input<false>();
    test_exceptions(ex::seq);
    test_exceptions(parallel);
    test_exceptions(ex::seq(ex::task));
    test_exceptions(parallel(ex::task));
    return hpx::local::finalize();
}

int main()
{
    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.os_threads=4"};
    HPX_TEST_EQ(hpx::local::init(hpx_main, 0, nullptr, init_args), 0);
    return hpx::util::report_errors();
}
