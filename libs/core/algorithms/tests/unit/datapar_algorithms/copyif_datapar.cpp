//  Copyright (c) 2026 Mohammad Izaan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <iostream>
#include <iterator>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

#include "../algorithms/test_utils.hpp"

///////////////////////////////////////////////////////////////////////////////
unsigned int seed = std::random_device{}();
std::mt19937 gen(seed);

template <typename ExPolicy, typename IteratorTag>
void test_copy_if_iter(ExPolicy&& policy, IteratorTag)
{
    using base_iterator = std::vector<int>::iterator;
    using iterator = test::test_iterator<base_iterator, IteratorTag>;

    std::vector<int> c(10007);
    std::vector<int> d(c.size());
    auto middle = std::begin(c) + static_cast<std::ptrdiff_t>(c.size() / 2);
    std::iota(std::begin(c), middle, 0);
    std::fill(middle, std::end(c), -1);

    auto pred = [](auto const& i) { return !(i < 0); };

    auto dest_end = hpx::copy_if(policy, iterator(std::begin(c)),
        iterator(std::end(c)), std::begin(d), pred);

    std::size_t count = std::distance(std::begin(d), dest_end);
    HPX_TEST_EQ(count, static_cast<std::size_t>(c.size() / 2));

    std::vector<int> expected(c.size());
    auto std_end = std::copy_if(std::begin(c), std::end(c),
        std::begin(expected), [](int i) { return !(i < 0); });
    std::size_t exp_count = std::distance(std::begin(expected), std_end);
    HPX_TEST_EQ(count, exp_count);
    HPX_TEST(std::equal(std::begin(d), dest_end, std::begin(expected)));
}

template <typename ExPolicy, typename IteratorTag>
void test_copy_if_iter_async(ExPolicy&& policy, IteratorTag)
{
    using base_iterator = std::vector<int>::iterator;
    using iterator = test::test_iterator<base_iterator, IteratorTag>;

    std::vector<int> c(10007);
    std::vector<int> d(c.size());
    auto middle = std::begin(c) + static_cast<std::ptrdiff_t>(c.size() / 2);
    std::iota(std::begin(c), middle, 0);
    std::fill(middle, std::end(c), -1);

    auto pred = [](auto const& i) { return !(i < 0); };

    auto f = hpx::copy_if(policy, iterator(std::begin(c)),
        iterator(std::end(c)), std::begin(d), pred);
    f.wait();

    auto dest_end = f.get();
    std::size_t count = std::distance(std::begin(d), dest_end);
    HPX_TEST_EQ(count, static_cast<std::size_t>(c.size() / 2));

    std::vector<int> expected(c.size());
    auto std_end = std::copy_if(std::begin(c), std::end(c),
        std::begin(expected), [](int i) { return !(i < 0); });
    std::size_t exp_count = std::distance(std::begin(expected), std_end);
    HPX_TEST_EQ(count, exp_count);
    HPX_TEST(std::equal(std::begin(d), dest_end, std::begin(expected)));
}

template <typename IteratorTag>
void test_copy_if_tags()
{
    using namespace hpx::execution;

    test_copy_if_iter(simd, IteratorTag());
    test_copy_if_iter(par_simd, IteratorTag());
    test_copy_if_iter_async(simd(task), IteratorTag());
    test_copy_if_iter_async(par_simd(task), IteratorTag());
}

void copy_if_test()
{
    test_copy_if_tags<std::random_access_iterator_tag>();
    test_copy_if_tags<std::forward_iterator_tag>();
}

///////////////////////////////////////////////////////////////////////////////
template <typename ExPolicy, typename In, typename Out, typename Pred>
auto copy_if_test_invoke(
    ExPolicy&& policy, In first, In last, Out dest, Pred&& pred)
{
    if constexpr (hpx::is_async_execution_policy_v<std::decay_t<ExPolicy>>)
    {
        return hpx::copy_if(policy, first, last, dest, HPX_FORWARD(Pred, pred))
            .get();
    }
    else
    {
        return hpx::copy_if(policy, first, last, dest, HPX_FORWARD(Pred, pred));
    }
}

template <typename ExPolicy, typename Rng, typename Out, typename Pred>
auto copy_if_ranges_test_invoke(
    ExPolicy&& policy, Rng&& rng, Out dest, Pred&& pred)
{
    if constexpr (hpx::is_async_execution_policy_v<std::decay_t<ExPolicy>>)
    {
        return hpx::ranges::copy_if(
            policy, HPX_FORWARD(Rng, rng), dest, HPX_FORWARD(Pred, pred))
            .get();
    }
    else
    {
        return hpx::ranges::copy_if(
            policy, HPX_FORWARD(Rng, rng), dest, HPX_FORWARD(Pred, pred));
    }
}

template <typename ExPolicy, typename Rng, typename Out, typename Pred,
    typename Proj>
