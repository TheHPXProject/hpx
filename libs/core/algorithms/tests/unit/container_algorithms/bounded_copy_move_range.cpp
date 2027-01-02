//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <forward_list>
#include <memory>
#include <numeric>
#include <ranges>
#include <span>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {
    template <typename I>
    struct sentinel
    {
        I end;
        friend bool operator==(I it, sentinel s)
        {
            return it == s.end;
        }
        friend std::ptrdiff_t operator-(sentinel s, I it)
        {
            return s.end - it;
        }
        friend std::ptrdiff_t operator-(I it, sentinel s)
        {
            return it - s.end;
        }
    };

    template <typename I>
    sentinel(I) -> sentinel<I>;

    template <typename I>
    struct unsized_sentinel
    {
        I end;
        friend bool operator==(I it, unsized_sentinel s)
        {
            return it == s.end;
        }
    };

    template <typename Algorithm, typename Policy>
    void test_large_transfer(Algorithm algorithm, Policy policy,
        std::size_t input_size, std::size_t output_size)
    {
        std::vector<int> input(input_size);
        std::iota(input.begin(), input.end(), 0);
        std::vector<int> output(output_size + 1, -1);
        auto result =
            algorithm(policy, input, std::span(output).first(output_size));
        auto end = [&]() {
            if constexpr (hpx::is_async_execution_policy_v<Policy>)
                return result.get();
            else
                return result;
        }();
        auto const count = (std::min) (input_size, output_size);
        HPX_TEST(end.in == input.begin() + static_cast<std::ptrdiff_t>(count));
        HPX_TEST(end.out ==
            std::span(output).begin() + static_cast<std::ptrdiff_t>(count));
        for (std::size_t i = 0; i != count; ++i)
            HPX_TEST_EQ(output[i], static_cast<int>(i));
        HPX_TEST(
            std::all_of(output.begin() + static_cast<std::ptrdiff_t>(count),
                output.end(), [](int value) { return value == -1; }));
    }

    template <typename Algorithm>
    void test_bounds(Algorithm algorithm)
    {
        using namespace hpx::execution;
        auto const chunked =
            par.with(hpx::execution::experimental::static_chunk_size(100));
        test_large_transfer(algorithm, chunked, 4097, 8193);
        test_large_transfer(algorithm, chunked, 8193, 4097);
        test_large_transfer(algorithm, chunked(task), 4097, 8193);
        test_large_transfer(algorithm, chunked(task), 8193, 4097);
        int in[]{1, 2, 3};
        int out[]{0, 0, 0, 99};
        auto short_output = algorithm(par, in, in + 3, out, sentinel{out + 2});
        HPX_TEST(short_output.in == in + 2);
        HPX_TEST(short_output.out == out + 2);
        HPX_TEST_EQ(out[1], 2);
        HPX_TEST_EQ(out[2], 0);

        using sized_range = std::ranges::subrange<int*, unsized_sentinel<int*>,
            std::ranges::subrange_kind::sized>;
        auto sized_only = algorithm(
            par, sized_range(in, {in + 3}, 3), sized_range(out, {out + 1}, 1));
        HPX_TEST(sized_only.in == in + 1);
        HPX_TEST(sized_only.out == out + 1);
        static_assert(!std::is_invocable_v<Algorithm, decltype(par), int*,
            unsized_sentinel<int*>, int*, int*>);

        auto short_input = algorithm(par(task), in, out).get();
        HPX_TEST(short_input.in == in + 3);
        HPX_TEST(short_input.out == out + 3);
        HPX_TEST_EQ(out[3], 99);

        auto empty = algorithm(seq, in, sentinel{in + 3}, out, out);
        HPX_TEST(empty.in == in);
        HPX_TEST(empty.out == out);
        empty = algorithm(seq, in, sentinel{in}, out, out + 4);
        HPX_TEST(empty.in == in);
        HPX_TEST(empty.out == out);

        auto borrowed =
            algorithm(seq, std::vector<int>{1, 2}, std::span<int>(out));
        static_assert(
            std::is_same_v<decltype(borrowed.in), std::ranges::dangling>);
        HPX_TEST(borrowed.out == std::span<int>(out).begin() + 2);
        auto tmp_output = algorithm(seq, in, std::vector<int>(2));
        static_assert(
            std::is_same_v<decltype(tmp_output.out), std::ranges::dangling>);
        HPX_TEST(tmp_output.in == in + 2);

        namespace ex = hpx::execution::experimental;
        auto executor = ex::explicit_scheduler_executor(
            ex::thread_pool_policy_scheduler(hpx::launch::async));
        auto sender = algorithm(par(task).on(executor), in, out);
        static_assert(ex::is_sender_v<decltype(sender)>);
        auto value =
            hpx::this_thread::experimental::sync_wait(std::move(sender));
        HPX_TEST(value.has_value());
        if (value)
        {
            HPX_TEST(std::get<0>(*value).out == out + 3);
        }

        int* output_iterator = out;
        auto legacy = algorithm(par, in, output_iterator);
        HPX_TEST(legacy.out == out + 3);
        static_assert(!std::is_invocable_v<Algorithm, decltype(par),
            std::forward_list<int>&, std::vector<int>&>);
        static_assert(!std::is_invocable_v<Algorithm, decltype(par),
            std::vector<int>&, std::vector<int> const&>);
    }
}    // namespace

int hpx_main()
{
    test_bounds(hpx::ranges::copy);
    test_bounds(hpx::ranges::move);
    int source[]{1, 2, 3};
    int dest[]{0, 0, 99};
    auto counted = hpx::ranges::copy_n(
        hpx::execution::par, source, 3, dest, sentinel{dest + 2});
    HPX_TEST(counted.in == source + 2);
    HPX_TEST(counted.out == dest + 2);
    HPX_TEST_EQ(dest[1], 2);
    HPX_TEST_EQ(dest[2], 99);
    counted = hpx::ranges::copy_n(
        hpx::execution::par(hpx::execution::task), source, -1, dest, dest + 2)
                  .get();
    HPX_TEST(counted.in == source);
    HPX_TEST(counted.out == dest);

    std::array<std::unique_ptr<int>, 2> input{
        {std::make_unique<int>(1), std::make_unique<int>(2)}};
    std::array<std::unique_ptr<int>, 1> output;
    auto result = hpx::ranges::move(hpx::execution::par, input, output);
    HPX_TEST(result.in == input.begin() + 1);
    HPX_TEST(result.out == output.end());
    HPX_TEST(!input[0]);
    HPX_TEST(input[1] != nullptr);
    HPX_TEST_EQ(*output[0], 1);
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
