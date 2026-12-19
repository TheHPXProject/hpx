//  Copyright (c) 2014-2016 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/init.hpp>

#include <algorithm>
#include <cstddef>
#include <iostream>
#include <iterator>
#include <list>
#include <string>
#include <vector>

#include "stable_partition_tests.hpp"

///////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_stable_partition()
{
    using namespace hpx::execution;

    test_stable_partition(IteratorTag());
    test_stable_partition(seq, IteratorTag());
    test_stable_partition(par, IteratorTag());
    test_stable_partition(par_unseq, IteratorTag());

    test_stable_partition_async(seq(task), IteratorTag());
    test_stable_partition_async(par(task), IteratorTag());
}

// counts how often an element is moved
struct move_counted
{
    static std::size_t moves;

    int value = 0;

    move_counted() = default;

    explicit move_counted(int v)
      : value(v)
    {
    }

    move_counted(move_counted const&) = default;
    move_counted& operator=(move_counted const&) = default;

    move_counted(move_counted&& rhs) noexcept
      : value(rhs.value)
    {
        ++moves;
    }

    move_counted& operator=(move_counted&& rhs) noexcept
    {
        value = rhs.value;
        ++moves;
        return *this;
    }
};

std::size_t move_counted::moves = 0;

// the sequential version moves every element at most twice: once into its
// final place or into a temporary buffer, and once from the buffer back
void test_stable_partition_moves()
{
    std::vector<move_counted> c;
    for (int i = 0; i != 1000; ++i)
        c.emplace_back(i);

    move_counted::moves = 0;
    auto result = hpx::stable_partition(hpx::execution::seq, std::begin(c),
        std::end(c), [](move_counted const& v) { return v.value % 2 == 0; });

    HPX_TEST(result == std::begin(c) + 500);
    HPX_TEST_LTE(move_counted::moves, 2 * c.size());

    for (int i = 0; i != 500; ++i)
    {
        HPX_TEST_EQ(c[i].value, 2 * i);
        HPX_TEST_EQ(c[500 + i].value, 2 * i + 1);
    }
}

///////////////////////////////////////////////////////////////////////////////
// The elements in front of the first one that doesn't satisfy the predicate
// are already in place and must not be moved onto themselves: this leaves a
// std::string empty. The strings are long enough to be allocated on the heap.
template <typename Container, typename StablePartition>
void test_stable_partition_strings(StablePartition&& stable_partition)
{
    auto const pred = [](std::string const& s) { return s[0] < 'm'; };
    auto const make = [](std::string const& keys) {
        Container c;
        std::size_t index = 0;
        for (char const key : keys)
        {
            // the index tells elements with the same key apart
            c.push_back(std::string(40, key) + std::to_string(index++));
        }
        return c;
    };

    // leading matches, all match, none match, one element, empty, repeated
    // keys
    for (std::string const keys :
        {"abxcy", "abc", "xyz", "a", "x", "", "aabbxaxbyab"})
    {
        Container c = make(keys);
        Container expected = make(keys);
        auto const expected_size = std::distance(expected.begin(),
            std::stable_partition(expected.begin(), expected.end(), pred));

        auto const result = stable_partition(c, pred);

        HPX_TEST_EQ(std::distance(c.begin(), result), expected_size);
        HPX_TEST_EQ(c.size(), expected.size());
        HPX_TEST(
            std::equal(c.begin(), c.end(), expected.begin(), expected.end()));
    }
}

void test_stable_partition_strings()
{
    using namespace hpx::execution;
    using vector_type = std::vector<std::string>;
    using list_type = std::list<std::string>;

    test_stable_partition_strings<vector_type>([](auto& c, auto pred) {
        return hpx::stable_partition(c.begin(), c.end(), pred);
    });
    test_stable_partition_strings<vector_type>([](auto& c, auto pred) {
        return hpx::stable_partition(seq, c.begin(), c.end(), pred);
    });
    test_stable_partition_strings<vector_type>([](auto& c, auto pred) {
        return hpx::stable_partition(par, c.begin(), c.end(), pred);
    });

    // bidirectional iterators use the sequential version
    test_stable_partition_strings<list_type>([](auto& c, auto pred) {
        return hpx::stable_partition(par, c.begin(), c.end(), pred);
    });
}

void stable_partition_test()
{
    test_stable_partition<std::random_access_iterator_tag>();
    test_stable_partition<std::bidirectional_iterator_tag>();

    test_stable_partition_moves();
    test_stable_partition_strings();
}

template <typename IteratorTag>
void test_stable_partition_exception()
{
    using namespace hpx::execution;

    // If the execution policy object is of type vector_execution_policy,
    // std::terminate shall be called. therefore we do not test exceptions
    // with a vector execution policy
    test_stable_partition_exception(seq, IteratorTag());
    test_stable_partition_exception(par, IteratorTag());

    test_stable_partition_exception_async(seq(task), IteratorTag());
    test_stable_partition_exception_async(par(task), IteratorTag());
}

void stable_partition_exception_test()
{
    test_stable_partition_exception<std::random_access_iterator_tag>();
    test_stable_partition_exception<std::bidirectional_iterator_tag>();
}

///////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_stable_partition_bad_alloc()
{
    using namespace hpx::execution;

    // If the execution policy object is of type vector_execution_policy,
    // std::terminate shall be called. therefore we do not test exceptions
    // with a vector execution policy
    test_stable_partition_bad_alloc(seq, IteratorTag());
    test_stable_partition_bad_alloc(par, IteratorTag());

    test_stable_partition_bad_alloc_async(seq(task), IteratorTag());
    test_stable_partition_bad_alloc_async(par(task), IteratorTag());
}

void stable_partition_bad_alloc_test()
{
    test_stable_partition_bad_alloc<std::random_access_iterator_tag>();
    test_stable_partition_bad_alloc<std::bidirectional_iterator_tag>();
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    unsigned int seed = (unsigned int) std::time(nullptr);
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    std::srand(seed);

    stable_partition_test();
    stable_partition_exception_test();
    stable_partition_bad_alloc_test();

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