auto copy_if_ranges_test_invoke(
    ExPolicy&& policy, Rng&& rng, Out dest, Pred&& pred, Proj&& proj)
{
    if constexpr (hpx::is_async_execution_policy_v<std::decay_t<ExPolicy>>)
    {
        return hpx::ranges::copy_if(policy, HPX_FORWARD(Rng, rng), dest,
            HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj))
            .get();
    }
    else
    {
        return hpx::ranges::copy_if(policy, HPX_FORWARD(Rng, rng), dest,
            HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
    }
}

template <typename ExPolicy>
void test_copy_if_contiguous(ExPolicy policy)
{
    std::vector<std::size_t> const sizes = {0, 1, 2, 7, 16, 31, 64, 100, 10007};

    for (std::size_t sz : sizes)
    {
        // 1. All match
        {
            std::vector<int> c(sz, 5);
            std::vector<int> d(sz, 0);
            auto pred = [](auto const& x) { return x > 0; };

            auto res = copy_if_test_invoke(
                policy, c.begin(), c.end(), d.begin(), pred);
            HPX_TEST_EQ(static_cast<std::size_t>(res - d.begin()), sz);
            HPX_TEST(std::equal(c.begin(), c.end(), d.begin()));

            std::vector<int> d_rng(sz, 0);
            auto res_rng =
                copy_if_ranges_test_invoke(policy, c, d_rng.begin(), pred);
            HPX_TEST(res_rng.in == c.end());
            HPX_TEST_EQ(
                static_cast<std::size_t>(res_rng.out - d_rng.begin()), sz);
            HPX_TEST(std::equal(c.begin(), c.end(), d_rng.begin()));
        }

        // 2. None match
        {
            std::vector<int> c(sz, -5);
            std::vector<int> d(sz, 0);
            auto pred = [](auto const& x) { return x > 0; };

            auto res = copy_if_test_invoke(
                policy, c.begin(), c.end(), d.begin(), pred);
            HPX_TEST_EQ(
                static_cast<std::size_t>(res - d.begin()), std::size_t(0));

            std::vector<int> d_rng(sz, 0);
            auto res_rng =
                copy_if_ranges_test_invoke(policy, c, d_rng.begin(), pred);
            HPX_TEST(res_rng.in == c.end());
            HPX_TEST_EQ(static_cast<std::size_t>(res_rng.out - d_rng.begin()),
                std::size_t(0));
        }

        // 3. Alternate match
        {
            std::vector<int> c(sz);
            for (std::size_t i = 0; i != sz; ++i)
                c[i] = (i % 2 == 0) ? static_cast<int>(i) : -1;

            std::vector<int> d(sz, 0);
            std::vector<int> expected(sz, 0);
            auto pred = [](auto const& x) { return x >= 0; };

            auto exp_end = std::copy_if(c.begin(), c.end(), expected.begin(),
                [](int x) { return x >= 0; });
            std::size_t exp_count = std::distance(expected.begin(), exp_end);

            auto res = copy_if_test_invoke(
                policy, c.begin(), c.end(), d.begin(), pred);
            HPX_TEST_EQ(static_cast<std::size_t>(res - d.begin()), exp_count);
            HPX_TEST(std::equal(d.begin(), res, expected.begin()));

            std::vector<int> d_rng(sz, 0);
            auto res_rng =
                copy_if_ranges_test_invoke(policy, c, d_rng.begin(), pred);
            HPX_TEST(res_rng.in == c.end());
            HPX_TEST_EQ(static_cast<std::size_t>(res_rng.out - d_rng.begin()),
                exp_count);
            HPX_TEST(std::equal(d_rng.begin(), res_rng.out, expected.begin()));
        }

        // 4. Random data
        {
            std::uniform_int_distribution<> dis(-1000, 1000);
            std::vector<int> c(sz);
            std::generate(c.begin(), c.end(), [&]() { return dis(gen); });

            std::vector<int> d(sz, 0);
            std::vector<int> expected(sz, 0);
            auto pred = [](auto const& x) { return x > 0; };

            auto exp_end = std::copy_if(c.begin(), c.end(), expected.begin(),
                [](int x) { return x > 0; });
            std::size_t exp_count = std::distance(expected.begin(), exp_end);

            auto res = copy_if_test_invoke(
                policy, c.begin(), c.end(), d.begin(), pred);
            HPX_TEST_EQ(static_cast<std::size_t>(res - d.begin()), exp_count);
            HPX_TEST(std::equal(d.begin(), res, expected.begin()));

            std::vector<int> d_rng(sz, 0);
            auto res_rng =
                copy_if_ranges_test_invoke(policy, c, d_rng.begin(), pred);
            HPX_TEST(res_rng.in == c.end());
            HPX_TEST_EQ(static_cast<std::size_t>(res_rng.out - d_rng.begin()),
                exp_count);
            HPX_TEST(std::equal(d_rng.begin(), res_rng.out, expected.begin()));
        }
    }
}

