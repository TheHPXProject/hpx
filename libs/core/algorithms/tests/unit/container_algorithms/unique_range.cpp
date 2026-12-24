//  Copyright (c) 2017-2018 Taeguk Kwon
//  Copyright (c) 2021 Akhil J Nair
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/iterator_support/tests/iter_sent.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>
#include <numeric>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "test_utils.hpp"

////////////////////////////////////////////////////////////////////////////
struct user_defined_type
{
    user_defined_type() = default;
    user_defined_type(int rand_no)
      : val(rand_no)
      , name(name_list[std::rand() % name_list.size()])
    {
    }

    bool operator==(user_defined_type const& t) const
    {
        return this->name == t.name && this->val == t.val;
    }

    bool operator!=(user_defined_type const& t) const
    {
        return this->name != t.name || this->val != t.val;
    }

    static std::vector<std::string> const name_list;

    int val;
    std::string name;
};

std::vector<std::string> const user_defined_type::name_list{
    "ABB", "ABC", "ACB", "BASE", "CAA", "CAAA", "CAAB"};

struct random_fill
{
    random_fill(int rand_base, int range)
      : gen(std::rand())
      , base(static_cast<unsigned int>(rand_base))
      , dist(-(range / 2), range / 2)
    {
    }

    int operator()()
    {
        // add a random offset to rand_base modulo 2^32: rand_base +/- the
        // range may not fit into an int, which would make the range of the
        // distribution invalid
        return static_cast<int>(base + static_cast<unsigned int>(dist(gen)));
    }

    std::mt19937 gen;
    unsigned int base = 0;
    std::uniform_int_distribution<> dist;
};

////////////////////////////////////////////////////////////////////////////
void test_unique_sent()
{
    std::size_t const size = 10007;
    std::vector<std::size_t> c(size), d;
    std::generate(std::begin(c), std::end(c),
        []() -> std::size_t { return std::rand() % 10; });
    d = c;

    auto end_len = std::rand() % 10006 + 1;
    c[end_len] = 10;

    auto result = hpx::ranges::unique(std::begin(c), sentinel<std::size_t>{10});
    auto solution = std::unique(std::begin(d), std::begin(d) + end_len);

    bool equality =
        test::equal(std::begin(c), result.begin(), std::begin(d), solution);

    HPX_TEST(equality);
}

template <typename ExPolicy>
void test_unique_sent(ExPolicy policy)
{
    std::size_t const size = 10007;
    std::vector<std::size_t> c(size), d;
    std::generate(std::begin(c), std::end(c),
        []() -> std::size_t { return std::rand() % 10; });
    d = c;

    auto end_len = std::rand() % 10006 + 1;
    c[end_len] = 10;

    auto result =
        hpx::ranges::unique(policy, std::begin(c), sentinel<std::size_t>{10});
    auto solution = std::unique(std::begin(d), std::begin(d) + end_len);

    bool equality =
        test::equal(std::begin(c), result.begin(), std::begin(d), solution);

    HPX_TEST(equality);
}

////////////////////////////////////////////////////////////////////////////
template <typename DataType>
void test_unique(DataType)
{
    std::size_t const size = 10007;
    std::vector<DataType> c(size), d;
    std::generate(std::begin(c), std::end(c), random_fill(0, 6));
    d = c;

    auto result = hpx::ranges::unique(c);
    auto solution = std::unique(std::begin(d), std::end(d));

    bool equality =
        test::equal(std::begin(c), result.begin(), std::begin(d), solution);

    HPX_TEST(equality);
}

template <typename ExPolicy, typename DataType>
void test_unique(ExPolicy policy, DataType)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    std::size_t const size = 10007;
    std::vector<DataType> c(size), d;
    std::generate(std::begin(c), std::end(c), random_fill(0, 6));
    d = c;

    auto result = hpx::ranges::unique(policy, c);
    auto solution = std::unique(std::begin(d), std::end(d));

    bool equality =
        test::equal(std::begin(c), result.begin(), std::begin(d), solution);

    HPX_TEST(equality);
}

template <typename ExPolicy, typename DataType>
void test_unique_async(ExPolicy policy, DataType)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    std::size_t const size = 10007;
    std::vector<DataType> c(size), d;
    std::generate(std::begin(c), std::end(c), random_fill(0, 6));
    d = c;

    auto f = hpx::ranges::unique(policy, c);
    auto result = f.get();
    auto solution = std::unique(std::begin(d), std::end(d));

    bool equality =
        test::equal(std::begin(c), result.begin(), std::begin(d), solution);

    HPX_TEST(equality);
}

