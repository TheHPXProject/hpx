//  Copyright (c) 2027 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <random>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

unsigned int seed = std::random_device{}();
std::mt19937 gen(seed);

// associative, but not commutative
struct append
{
    std::string operator()(std::string const& lhs, std::string const& rhs) const
    {
        return lhs + rhs;
    }
};

template <typename T>
T make_value()
{
    return static_cast<T>(gen() % 10);
}

template <>
std::string make_value<std::string>()
{
    return std::string(1, static_cast<char>('a' + gen() % 26));
}

// groups of up to max_group equal keys
template <typename Key>
std::vector<Key> make_keys(std::size_t const n, std::size_t const max_group)
{
    std::vector<Key> keys;
    keys.reserve(n);
    for (int key = 0; keys.size() != n; ++key)
    {
        keys.insert(keys.end(),
            (std::min) (n - keys.size(), 1 + gen() % max_group),
            static_cast<Key>(key % 100));
    }
    return keys;
}

template <typename Key, typename T, typename Op>
std::vector<T> expected(std::vector<Key> const& keys,
    std::vector<T> const& values, T const* init, Op op)
{
    std::vector<T> result;
    T sum{};
    for (std::size_t i = 0; i != keys.size(); ++i)
    {
        bool const starts = i == 0 || keys[i] != keys[i - 1];
        if (init != nullptr)
        {
            if (starts)
                sum = *init;
            result.push_back(sum);
            sum = T(op(sum, values[i]));
        }
        else
        {
            sum = starts ? values[i] : T(op(sum, values[i]));
            result.push_back(sum);
        }
    }
    return result;
}

template <typename Key, typename T, typename Op, typename ExPolicy>
void test_scan_by_key(ExPolicy const& policy, std::size_t const n,
    std::size_t const max_group, T const& init, Op op)
{
    namespace ex = hpx::experimental;
    auto const get = [](auto&& result) {
        if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
            return result.get();
        else
            return result;
    };

    auto const keys = make_keys<Key>(n, max_group);
    std::vector<T> values(n);
    std::ranges::generate(values, make_value<T>);
    auto const inclusive = expected<Key, T>(keys, values, nullptr, op);
    auto const exclusive = expected<Key, T>(keys, values, &init, op);

    std::vector<T> dest(n);
    HPX_TEST(get(ex::inclusive_scan_by_key(policy, keys.begin(), keys.end(),
                 values.begin(), dest.begin(), std::equal_to<>(), op)) ==
        dest.end());
    HPX_TEST(dest == inclusive);

    dest.assign(n, T{});
    HPX_TEST(get(ex::exclusive_scan_by_key(policy, keys.begin(), keys.end(),
                 values.begin(), dest.begin(), init, std::equal_to<>(), op)) ==
        dest.end());
    HPX_TEST(dest == exclusive);

    // in place, over the values
    dest = values;
    get(ex::inclusive_scan_by_key(policy, keys.begin(), keys.end(),
        dest.begin(), dest.begin(), std::equal_to<>(), op));
    HPX_TEST(dest == inclusive);
    dest = values;
    get(ex::exclusive_scan_by_key(policy, keys.begin(), keys.end(),
        dest.begin(), dest.begin(), init, std::equal_to<>(), op));
    HPX_TEST(dest == exclusive);

    // in place, over the keys
    if constexpr (std::is_same_v<Key, T>)
    {
        dest = keys;
        get(ex::inclusive_scan_by_key(policy, dest.begin(), dest.end(),
            values.begin(), dest.begin(), std::equal_to<>(), op));
        HPX_TEST(dest == inclusive);
        dest = keys;
        get(ex::exclusive_scan_by_key(policy, dest.begin(), dest.end(),
            values.begin(), dest.begin(), init, std::equal_to<>(), op));
        HPX_TEST(dest == exclusive);
    }
}

// the example of Thrust's documentation, with each set of arguments
template <typename... ExPolicy>
void test_arguments(ExPolicy const&... policy)
{
    namespace ex = hpx::experimental;

    std::vector<int> const keys = {0, 0, 0, 1, 1, 2, 3, 3, 3, 3};
    std::vector<int> const ones(keys.size(), 1);
    auto const k = keys.begin();
    auto const e = keys.end();
    auto const v = ones.begin();
    std::equal_to<> const comp;
    std::plus<> const op;

    std::vector<int> const inclusive = {1, 2, 3, 1, 2, 1, 1, 2, 3, 4};
    std::vector<int> const exclusive = {0, 1, 2, 0, 1, 0, 0, 1, 2, 3};
    std::vector<int> const exclusive5 = {5, 6, 7, 5, 6, 5, 5, 6, 7, 8};

    std::vector<int> dest(keys.size());
    auto const d = dest.begin();
    auto const test = [&](auto const result, std::vector<int> const& expect) {
        HPX_TEST(result == dest.end());
        HPX_TEST(dest == expect);
        std::ranges::fill(dest, -1);
    };

    test(ex::inclusive_scan_by_key(policy..., k, e, v, d), inclusive);
    test(ex::inclusive_scan_by_key(policy..., k, e, v, d, comp), inclusive);
    test(ex::inclusive_scan_by_key(policy..., k, e, v, d, comp, op), inclusive);
    test(ex::exclusive_scan_by_key(policy..., k, e, v, d), exclusive);
    test(ex::exclusive_scan_by_key(policy..., k, e, v, d, 5), exclusive5);
    test(ex::exclusive_scan_by_key(policy..., k, e, v, d, 5, comp), exclusive5);
    test(ex::exclusive_scan_by_key(policy..., k, e, v, d, 5, comp, op),
        exclusive5);
}