template <typename ExPolicy>
void test_copy_if_boundaries(ExPolicy policy)
{
    using policy_t = std::decay_t<ExPolicy>;
    constexpr std::size_t lanes =
        hpx::execution::policy_traits<policy_t>::num_lanes;
    using vector_type = hpx::parallel::traits::vector_pack_type_t<int, lanes>;
    constexpr std::size_t pack_size =
        hpx::parallel::traits::vector_pack_size_v<vector_type>;

    std::vector<std::size_t> const test_sizes = {0, 1, 2,
        pack_size > 1 ? pack_size - 1 : 1, pack_size, pack_size + 1,
        pack_size * 2 - 1, pack_size * 2, pack_size * 2 + 1, pack_size * 3 + 5,
        pack_size * 10 + 7};

    for (std::size_t sz : test_sizes)
    {
        std::uniform_int_distribution<> dis(-50, 50);
        std::vector<int> c(sz);
        std::generate(c.begin(), c.end(), [&]() { return dis(gen); });

        std::vector<int> d(sz, 0);
        std::vector<int> expected(sz, 0);
        auto pred = [](auto const& x) { return x >= 0; };

        auto exp_end = std::copy_if(
            c.begin(), c.end(), expected.begin(), [](int x) { return x >= 0; });
        std::size_t exp_count = std::distance(expected.begin(), exp_end);

        auto res =
            copy_if_test_invoke(policy, c.begin(), c.end(), d.begin(), pred);
        HPX_TEST_EQ(static_cast<std::size_t>(res - d.begin()), exp_count);
        HPX_TEST(std::equal(d.begin(), res, expected.begin()));
    }
}

template <typename ExPolicy>
void test_copy_if_uses_simd_path(ExPolicy policy)
{
    using policy_t = std::decay_t<ExPolicy>;
    constexpr std::size_t lanes =
        hpx::execution::policy_traits<policy_t>::num_lanes;
    using vector_type = hpx::parallel::traits::vector_pack_type_t<int, lanes>;
    constexpr std::size_t pack_size =
        hpx::parallel::traits::vector_pack_size_v<vector_type>;

    if constexpr (pack_size > 1)
    {
        std::atomic<int> pack_calls(0);
        auto pred = [&pack_calls](auto const& x) {
            if constexpr (!std::is_arithmetic_v<std::decay_t<decltype(x)>>)
            {
                ++pack_calls;
            }
            return x > 0;
        };

        std::size_t sz = (std::max) (std::size_t(1000), pack_size * 100 + 3);
        std::vector<int> c(sz);
        for (std::size_t i = 0; i != sz; ++i)
            c[i] = (i % 3 == 0) ? 10 : -10;

        std::vector<int> d(sz, 0);
        std::vector<int> expected(sz, 0);

        auto exp_end = std::copy_if(
            c.begin(), c.end(), expected.begin(), [](int x) { return x > 0; });
        std::size_t exp_count = std::distance(expected.begin(), exp_end);

        auto res =
            copy_if_test_invoke(policy, c.begin(), c.end(), d.begin(), pred);
        HPX_TEST_EQ(static_cast<std::size_t>(res - d.begin()), exp_count);
        HPX_TEST(std::equal(d.begin(), res, expected.begin()));
        HPX_TEST(pack_calls > 0);

        std::atomic<int> ranges_pack_calls(0);
        auto ranges_pred = [&ranges_pack_calls](auto const& x) {
            if constexpr (!std::is_arithmetic_v<std::decay_t<decltype(x)>>)
            {
                ++ranges_pack_calls;
            }
            return x > 0;
        };

        std::vector<int> d_rng(sz, 0);
        auto res_rng =
            copy_if_ranges_test_invoke(policy, c, d_rng.begin(), ranges_pred);
        HPX_TEST_EQ(
            static_cast<std::size_t>(res_rng.out - d_rng.begin()), exp_count);
        HPX_TEST(std::equal(d_rng.begin(), res_rng.out, expected.begin()));
        HPX_TEST(ranges_pack_calls > 0);
    }
}

void test_copy_if_non_contiguous()
{
    using namespace hpx::execution;

    std::deque<int> c = {1, -2, 3, 4, -5, 6, -7, 8};
    std::vector<int> expected = {1, 3, 4, 6, 8};

    auto run_test = [&](auto&& pol) {
        std::vector<int> d(c.size(), 0);
        auto res = copy_if_test_invoke(pol, c.begin(), c.end(), d.begin(),
            [](auto const& x) { return x > 0; });
        HPX_TEST_EQ(static_cast<std::size_t>(res - d.begin()), expected.size());
        HPX_TEST(std::equal(d.begin(), res, expected.begin()));
    };

    run_test(simd);
    run_test(par_simd);
    run_test(simd(task));
    run_test(par_simd(task));
}