template <typename DataType, typename Pred, typename Proj>
void test_unique_proj(DataType, Pred pred, Proj proj)
{
    std::size_t const size = 10007;
    std::vector<DataType> c(size), d;
    std::generate(std::begin(c), std::end(c), random_fill(0, 6));
    d = c;

    auto result = hpx::ranges::unique(c, pred, proj);
    auto solution = std::unique(
        std::begin(d), std::end(d), [pred, proj](auto const& a, auto const& b) {
            return pred(proj(a), proj(b));
        });

    bool equality =
        test::equal(std::begin(c), result.begin(), std::begin(d), solution);

    HPX_TEST(equality);
}

template <typename ExPolicy, typename DataType, typename Pred, typename Proj>
void test_unique_proj(ExPolicy policy, DataType, Pred pred, Proj proj)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    std::size_t const size = 10007;
    std::vector<DataType> c(size), d;
    std::generate(std::begin(c), std::end(c), random_fill(0, 6));
    d = c;

    auto result = hpx::ranges::unique(policy, c, pred, proj);
    auto solution = std::unique(
        std::begin(d), std::end(d), [pred, proj](auto const& a, auto const& b) {
            return pred(proj(a), proj(b));
        });

    bool equality =
        test::equal(std::begin(c), result.begin(), std::begin(d), solution);

    HPX_TEST(equality);
}

template <typename ExPolicy, typename DataType, typename Pred, typename Proj>
void test_unique_proj_async(ExPolicy policy, DataType, Pred pred, Proj proj)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    std::size_t const size = 10007;
    std::vector<DataType> c(size), d;
    std::generate(std::begin(c), std::end(c), random_fill(0, 6));
    d = c;

    auto f = hpx::ranges::unique(policy, c, pred, proj);
    auto result = f.get();
    auto solution = std::unique(
        std::begin(d), std::end(d), [pred, proj](auto const& a, auto const& b) {
            return pred(proj(a), proj(b));
        });

    bool equality =
        test::equal(std::begin(c), result.begin(), std::begin(d), solution);

    HPX_TEST(equality);
}

template <typename DataType>
void test_unique_sentinel(DataType)
{
    using test_vector = test::test_sentinel_container<std::vector<DataType>,
        std::forward_iterator_tag>;

    std::size_t const size = 10007;
    test_vector c(size);
    std::vector<DataType> d;
    std::generate(std::begin(c.base()), std::end(c.base()), random_fill(0, 6));
    d = c.base();

    auto result = hpx::ranges::unique(c);
    auto solution = std::unique(std::begin(d), std::end(d));

    bool equality =
        test::equal(std::begin(c), result.begin(), std::begin(d), solution);

    HPX_TEST(equality);
}

template <typename ExPolicy, typename DataType>
void test_unique_sentinel(ExPolicy policy, DataType)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    using test_vector = test::test_sentinel_container<std::vector<DataType>,
        std::forward_iterator_tag>;

    std::size_t const size = 10007;
    test_vector c(size);
    std::vector<DataType> d;
    std::generate(std::begin(c.base()), std::end(c.base()), random_fill(0, 6));
    d = c.base();

    auto result = hpx::ranges::unique(policy, c);
    auto solution = std::unique(std::begin(d), std::end(d));

    bool equality =
        test::equal(std::begin(c), result.begin(), std::begin(d), solution);

    HPX_TEST(equality);
}

template <typename DataType>
void test_unique()
{
    using namespace hpx::execution;

    test_unique_sent();
    test_unique_sent(seq);
    test_unique_sent(par);
    test_unique_sent(par_unseq);

    test_unique(DataType());
    test_unique(seq, DataType());
    test_unique(par, DataType());
    test_unique(par_unseq, DataType());

    test_unique_sentinel(DataType());
    test_unique_sentinel(seq, DataType());
    test_unique_sentinel(par, DataType());
    test_unique_sentinel(par_unseq, DataType());

    test_unique_async(seq(task), DataType());
    test_unique_async(par(task), DataType());

    test_unique_proj(
        DataType(), [](auto const& a, auto const& b) -> bool { return a == b; },
        [](auto const& val) { return val; });
    test_unique_proj(
        seq, DataType(),
        [](auto const& a, auto const& b) -> bool { return a == b; },
        [](auto const& val) { return val; });
    test_unique_proj(
        par, DataType(),
        [](auto const& a, auto const& b) -> bool { return a == b; },
        [](auto const& val) { return val; });
    test_unique_proj(
        par_unseq, DataType(),
        [](auto const& a, auto const& b) -> bool { return a == b; },
        [](auto const& val) { return val; });

    test_unique_proj_async(
        seq(task), DataType(),
        [](auto const& a, auto const& b) -> bool { return a == b; },
        [](auto const& val) { return val; });
    test_unique_proj_async(
        par(task), DataType(),
        [](auto const& a, auto const& b) -> bool { return a == b; },
        [](auto const& val) { return val; });
}

