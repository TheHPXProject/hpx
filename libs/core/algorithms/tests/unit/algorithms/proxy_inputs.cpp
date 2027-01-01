//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Algorithms must not change the ranges they only read, also if the references
// of the iterators are proxies: a variable initialized from such a reference
// refers to the element, assigning to it changes the range.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iostream>
#include <iterator>
#include <numeric>
#include <random>
#include <string>
#include <tuple>
#include <vector>

namespace ex = hpx::execution::experimental;

constexpr std::size_t size = 10007;

unsigned int seed = std::random_device{}();

std::vector<int> random_values(int const range, unsigned int const offset)
{
    std::mt19937 gen(seed + offset);
    std::uniform_int_distribution<> dist(0, range - 1);
    std::vector<int> result(size);
    std::generate(result.begin(), result.end(), [&] { return dist(gen); });
    return result;
}

///////////////////////////////////////////////////////////////////////////////
// The outputs are vectors of char, which the algorithms write in parallel.
template <typename Policy>
void test_bool(Policy const& policy)
{
    std::vector<int> const values = random_values(2, 1);
    std::vector<bool> a(values.begin(), values.end());
    std::vector<bool> const a_before = a;
    std::vector<char> const a_chars(a.begin(), a.end());

    auto const test_unique_copy = [&](auto&&... args) {
        std::vector<char> out(size);
        std::vector<char> expected(size);
        auto const end =
            hpx::unique_copy(policy, a.begin(), a.end(), out.begin(), args...);
        auto const expected_end = std::unique_copy(
            a_chars.begin(), a_chars.end(), expected.begin(), args...);
        HPX_TEST_EQ(end - out.begin(), expected_end - expected.begin());
        HPX_TEST(out == expected);
        HPX_TEST(a == a_before);
    };
    test_unique_copy();
    test_unique_copy([](bool x, bool y) { return x == y; });

    // a projection that returns the proxy
    {
        std::vector<char> out(size);
        std::vector<char> expected(size);
        hpx::ranges::unique_copy(
            policy, a.begin(), a.end(), out.begin(),
            [](bool x, bool y) { return x == y; }, [](auto x) { return x; });
        std::unique_copy(a_chars.begin(), a_chars.end(), expected.begin());
        HPX_TEST(out == expected);
        HPX_TEST(a == a_before);
    }

    // inclusive_scan without an initial value
    {
        std::vector<char> out(size);
        std::vector<char> expected(size);
        std::bit_xor<> const op;
        hpx::inclusive_scan(policy, a.begin(), a.end(), out.begin(), op);
        std::inclusive_scan(
            a_chars.begin(), a_chars.end(), expected.begin(), op);
        HPX_TEST(out == expected);
        HPX_TEST(a == a_before);

        std::fill(out.begin(), out.end(), char(0));
        hpx::inclusive_scan(a.begin(), a.end(), out.begin(), op);
        HPX_TEST(out == expected);
        HPX_TEST(a == a_before);
    }

    // the set operations, with the step from false to true at any place
    for (std::size_t const step :
        {std::size_t(0), std::size_t(1), size / 3, size / 2, size - 1, size})
    {
        std::vector<bool> s(size);
        std::fill(s.begin() + static_cast<std::ptrdiff_t>(step), s.end(), true);
        std::vector<bool> t(size);
        std::fill(t.begin() + size / 2, t.end(), true);
        std::vector<bool> const s_before = s;
        std::vector<bool> const t_before = t;

        auto const test_set_operation = [&](auto&& parallel,
                                            auto&& sequential) {
            std::vector<char> out(2 * size);
            std::vector<char> expected(2 * size);
            auto const end = parallel(out.begin());
            auto const expected_end = sequential(expected.begin());
            HPX_TEST_EQ(end - out.begin(), expected_end - expected.begin());
            HPX_TEST(out == expected);
            HPX_TEST(s == s_before);
            HPX_TEST(t == t_before);
        };
        test_set_operation(
            [&](auto out) {
                return hpx::set_union(
                    policy, s.begin(), s.end(), t.begin(), t.end(), out);
            },
            [&](auto out) {
                return std::set_union(
                    s.begin(), s.end(), t.begin(), t.end(), out);
            });
        test_set_operation(
            [&](auto out) {
                return hpx::set_intersection(
                    policy, s.begin(), s.end(), t.begin(), t.end(), out);
            },
            [&](auto out) {
                return std::set_intersection(
                    s.begin(), s.end(), t.begin(), t.end(), out);
            });
        test_set_operation(
            [&](auto out) {
                return hpx::set_difference(
                    policy, s.begin(), s.end(), t.begin(), t.end(), out);
            },
            [&](auto out) {
                return std::set_difference(
                    s.begin(), s.end(), t.begin(), t.end(), out);
            });
        test_set_operation(
            [&](auto out) {
                return hpx::set_symmetric_difference(
                    policy, s.begin(), s.end(), t.begin(), t.end(), out);
            },
            [&](auto out) {
                return std::set_symmetric_difference(
                    s.begin(), s.end(), t.begin(), t.end(), out);
            });
    }
}