// op is only called for the values of one group, and an exclusive scan doesn't
// need the last value of a group
template <typename ExPolicy>
void test_calls(ExPolicy const& policy, std::size_t const max_group)
{
    namespace ex = hpx::experimental;

    constexpr std::size_t n = 10007;
    constexpr int init = 0;
    constexpr int last_value = 1000000;

    // each value is the number of its group, starting from 1
    std::vector<int> keys;
    while (keys.size() != n)
    {
        keys.insert(keys.end(),
            (std::min) (n - keys.size(), 1 + gen() % max_group),
            keys.empty() ? 1 : keys.back() + 1);
    }

    std::atomic<std::size_t> wrong_calls(0);
    auto const op = [&](int const lhs, int const rhs) {
        if ((lhs != init && lhs != rhs) || rhs == last_value)
            ++wrong_calls;
        return rhs;
    };

    std::vector<int> dest(n);
    ex::inclusive_scan_by_key(policy, keys.begin(), keys.end(), keys.begin(),
        dest.begin(), std::equal_to<>(), op);
    HPX_TEST_EQ(wrong_calls.load(), static_cast<std::size_t>(0));
    HPX_TEST(dest == keys);

    std::vector<int> values = keys;
    std::vector<int> expect = keys;
    for (std::size_t i = 0; i != n; ++i)
    {
        if (i == 0 || keys[i - 1] != keys[i])
            expect[i] = init;
        if (i + 1 == n || keys[i] != keys[i + 1])
            values[i] = last_value;
    }
    ex::exclusive_scan_by_key(policy, keys.begin(), keys.end(), values.begin(),
        dest.begin(), init, std::equal_to<>(), op);
    HPX_TEST_EQ(wrong_calls.load(), static_cast<std::size_t>(0));
    HPX_TEST(dest == expect);
}

// the elements of a std::vector<bool> share memory
template <typename ExPolicy>
void test_vector_bool(ExPolicy const& policy)
{
    namespace ex = hpx::experimental;

    constexpr std::size_t n = 100003;
    auto const keys = make_keys<int>(n, 3);
    std::vector<int> values(n);
    std::ranges::generate(values, [] { return static_cast<int>(gen() % 2); });

    auto const as_bools = [](std::vector<int> const& v) {
        return std::vector<bool>(v.begin(), v.end());
    };
    int const init = 0;
    std::plus<> const op;
    auto const inclusive =
        as_bools(expected<int, int>(keys, values, nullptr, op));
    auto const exclusive =
        as_bools(expected<int, int>(keys, values, &init, op));

    for (int i = 0; i != 10; ++i)
    {
        std::vector<bool> dest(n);
        ex::inclusive_scan_by_key(
            policy, keys.begin(), keys.end(), values.begin(), dest.begin());
        HPX_TEST(dest == inclusive);

        dest.assign(n, false);
        ex::exclusive_scan_by_key(policy, keys.begin(), keys.end(),
            values.begin(), dest.begin(), init);
        HPX_TEST(dest == exclusive);
    }
}

template <typename ExPolicy>
void test_policy(ExPolicy const& policy)
{
    for (std::size_t const n : {0, 1, 2, 3, 100, 1000, 10007, 200000})
    {
        for (std::size_t const max_group : {1, 2, 8, 5000, 1000000})
        {
            test_scan_by_key<int>(policy, n, max_group, 3, std::plus<>());
            test_scan_by_key<std::int8_t>(
                policy, n, max_group, 2.0, std::plus<>());
            // the results of long groups would take too much memory
            if (n * (std::min) (n, max_group) <= 10000000)
            {
                test_scan_by_key<std::int64_t>(
                    policy, n, max_group, std::string("-"), append());
            }
        }
    }
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
    {
        seed = vm["seed"].as<unsigned int>();
        gen.seed(seed);
    }
    std::cout << "using seed: " << seed << std::endl;

    using namespace hpx::execution;
    test_arguments();
    test_arguments(seq);
    test_arguments(par);

    test_policy(seq);
    test_policy(par);
    test_policy(par_unseq);
    test_policy(par.on(parallel_executor()));
    test_policy(par(task));
    // many small chunks
    auto const small_chunks =
        par.with(hpx::execution::experimental::static_chunk_size(7));
    test_policy(small_chunks);

    for (std::size_t const max_group : {1, 3, 1000})
    {
        test_calls(seq, max_group);
        test_calls(par, max_group);
        test_calls(small_chunks, max_group);
    }
    test_vector_bool(par);
    test_vector_bool(small_chunks);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    hpx::program_options::options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    desc_commandline.add_options()("seed,s",
        hpx::program_options::value<unsigned int>(),
        "the random number generator seed to use for this run");

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