void test_unique()
{
    test_unique<int>();
    test_unique<user_defined_type>();
}

void test_unique_const_value_projection()
{
    struct key
    {
        int value;
    };

    struct equal
    {
        bool operator()(key const& lhs, key const& rhs) const
        {
            return lhs.value == rhs.value;
        }

        bool operator()(key const&, key&) const = delete;
    };

    int values[] = {1, 1, 2, 2, 3};
    int const expected[] = {1, 2, 3};
    int output[5] = {};
    std::size_t calls = 0;
    auto project = [&calls](int value) -> key const {
        ++calls;
        return key{value};
    };

    auto copied =
        hpx::ranges::unique_copy(values, values + 5, output, equal{}, project);
    HPX_TEST(copied.in == values + 5);
    HPX_TEST(copied.out == output + 3);
    HPX_TEST(std::equal(output, copied.out, expected, expected + 3));
    HPX_TEST_LTE(calls, std::size_t(5));

    calls = 0;
    auto tail = hpx::ranges::unique(values, values + 5, equal{}, project);
    HPX_TEST(tail.begin() == values + 3);
    HPX_TEST(std::equal(values, tail.begin(), expected, expected + 3));
    HPX_TEST_LTE(calls, std::size_t(5));
}

void test_unique_uncached_projections()
{
    int values[] = {1, 1, 2};
    auto equal = [](std::unique_ptr<int> const& lhs, std::unique_ptr<int> rhs) {
        return *lhs == *rhs;
    };
    auto project = [](int value) { return std::make_unique<int>(value); };
    int output[3] = {};
    auto copied =
        hpx::ranges::unique_copy(values, values + 3, output, equal, project);
    HPX_TEST(copied.out == output + 2);
    HPX_TEST_EQ(output[1], 2);
    auto tail = hpx::ranges::unique(values, values + 3, equal, project);
    HPX_TEST(tail.begin() == values + 2);
    HPX_TEST_EQ(values[1], 2);

    auto same = [](auto const&, auto const&) { return true; };
    auto check_tag = [&](auto tag) {
        auto result = hpx::ranges::unique(
            values, values + 3, same, [tag](int) { return tag; });
        HPX_TEST(result.begin() == values + 1);
    };
    check_tag(std::nullopt);
    check_tag(std::in_place);
}

void test_unique_projection_count()
{
    auto check_case = [](std::vector<int> values, std::vector<int> expected) {
        std::size_t calls = 0;
        auto project = [&calls](int value) {
            ++calls;
            return std::make_unique<int>(value);
        };
        auto equal = [](auto const& lhs, auto const& rhs) {
            return *lhs == *rhs;
        };

        auto tail =
            hpx::ranges::unique(values.begin(), values.end(), equal, project);
        HPX_TEST(std::equal(
            values.begin(), tail.begin(), expected.begin(), expected.end()));
        HPX_TEST_LTE(calls, values.size() < 2 ? std::size_t(0) : values.size());
    };

    check_case({}, {});
    check_case({1}, {1});
    check_case({1, 2, 3, 4}, {1, 2, 3, 4});
    check_case({1, 1, 1, 1}, {1});
    check_case({1, 1, 2, 2, 3, 1}, {1, 2, 3, 1});

    int numbers[] = {1, 1, 2, 2, 3};
    auto result = hpx::ranges::unique(numbers, numbers + 5, std::equal_to<>{},
        [](int& value) { return std::tie(value); });
    HPX_TEST(result.begin() == numbers + 3);
    HPX_TEST_EQ(numbers[0], 1);
    HPX_TEST_EQ(numbers[1], 2);
    HPX_TEST_EQ(numbers[2], 3);

    // A view of a short string may be invalidated by moving the string.
    std::string values[] = {"a", "a", "b", "b", "c"};
    auto tail = hpx::ranges::unique(values, values + 5, std::equal_to<>{},
        [](std::string const& s) { return std::string_view(s); });
    HPX_TEST(tail.begin() == values + 3);
    HPX_TEST_EQ(values[1], std::string("b"));
    HPX_TEST_EQ(values[2], std::string("c"));
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    test_unique_const_value_projection();
    test_unique_uncached_projections();
    test_unique_projection_count();

    unsigned int seed = (unsigned int) std::time(nullptr);
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    std::srand(seed);

    test_unique();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    // add command line option which controls the random number generator seed
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    desc_commandline.add_options()("seed,s", value<unsigned int>(),
        "the random number generator seed to use for this run");

    // By default this test should run on all available cores
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    // Initialize and run HPX
    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