void test_copy_if_bool_returning_predicate()
{
    using namespace hpx::execution;

    std::vector<int> c = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    std::vector<int> expected = {2, 4, 6, 8, 10};

    auto run_test = [&](auto&& pol) {
        std::vector<int> d(c.size(), 0);
        auto res = copy_if_test_invoke(pol, c.begin(), c.end(), d.begin(),
            [](int x) -> bool { return x % 2 == 0; });
        HPX_TEST_EQ(static_cast<std::size_t>(res - d.begin()), expected.size());
        HPX_TEST(std::equal(d.begin(), res, expected.begin()));
    };

    run_test(simd);
    run_test(par_simd);
    run_test(simd(task));
    run_test(par_simd(task));
}

void test_copy_if_bool_convertible_predicate()
{
    using namespace hpx::execution;

    struct convertible_to_bool
    {
        bool val;
        constexpr explicit operator bool() const noexcept
        {
            return val;
        }
    };

    std::vector<int> c = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    std::vector<int> expected = {2, 4, 6, 8, 10};

    auto run_test = [&](auto&& pol) {
        std::vector<int> d(c.size(), 0);
        auto res = copy_if_test_invoke(pol, c.begin(), c.end(), d.begin(),
            [](int x) -> convertible_to_bool { return {x % 2 == 0}; });
        HPX_TEST_EQ(static_cast<std::size_t>(res - d.begin()), expected.size());
        HPX_TEST(std::equal(d.begin(), res, expected.begin()));
    };

    run_test(simd);
    run_test(par_simd);
    run_test(simd(task));
    run_test(par_simd(task));
}

void test_copy_if_bool_contiguous()
{
    using namespace hpx::execution;

    std::array<bool, 6> c = {{true, false, true, true, false, true}};
    std::array<bool, 4> expected = {{true, true, true, true}};

    auto run_test = [&](auto&& pol) {
        std::array<bool, 6> d{};
        auto res = copy_if_test_invoke(
            pol, c.begin(), c.end(), d.begin(), [](bool x) { return x; });
        std::size_t count = std::distance(d.begin(), res);
        HPX_TEST_EQ(count, expected.size());
        HPX_TEST(std::equal(d.begin(), res, expected.begin()));
    };

    run_test(simd);
    run_test(par_simd);
    run_test(simd(task));
    run_test(par_simd(task));
}

///////////////////////////////////////////////////////////////////////////////
struct user_payload
{
    int val;

    bool operator==(user_payload const& other) const noexcept
    {
        return val == other.val;
    }
};

void test_copy_if_user_type()
{
    using namespace hpx::execution;

    std::vector<user_payload> c = {{1}, {-2}, {3}, {4}, {-5}, {6}, {-7}, {8}};
    std::vector<user_payload> expected = {{1}, {3}, {4}, {6}, {8}};

    auto run_test = [&](auto&& pol) {
        std::vector<user_payload> d(c.size());
        auto res = copy_if_test_invoke(pol, c.begin(), c.end(), d.begin(),
            [](user_payload const& x) { return x.val > 0; });
        HPX_TEST_EQ(static_cast<std::size_t>(res - d.begin()), expected.size());
        HPX_TEST(std::equal(d.begin(), res, expected.begin()));
    };

    run_test(simd);
    run_test(par_simd);
    run_test(simd(task));
    run_test(par_simd(task));
}

template <typename ExPolicy>
void test_copy_if_projections(ExPolicy policy)
{
    using policy_t = std::decay_t<ExPolicy>;
    constexpr std::size_t lanes =
        hpx::execution::policy_traits<policy_t>::num_lanes;
    using vector_type = hpx::parallel::traits::vector_pack_type_t<int, lanes>;
    constexpr std::size_t pack_size =
        hpx::parallel::traits::vector_pack_size_v<vector_type>;

    std::size_t sz = (std::max) (std::size_t(1000), pack_size * 100 + 7);
    std::vector<int> c(sz);
    for (std::size_t i = 0; i != sz; ++i)
        c[i] = (i % 2 == 0) ? -static_cast<int>(i) : static_cast<int>(i);

    std::vector<int> expected;
    expected.reserve(sz);
    for (int x : c)
    {
        if (-x > 0)
        {
            expected.push_back(x);
        }
    }

    // Projection negates the value: proj(x) = -x.
    // pred checks -x > 0 (meaning original x < 0).
    std::atomic<int> pack_calls(0);
    auto proj = [&pack_calls](auto const& x) {
        if constexpr (!std::is_arithmetic_v<std::decay_t<decltype(x)>>)
        {
            ++pack_calls;
        }
        return -x;
    };
    auto pred = [](auto const& x) { return x > 0; };

    std::vector<int> d(sz, 0);
    auto res = hpx::ranges::copy_if(policy, c, d.begin(), pred, proj);
    auto actual = [&]() {
        if constexpr (hpx::is_async_execution_policy_v<policy_t>)
        {
            return res.get();
        }
        else
        {
            return res;
        }
    }();

    HPX_TEST(actual.in == c.end());
    HPX_TEST_EQ(
        static_cast<std::size_t>(actual.out - d.begin()), expected.size());
    HPX_TEST(std::equal(d.begin(), actual.out, expected.begin()));

    if constexpr (pack_size > 1)
    {
        HPX_TEST(pack_calls > 0);
    }
}

