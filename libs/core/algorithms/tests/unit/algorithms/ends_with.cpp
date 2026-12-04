//  Copyright (c) 2018 Christopher Ogle
//  Copyright (c) 2020 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <concepts>
#include <cstddef>
#include <forward_list>
#include <iostream>
#include <iterator>
#include <numeric>
#include <random>
#include <ranges>
#include <sstream>

#include <string>
#include <vector>

#include "test_utils.hpp"

unsigned int seed = std::random_device{}();
std::mt19937 gen(seed);

struct unsized_forward_sentinel
{
    std::forward_list<int>::iterator end;

    friend bool operator==(std::forward_list<int>::iterator const& it,
        unsized_forward_sentinel const& sentinel)
    {
        return it == sentinel.end;
    }

    friend bool operator==(unsized_forward_sentinel const& sentinel,
        std::forward_list<int>::iterator const& it)
    {
        return it == sentinel.end;
    }
};

struct sized_input_iterator
{
    using iterator_concept = std::input_iterator_tag;
    using iterator_category = std::input_iterator_tag;
    using value_type = int;
    using difference_type = std::ptrdiff_t;
    using pointer = int*;
    using reference = int&;

    int* current = nullptr;

    int& operator*() const noexcept
    {
        return *current;
    }

    sized_input_iterator& operator++() noexcept
    {
        ++current;
        return *this;
    }

    void operator++(int) noexcept
    {
        ++*this;
    }

    friend bool operator==(
        sized_input_iterator const&, sized_input_iterator const&) = default;

    friend difference_type operator-(
        sized_input_iterator lhs, sized_input_iterator rhs) noexcept
    {
        return lhs.current - rhs.current;
    }
};

template <typename Iterator>
concept hpx_ends_with_iterator = requires(Iterator iterator) {
    hpx::ends_with(iterator, iterator, iterator, iterator);
};

template <typename Iterator, typename Sentinel>
concept hpx_ranges_ends_with_iterator =
    requires(Iterator iterator, Sentinel sentinel) {
        hpx::ranges::ends_with(iterator, sentinel, iterator, sentinel);
    };

template <typename Range>
concept hpx_ranges_ends_with_range =
    requires(Range& range) { hpx::ranges::ends_with(range, range); };

using stream_iterator = std::istream_iterator<int>;
using counted_stream_iterator = std::counted_iterator<stream_iterator>;
using unsized_forward_range =
    std::ranges::subrange<std::forward_list<int>::iterator,
        unsized_forward_sentinel>;
using counted_stream_range =
    std::ranges::subrange<counted_stream_iterator, std::default_sentinel_t>;
using unsized_stream_range = std::ranges::subrange<stream_iterator>;

struct sized_stream_range
{
    std::istream* stream;
    std::size_t count;
    bool begun = false;

    stream_iterator begin()
    {
        begun = true;
        return stream_iterator(*stream);
    }

    stream_iterator end()
    {
        return {};
    }

    std::size_t size() const noexcept
    {
        HPX_TEST(!begun);
        return count;
    }
};

struct sized_forward_range
{
    std::vector<int> values;
    std::size_t size_calls = 0;

    auto begin() const
    {
        return values.begin();
    }

    auto end() const
    {
        return values.end();
    }

    std::size_t size()
    {
        ++size_calls;
        return values.size();
    }
};

static_assert(std::ranges::forward_range<sized_forward_range>);
static_assert(std::ranges::sized_range<sized_forward_range>);
static_assert(std::forward_iterator<std::forward_list<int>::iterator>);
static_assert(std::sentinel_for<unsized_forward_sentinel,
    std::forward_list<int>::iterator>);
static_assert(!std::sized_sentinel_for<unsized_forward_sentinel,
    std::forward_list<int>::iterator>);
static_assert(std::input_iterator<sized_input_iterator>);
static_assert(!std::forward_iterator<sized_input_iterator>);
static_assert(
    std::sized_sentinel_for<sized_input_iterator, sized_input_iterator>);
static_assert(std::input_iterator<stream_iterator>);
static_assert(!std::sized_sentinel_for<stream_iterator, stream_iterator>);
static_assert(std::input_iterator<counted_stream_iterator>);
static_assert(!std::forward_iterator<counted_stream_iterator>);
static_assert(
    std::sized_sentinel_for<std::default_sentinel_t, counted_stream_iterator>);