///////////////////////////////////////////////////////////////////////////////
template <typename Policy>
void test_zip(Policy const& policy)
{
    std::vector<int> keys = random_values(3, 2);
    std::vector<int> positions(size);
    std::iota(positions.begin(), positions.end(), 0);
    std::vector<int> const keys_before = keys;
    std::vector<int> const positions_before = positions;

    using value = hpx::tuple<int, int>;
    auto const first = hpx::util::zip_iterator(keys.begin(), positions.begin());
    std::vector<value> const values(first, first + size);

    auto const same_key = [](auto const& x, auto const& y) {
        return hpx::get<0>(x) == hpx::get<0>(y);
    };
    {
        std::vector<value> out(size);
        std::vector<value> expected(size);
        auto const end = hpx::unique_copy(
            policy, first, first + size, out.begin(), same_key);
        auto const expected_end = std::unique_copy(
            values.begin(), values.end(), expected.begin(), same_key);
        HPX_TEST_EQ(end - out.begin(), expected_end - expected.begin());
        HPX_TEST(out == expected);
        HPX_TEST(keys == keys_before);
        HPX_TEST(positions == positions_before);
    }
    {
        auto const add = [](auto const& x, auto const& y) {
            return value(hpx::get<0>(x) + hpx::get<0>(y), hpx::get<1>(y));
        };
        std::vector<value> out(size);
        std::vector<value> expected(size);
        hpx::inclusive_scan(policy, first, first + size, out.begin(), add);
        std::inclusive_scan(
            values.begin(), values.end(), expected.begin(), add);
        HPX_TEST(out == expected);
        HPX_TEST(keys == keys_before);
        HPX_TEST(positions == positions_before);
    }
}

///////////////////////////////////////////////////////////////////////////////
// Projections to values that aren't trivially copyable, and to references: the
// parallel unique_copy keeps these in different ways.
struct item
{
    std::string name;
    int number = 0;

    friend bool operator==(item const&, item const&) = default;
};

template <typename Policy>
void test_projections(Policy const& policy)
{
    std::vector<int> const values = random_values(3, 3);
    std::vector<item> items(size);
    std::transform(values.begin(), values.end(), items.begin(), [](int v) {
        // (longer than the small string buffer)
        return item{std::to_string(v) + " is the name of an item in a test", v};
    });
    std::vector<item> const before = items;

    auto const test = [&](auto pred, auto proj) {
        std::vector<item> out(size);
        std::vector<item> expected(size);
        auto const result = hpx::ranges::unique_copy(
            policy, items.begin(), items.end(), out.begin(), pred, proj);
        auto const expected_end = std::unique_copy(before.begin(), before.end(),
            expected.begin(),
            [](item const& x, item const& y) { return x.number == y.number; });
        HPX_TEST_EQ(result.out - out.begin(), expected_end - expected.begin());
        HPX_TEST(out == expected);
        HPX_TEST(items == before);
    };
    auto const equal = [](auto const& x, auto const& y) { return x == y; };

    test(std::equal_to<>(), &item::name);
    test(equal, &item::name);
    test(equal, &item::number);
    test(equal, hpx::identity{});
    test(equal, [](item const& i) { return i.name; });
    test(equal, [](item const& i) { return i.number; });
    // a tuple of references is a proxy as well
    test(equal, [](item& i) { return std::tie(i.name, i.number); });
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();
    std::cout << "using seed: " << seed << std::endl;

    auto const test_all = [](auto const& policy) {
        test_bool(policy);
        test_zip(policy);
        test_projections(policy);
    };
    using namespace hpx::execution;
    test_all(seq);
    test_all(par);
    test_all(par.with(ex::static_chunk_size(37)));
    test_all(par.on(parallel_executor()));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    desc_commandline.add_options()("seed,s", value<unsigned int>(),
        "the random number generator seed to use for this run");

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = {"hpx.os_threads=all"};
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