void test_copy_if_long_double_contiguous()
{
    using namespace hpx::execution;

    std::vector<long double> c = {1.0L, -2.0L, 3.5L, -4.2L, 5.0L, 6.1L};
    std::vector<long double> expected = {1.0L, 3.5L, 5.0L, 6.1L};

    auto run_test = [&](auto&& pol) {
        std::vector<long double> d(c.size(), 0.0L);
        auto res = copy_if_test_invoke(pol, c.begin(), c.end(), d.begin(),
            [](long double x) { return x > 0.0L; });
        HPX_TEST_EQ(static_cast<std::size_t>(res - d.begin()), expected.size());
        HPX_TEST(std::equal(d.begin(), res, expected.begin()));
    };

    run_test(simd);
    run_test(par_simd);
    run_test(simd(task));
    run_test(par_simd(task));
}

void test_copy_if_scalar_generic_pred_proj()
{
    using namespace hpx::execution;

    std::vector<int> c = {1, -2, 3, 4, -5, 6, -7, 8};
    std::vector<int> expected = {1, 3, 4, 6, 8};

    auto scalar_pred = [](auto const& x)
        requires(std::is_arithmetic_v<std::decay_t<decltype(x)>> &&
            !hpx::parallel::traits::is_vector_pack_v<std::decay_t<decltype(x)>>)
    { return x > 0; };

    auto scalar_proj = [](auto const& x)
        requires(std::is_arithmetic_v<std::decay_t<decltype(x)>> &&
            !hpx::parallel::traits::is_vector_pack_v<std::decay_t<decltype(x)>>)
    { return x; };

    auto run_test = [&](auto&& pol) {
        std::vector<int> d1(c.size(), 0);
        auto res1 = copy_if_test_invoke(
            pol, c.begin(), c.end(), d1.begin(), scalar_pred);
        HPX_TEST_EQ(
            static_cast<std::size_t>(res1 - d1.begin()), expected.size());
        HPX_TEST(std::equal(d1.begin(), res1, expected.begin()));

        std::vector<int> d2(c.size(), 0);
        auto res2 = copy_if_ranges_test_invoke(
            pol, c, d2.begin(), scalar_pred, scalar_proj);
        HPX_TEST_EQ(
            static_cast<std::size_t>(res2.out - d2.begin()), expected.size());
        HPX_TEST(std::equal(d2.begin(), res2.out, expected.begin()));
    };

    run_test(simd);
    run_test(par_simd);
    run_test(simd(task));
    run_test(par_simd(task));
}

struct explicit_bool_wrapper
{
    bool val;
    constexpr explicit operator bool() const noexcept
    {
        return val;
    }
};

void test_copy_if_explicit_bool_wrapper()
{
    using namespace hpx::execution;

    std::vector<int> c = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    std::vector<int> expected = {2, 4, 6, 8, 10};

    auto generic_pred = [](auto const& x) -> explicit_bool_wrapper {
        if constexpr (hpx::parallel::traits::is_vector_pack_v<
                          std::decay_t<decltype(x)>>)
        {
            return explicit_bool_wrapper{
                static_cast<bool>(hpx::parallel::traits::any_of(x % 2 == 0))};
        }
        else
        {
            return explicit_bool_wrapper{x % 2 == 0};
        }
    };

    auto run_test = [&](auto&& pol) {
        std::vector<int> d(c.size(), 0);
        auto res = copy_if_test_invoke(
            pol, c.begin(), c.end(), d.begin(), generic_pred);
        HPX_TEST_EQ(static_cast<std::size_t>(res - d.begin()), expected.size());
        HPX_TEST(std::equal(d.begin(), res, expected.begin()));
    };

    run_test(simd);
    run_test(par_simd);
    run_test(simd(task));
    run_test(par_simd(task));
}

struct non_const_pack_pred
{
    template <typename V>
        requires(hpx::parallel::traits::is_vector_pack_v<std::decay_t<V>>)
    auto operator()(V const& v)
    {
        return v > 0;
    }

    bool operator()(int x) const
    {
        return x > 0;
    }
};

void test_copy_if_non_const_pack_pred()
{
    using namespace hpx::execution;

    std::vector<int> c = {1, -2, 3, 4, -5, 6, -7, 8};
    std::vector<int> expected = {1, 3, 4, 6, 8};

    non_const_pack_pred const pred{};

    auto run_test = [&](auto&& pol) {
        std::vector<int> d(c.size(), 0);
        auto res =
            copy_if_test_invoke(pol, c.begin(), c.end(), d.begin(), pred);
        HPX_TEST_EQ(static_cast<std::size_t>(res - d.begin()), expected.size());
        HPX_TEST(std::equal(d.begin(), res, expected.begin()));
    };

    run_test(simd);
    run_test(par_simd);
    run_test(simd(task));
    run_test(par_simd(task));
}