static_assert(std::ranges::input_range<sized_stream_range>);
static_assert(std::ranges::sized_range<sized_stream_range>);
static_assert(!std::ranges::forward_range<sized_stream_range>);
static_assert(std::ranges::input_range<unsized_stream_range>);
static_assert(!std::ranges::forward_range<unsized_stream_range>);
static_assert(!std::ranges::sized_range<unsized_stream_range>);

static_assert(hpx_ends_with_iterator<std::forward_list<int>::iterator>);
static_assert(hpx_ends_with_iterator<sized_input_iterator>);
static_assert(!hpx_ends_with_iterator<stream_iterator>);
static_assert(hpx_ranges_ends_with_iterator<std::forward_list<int>::iterator,
    unsized_forward_sentinel>);
static_assert(hpx_ranges_ends_with_iterator<counted_stream_iterator,
    std::default_sentinel_t>);
static_assert(!hpx_ranges_ends_with_iterator<stream_iterator, stream_iterator>);
static_assert(hpx_ranges_ends_with_range<unsized_forward_range>);
static_assert(hpx_ranges_ends_with_range<counted_stream_range>);
static_assert(hpx_ranges_ends_with_range<sized_stream_range>);
static_assert(!hpx_ranges_ends_with_range<unsized_stream_range>);

void test_ends_with_iterator_constraints()
{
    std::forward_list<int> values{1, 2, 3};
    std::forward_list<int> suffix{3};

    auto values_range = unsized_forward_range(values.begin(), {values.end()});
    auto suffix_range = unsized_forward_range(suffix.begin(), {suffix.end()});

    HPX_TEST(hpx::ends_with(
        values.begin(), values.end(), suffix.begin(), suffix.end()));
    HPX_TEST(hpx::ranges::ends_with(values.begin(),
        unsized_forward_sentinel{values.end()}, suffix.begin(),
        unsized_forward_sentinel{suffix.end()}));
    HPX_TEST(hpx::ranges::ends_with(values_range, suffix_range));

    int sized_values[] = {1, 2, 3};
    int sized_suffix_values[] = {3};
    HPX_TEST(hpx::ends_with(sized_input_iterator{sized_values},
        sized_input_iterator{sized_values + 3},
        sized_input_iterator{sized_suffix_values},
        sized_input_iterator{sized_suffix_values + 1}));

    std::istringstream first_stream("1 2 3");
    std::istringstream suffix_stream("3");
    counted_stream_iterator first(stream_iterator(first_stream), 3);
    counted_stream_iterator last_suffix(stream_iterator(suffix_stream), 1);
    HPX_TEST(hpx::ranges::ends_with(
        first, std::default_sentinel, last_suffix, std::default_sentinel));

    std::istringstream range_first_stream("1 2 3");
    std::istringstream range_suffix_stream("3");
    counted_stream_range first_stream_range(
        counted_stream_iterator(stream_iterator(range_first_stream), 3),
        std::default_sentinel);
    counted_stream_range suffix_stream_range(
        counted_stream_iterator(stream_iterator(range_suffix_stream), 1),
        std::default_sentinel);
    HPX_TEST(hpx::ranges::ends_with(first_stream_range, suffix_stream_range));

    std::istringstream sized_range_first_stream("1 2 3");
    std::istringstream sized_range_suffix_stream("3");
    sized_stream_range sized_first{&sized_range_first_stream, 3};
    sized_stream_range sized_suffix_range{&sized_range_suffix_stream, 1};
    HPX_TEST(hpx::ranges::ends_with(sized_first, sized_suffix_range));

    std::istringstream empty_stream;
    sized_stream_range empty_range{&empty_stream, 0};
    HPX_TEST(hpx::ranges::ends_with(empty_range, empty_range));

    std::istringstream mixed_range_suffix_stream("3");
    sized_stream_range mixed_suffix_range{&mixed_range_suffix_stream, 1};
    HPX_TEST(hpx::ranges::ends_with(values_range, mixed_suffix_range));

    sized_forward_range forward_values{{1, 2, 3}};
    sized_forward_range forward_suffix{{3}};
    HPX_TEST(hpx::ranges::ends_with(forward_values, forward_suffix));
    HPX_TEST_EQ(forward_values.size_calls, std::size_t{0});

    std::istringstream mixed_range_first_stream("1 2 3");
    sized_stream_range mixed_first_range{&mixed_range_first_stream, 3};
    HPX_TEST(hpx::ranges::ends_with(mixed_first_range, forward_suffix));
    HPX_TEST_EQ(forward_suffix.size_calls, std::size_t{0});
}

////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_ends_with(IteratorTag)
{
    std::uniform_int_distribution<int> dis1(2, 10007);
    auto end1 = dis1(gen);
    std::uniform_int_distribution<int> dis2(1, end1 - 1);
    auto end2 = dis2(gen);
    auto some_ints = std::vector<int>(end1);
    std::iota(some_ints.begin(), some_ints.end(), 1);

    // create vector containing last end2-end1 elements
    auto some_more_ints = std::vector<int>(end1 - end2 + 1);
    std::iota(some_more_ints.begin(), some_more_ints.end(), end2);

    auto some_wrong_ints = std::vector<int>(end2);
    std::iota(some_wrong_ints.begin(), some_wrong_ints.end(), 1);

    auto result1 = hpx::ends_with(std::begin(some_ints), std::end(some_ints),
        std::begin(some_more_ints), std::end(some_more_ints));
    HPX_TEST_EQ(result1, true);

    auto result2 = hpx::ends_with(std::begin(some_ints), std::end(some_ints),
        std::begin(some_wrong_ints), std::end(some_wrong_ints));
    HPX_TEST_EQ(result2, false);
}

template <typename IteratorTag, typename ExPolicy>
void test_ends_with(ExPolicy policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    std::uniform_int_distribution<int> dis1(2, 10007);
    auto end1 = dis1(gen);
    std::uniform_int_distribution<int> dis2(1, end1 - 1);
    auto end2 = dis2(gen);
    auto some_ints = std::vector<int>(end1);
    std::iota(some_ints.begin(), some_ints.end(), 1);
    auto some_more_ints = std::vector<int>(end1 - end2 + 1);
    std::iota(some_more_ints.begin(), some_more_ints.end(), end2);
    auto some_wrong_ints = std::vector<int>(end2);
    std::iota(some_wrong_ints.begin(), some_wrong_ints.end(), 1);

    auto result1 =
        hpx::ends_with(policy, std::begin(some_ints), std::end(some_ints),
            std::begin(some_more_ints), std::end(some_more_ints));
    HPX_TEST_EQ(result1, true);

    auto result2 =
        hpx::ends_with(policy, std::begin(some_ints), std::end(some_ints),
            std::begin(some_wrong_ints), std::end(some_wrong_ints));

    HPX_TEST_EQ(result2, false);
}

template <typename ExPolicy, typename IteratorTag>
void test_ends_with_async(ExPolicy p, IteratorTag)
{
    std::uniform_int_distribution<int> dis1(2, 10007);
    auto end1 = dis1(gen);
    std::uniform_int_distribution<int> dis2(1, end1 - 1);
    auto end2 = dis2(gen);
    auto some_ints = std::vector<int>(end1);
    std::iota(some_ints.begin(), some_ints.end(), 1);
    auto some_more_ints = std::vector<int>(end1 - end2 + 1);
    std::iota(some_more_ints.begin(), some_more_ints.end(), end2);
    auto some_wrong_ints = std::vector<int>(end2);
    std::iota(some_wrong_ints.begin(), some_wrong_ints.end(), 1);

    hpx::future<bool> result1 =
        hpx::ends_with(p, std::begin(some_ints), std::end(some_ints),
            std::begin(some_more_ints), std::end(some_more_ints));
    result1.wait();
    HPX_TEST_EQ(result1.get(), true);

    hpx::future<bool> result2 =
        hpx::ends_with(p, std::begin(some_ints), std::end(some_ints),
            std::begin(some_wrong_ints), std::end(some_wrong_ints));
    result2.wait();
    HPX_TEST_EQ(result2.get(), false);
}

template <typename IteratorTag>
void test_ends_with()
{
    using namespace hpx::execution;

    test_ends_with(IteratorTag());
    test_ends_with(seq, IteratorTag());
    test_ends_with(par, IteratorTag());
    test_ends_with(par_unseq, IteratorTag());

    test_ends_with_async(seq(task), IteratorTag());
    test_ends_with_async(par(task), IteratorTag());
}

void ends_with_test()
{
    test_ends_with_iterator_constraints();
    test_ends_with<std::random_access_iterator_tag>();
    test_ends_with<std::forward_iterator_tag>();
}

////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    unsigned int seed = std::random_device{}();
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    gen.seed(seed);

    ends_with_test();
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