void test_copy_if_bounded_stores()
{
    using namespace hpx::execution;

    for (int const density : {0, 1, 2})
    {
        std::vector<int> input(257);
        std::vector<int> expected;
        for (std::size_t i = 0; i != input.size(); ++i)
        {
            int const x = static_cast<int>(i) + 1;
            input[i] = density == 2 || (density == 1 && i % 3 == 0) ? x : -x;
            if (input[i] > 0)
            {
                expected.push_back(x);
            }
        }

        auto const pred = [](auto const& x) { return x > 0; };
        auto const test_policy = [&](auto const& policy) {
            std::vector<int> output(expected.size() + 2, -999);
            auto const first = output.begin() + 1;
            auto const end =
                hpx::copy_if(policy, input.cbegin(), input.cend(), first, pred);
            HPX_TEST(end == output.end() - 1);
            HPX_TEST(std::equal(first, end, expected.begin(), expected.end()));
            HPX_TEST_EQ(output.front(), -999);
            HPX_TEST_EQ(output.back(), -999);
        };

        test_policy(simd);
        test_policy(par_simd);

        // A projection may change the temporary pack. The output still
        // contains the original input elements.
        auto const projection = [](auto& value) {
            auto const original = value;
            if constexpr (hpx::parallel::traits::is_vector_pack_v<
                              std::decay_t<decltype(value)>>)
            {
                value = -value;
            }
            return original;
        };
        std::vector<int> output(expected.size() + 2, -999);
        auto const first = output.begin() + 1;
        auto const result = hpx::ranges::copy_if(
            simd, input.begin(), input.end(), first, pred, projection);
        HPX_TEST(result.in == input.end());
        HPX_TEST(result.out == output.end() - 1);
        HPX_TEST(
            std::equal(first, result.out, expected.begin(), expected.end()));
        HPX_TEST_EQ(output.front(), -999);
        HPX_TEST_EQ(output.back(), -999);
    }
}

void test_copy_if_automatic_dispatch()
{
    using namespace hpx::execution;
    namespace traits = hpx::parallel::traits;

    using backend = traits::policy_datapar_backend_t<decltype(seq)>;
    using pack = traits::vector_pack_type_t<int>;
    constexpr bool expect_packs =
        traits::datapar_backend_traits<backend>::has_fast_pack_operations &&
        traits::vector_pack_size_v<pack> > 1;

    std::vector<int> input(4097);
    for (std::size_t i = 0; i != input.size(); ++i)
    {
        int const value = static_cast<int>(i) + 1;
        input[i] = i % 3 == 0 ? value : -value;
    }
    std::vector<int> output(input.size());
    std::vector<int> expected(input.size());
    auto const expected_end = std::copy_if(input.begin(), input.end(),
        expected.begin(), [](int value) { return value > 0; });
    auto const bound = hpx::bind_back(std::greater<>{}, 0);

    std::atomic<unsigned> pack_calls{0};
    auto pred = [&pack_calls](auto const& x) {
        if constexpr (traits::is_vector_pack_v<std::decay_t<decltype(x)>>)
        {
            ++pack_calls;
        }
        return x > 0;
    };

    auto const test_policy = [&](auto const& policy) {
        auto const test_predicate = [&](auto const& predicate) {
            std::fill(output.begin(), output.end(), 0);
            auto const end = hpx::copy_if(
                policy, input.begin(), input.end(), output.begin(), predicate);
            HPX_TEST_EQ(end - output.begin(), expected_end - expected.begin());
            HPX_TEST(output == expected);
        };

        pack_calls = 0;
        test_predicate(pred);
        HPX_TEST_EQ(pack_calls.load(), 0u);

        test_predicate(hpx::simd_safe(pred));
        HPX_TEST_EQ(pack_calls.load() != 0, expect_packs);

        using policy_type = std::decay_t<decltype(policy)>;
        static_assert(
            hpx::parallel::detail::datapar_copy_if_auto_applies<policy_type,
                std::vector<int>::iterator, decltype(bound), hpx::identity>() ==
            expect_packs);
        static_assert(
            hpx::parallel::detail::datapar_copy_if_auto_applies<policy_type,
                std::vector<int>::iterator, decltype(std::cref(bound)),
                hpx::identity>() == expect_packs);
        test_predicate(bound);
        test_predicate(std::cref(bound));
        test_predicate([](int value) { return value > 0; });
    };

    test_policy(seq);
    test_policy(par.with(hpx::execution::experimental::static_chunk_size(127)));
}

void test_copy_if_projected_bound_comparison()
{
    using namespace hpx::execution;
    std::array<int, 129> input;
    input.fill(-1);
    auto const test_policy = [&](auto const& policy) {
        std::array<int, 130> output;
        output.fill(99);
        std::atomic<unsigned> scalar_calls{0};
        auto const result = hpx::ranges::copy_if(policy, input.begin(),
            input.end(), output.begin(), hpx::bind_back(std::less<int>{}, 0),
            [&](int x) {
                ++scalar_calls;
                return x / 2.0;
            });
        HPX_TEST(result.in == input.end());
        HPX_TEST(result.out == output.begin());
        HPX_TEST(std::all_of(output.begin(), output.end(),
            [](int value) { return value == 99; }));
        HPX_TEST_EQ(scalar_calls.load(), input.size());
    };
    test_policy(simd);
    test_policy(par_simd);
}

void test_simd_remove_copy_family()
{
    using namespace hpx::execution;
    namespace traits = hpx::parallel::traits;

    std::vector<int> input(4097, -1);
    input[1] = 1;
    input.back() = 2;

    auto const test_policy = [&](auto const& policy) {
        std::vector<int> output(4, -99);
        auto const dest = output.begin() + 1;
        auto end =
            hpx::remove_copy(policy, input.begin(), input.end(), dest, -1);
        HPX_TEST(end == dest + 2);
        HPX_TEST((output == std::vector<int>{-99, 1, 2, -99}));

        std::fill(output.begin(), output.end(), -99);
        std::atomic<unsigned> pack_calls{0};
        end = hpx::remove_copy_if(policy, input.begin(), input.end(), dest,
            hpx::simd_safe([&](auto const& x) {
                if constexpr (traits::is_vector_pack_v<
                                  std::decay_t<decltype(x)>>)
                {
                    ++pack_calls;
                }
                return x < 0;
            }));
        HPX_TEST(end == dest + 2);
        HPX_TEST((output == std::vector<int>{-99, 1, 2, -99}));
        using pack = traits::vector_pack_type_t<int>;
        if constexpr (traits::vector_pack_size_v<pack> > 1)
        {
            HPX_TEST(pack_calls.load() != 0);
        }

        std::fill(output.begin(), output.end(), -99);
        end = hpx::remove_copy_if(policy, input.begin(), input.end(), dest,
            [](auto x) { return std::to_string(x).front() == '-'; });
        HPX_TEST(end == dest + 2);
        HPX_TEST((output == std::vector<int>{-99, 1, 2, -99}));
    };

    test_policy(simd);
    test_policy(par_simd);
}

void test_filtering_fallbacks_and_chunk_boundaries()
{
    using namespace hpx::execution;
    namespace traits = hpx::parallel::traits;

    auto const parallel =
        par.with(hpx::execution::experimental::static_chunk_size(17));
    std::vector<int> input(513, -1);
    input[16] = 10;
    input[17] = 20;
    input[33] = 30;
    input[34] = 40;
    input.back() = 50;

    auto const test_policy = [&](auto const& policy) {
        std::array<long long, 7> output{};
        auto dest = output.begin() + 1;
        std::atomic<unsigned> pack_calls{0};
        auto const reject = hpx::simd_safe([&](auto const& x) {
            if constexpr (traits::is_vector_pack_v<std::decay_t<decltype(x)>>)
            {
                ++pack_calls;
            }
            return x < 0;
        });
        auto end = hpx::remove_copy_if(
            policy, input.begin(), input.end(), dest, reject);
        std::array<long long, 7> const expected{{0, 10, 20, 30, 40, 50, 0}};
        HPX_TEST(end == output.end() - 1);
        HPX_TEST(output == expected);

        using backend = traits::policy_datapar_backend_t<decltype(policy)>;
        using pack = traits::vector_pack_type_t<int>;
        constexpr bool expect_packs =
            traits::datapar_backend_traits<backend>::has_fast_pack_operations &&
            traits::vector_pack_size_v<pack> >= 4;
        HPX_TEST_EQ(pack_calls.load() != 0, expect_packs);

        output.fill(0);
        end = hpx::remove_copy(policy, input.begin(), input.end(), dest, -1LL);
        HPX_TEST(end == output.end() - 1);
        HPX_TEST(output == expected);

        std::deque<int> deque(input.begin(), input.end());
        output.fill(0);
        pack_calls = 0;
        end = hpx::remove_copy_if(
            policy, deque.begin(), deque.end(), dest, reject);
        HPX_TEST(end == output.end() - 1);
        HPX_TEST(output == expected);
        HPX_TEST_EQ(pack_calls.load(), 0u);

        std::vector<int> scratch(input.size());
        try
        {
            hpx::copy_if(policy, input.begin(), input.end(), scratch.begin(),
                [](int) -> bool { throw std::runtime_error("filter"); });
            HPX_TEST(false);
        }
        catch (hpx::exception_list const& errors)
        {
            HPX_TEST(errors.size() != 0);
        }
    };
    test_policy(seq);
    test_policy(parallel);

    std::array<int, 3> const source{{7, 1, 1}};
    std::array<int, 3> destination{{1, 0, 0}};
    auto const end = hpx::remove_copy(seq, source.begin(), source.end(),
        destination.begin(), destination.front());
    HPX_TEST(end == destination.begin() + 1);
    HPX_TEST_EQ(destination.front(), 7);
    HPX_TEST_EQ(destination[1], 0);
    HPX_TEST_EQ(destination[2], 0);
}

void test_remove_copy_two_lane_and_projected_comparison()
{
    using namespace hpx::execution;
    namespace traits = hpx::parallel::traits;

    std::array<std::int64_t, 129> input;
    input.fill(-1);
    auto const test_policy = [&](auto const& policy, bool expect_packs) {
        std::array<std::int64_t, 130> output;
        output.fill(99);
        std::atomic<unsigned> pack_calls{0};
        auto const pred = hpx::simd_safe([&](auto const& value) {
            if constexpr (traits::is_vector_pack_v<
                              std::decay_t<decltype(value)>>)
            {
                ++pack_calls;
            }
            return value < 0;
        });
        auto const end = hpx::remove_copy_if(
            policy, input.begin(), input.end(), output.begin(), pred);
        HPX_TEST(end == output.begin());
        HPX_TEST_EQ(output.front(), 99);
        HPX_TEST_EQ(pack_calls.load() != 0, expect_packs);
    };

    using pack = traits::vector_pack_type_t<std::int64_t>;
    if constexpr (traits::vector_pack_size_v<pack> == 2)
    {
        test_policy(seq, false);
        test_policy(
            par.with(hpx::execution::experimental::static_chunk_size(17)),
            false);
        test_policy(simd, false);
        test_policy(
            par_simd.with(hpx::execution::experimental::static_chunk_size(17)),
            false);
    }

    auto const test_projection = [&](auto const& policy) {
        std::array<std::int64_t, 130> output;
        output.fill(99);
        auto const result =
            hpx::ranges::remove_copy_if(policy, input.begin(), input.end(),
                output.begin(), hpx::bind_back(std::less<std::int64_t>{}, 0),
                [](std::int64_t value) {
                    return static_cast<double>(value) / 2.0;
                });
        HPX_TEST(result.in == input.end());
        HPX_TEST(result.out == output.end() - 1);
        HPX_TEST(std::equal(input.begin(), input.end(), output.begin()));
        HPX_TEST_EQ(output.back(), 99);
    };
    test_projection(simd);
    test_projection(par_simd);
}

void test_remove_copy_if_pack_projection()
{
    using namespace hpx::execution;
    std::array<int, 129> input;
    input.fill(-1);

    auto const test_policy = [&](auto const& policy) {
        std::array<int, 130> output;
        output.fill(99);
        auto const result = hpx::ranges::remove_copy_if(policy, input.begin(),
            input.end(), output.begin(), hpx::bind_back(std::less<int>{}, 0),
            [](auto const& x) { return -x; });
        HPX_TEST(result.in == input.end());
        HPX_TEST(result.out == output.end() - 1);
        HPX_TEST(std::equal(input.begin(), input.end(), output.begin()));
        HPX_TEST_EQ(output.back(), 99);
    };
    test_policy(simd);
    test_policy(par_simd);
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    gen.seed(seed);

    using namespace hpx::execution;

    copy_if_test();

    test_copy_if_contiguous(simd);
    test_copy_if_contiguous(par_simd);
    test_copy_if_contiguous(simd(task));
    test_copy_if_contiguous(par_simd(task));

    test_copy_if_boundaries(simd);
    test_copy_if_boundaries(par_simd);
    test_copy_if_boundaries(simd(task));
    test_copy_if_boundaries(par_simd(task));

    test_copy_if_uses_simd_path(simd);
    test_copy_if_uses_simd_path(par_simd);
    test_copy_if_uses_simd_path(simd(task));
    test_copy_if_uses_simd_path(par_simd(task));

    test_copy_if_bounded_stores();
    test_copy_if_automatic_dispatch();
    test_copy_if_projected_bound_comparison();
    test_simd_remove_copy_family();
    test_filtering_fallbacks_and_chunk_boundaries();
    test_remove_copy_two_lane_and_projected_comparison();
    test_remove_copy_if_pack_projection();
    test_copy_if_non_contiguous();
    test_copy_if_bool_returning_predicate();
    test_copy_if_bool_convertible_predicate();
    test_copy_if_bool_contiguous();
    test_copy_if_long_double_contiguous();
    test_copy_if_scalar_generic_pred_proj();
    test_copy_if_explicit_bool_wrapper();
    test_copy_if_user_type();
    test_copy_if_non_const_pack_pred();

    test_copy_if_projections(simd);
    test_copy_if_projections(par_simd);
    test_copy_if_projections(simd(task));
    test_copy_if_projections(par_simd(task));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    desc_commandline.add_options()("seed,s", value<unsigned int>(),
        "the random number generator seed to use for this run");

    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
