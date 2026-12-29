//  Copyright (c) 2017 Taeguk Kwon
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <iostream>
#include <iterator>
#include <numeric>
#include <string>
#include <vector>

#include "partition_copy_tests.hpp"
#include "test_utils.hpp"

////////////////////////////////////////////////////////////////////////////
void partition_copy_test()
{
    std::cout << "--- partition_copy_test ---" << std::endl;
    test_partition_copy<std::random_access_iterator_tag>();
    test_partition_copy<std::bidirectional_iterator_tag>();
    test_partition_copy<std::forward_iterator_tag>();
}

void partition_copy_exception_test()
{
    std::cout << "--- partition_copy_exception_test ---" << std::endl;
    test_partition_copy_exception<std::random_access_iterator_tag>();
    test_partition_copy_exception<std::bidirectional_iterator_tag>();
    test_partition_copy_exception<std::forward_iterator_tag>();
}

void partition_copy_bad_alloc_test()
{
    std::cout << "--- partition_copy_bad_alloc_test ---" << std::endl;
    test_partition_copy_bad_alloc<std::random_access_iterator_tag>();
    test_partition_copy_bad_alloc<std::bidirectional_iterator_tag>();
    test_partition_copy_bad_alloc<std::forward_iterator_tag>();
}

///////////////////////////////////////////////////////////////////////////////
// A forward iterator that counts its increments. Each Tag has its own count.
template <int Tag>
struct counting_output_iterator
  : hpx::util::iterator_adaptor<counting_output_iterator<Tag>,
        std::vector<int>::iterator, void, std::forward_iterator_tag>
{
    using counting_output_iterator::iterator_adaptor::iterator_adaptor;

    static inline std::atomic<std::size_t> increments{0};

private:
    friend class hpx::util::iterator_core_access;

    void increment()
    {
        increments.fetch_add(1, std::memory_order_relaxed);
        ++this->base_reference();
    }
};

struct is_multiple_of
{
    int divisor;

    constexpr bool operator()(int const i) const
    {
        return i % divisor == 0;
    }
};

std::vector<int>::iterator base_of(std::vector<int>::iterator it)
{
    return it;
}

template <int Tag>
std::vector<int>::iterator base_of(counting_output_iterator<Tag> const& it)
{
    return it.base();
}

// Forward outputs are walked once to find the places of the chunks and once to
// write the elements, not from their beginning for each chunk. A single chunk
// writes its elements in one pass. (The outputs may have different iterators,
// an output that doesn't count its increments has none.)
template <typename OutIter1, typename OutIter2, typename Pred>
void test_partition_copy_output_traversal(
    std::size_t const chunk_size, Pred pred)
{
    std::vector<int> input(4096);
    std::iota(input.begin(), input.end(), 1);

    std::vector<int> out_true(input.size(), -1), out_false(out_true);
    std::vector<int> expected_true(out_true), expected_false(out_true);
    auto const ends = std::partition_copy(input.begin(), input.end(),
        expected_true.begin(), expected_false.begin(), pred);
    auto const count_true = static_cast<std::size_t>(
        std::distance(expected_true.begin(), ends.first));
    std::size_t const count_false = input.size() - count_true;

    counting_output_iterator<0>::increments = 0;
    counting_output_iterator<1>::increments = 0;
    auto const result = hpx::partition_copy(
        hpx::execution::par.with(
            hpx::execution::experimental::static_chunk_size(chunk_size)),
        input.begin(), input.end(), OutIter1(out_true.begin()),
        OutIter2(out_false.begin()), pred);

    HPX_TEST(out_true == expected_true);
    HPX_TEST(out_false == expected_false);
    HPX_TEST(base_of(result.first) ==
        std::next(out_true.begin(),
            std::distance(expected_true.begin(), ends.first)));
    HPX_TEST(base_of(result.second) ==
        std::next(out_false.begin(),
            std::distance(expected_false.begin(), ends.second)));

    std::size_t const passes = chunk_size < input.size() ? 2 : 1;
    HPX_TEST_LTE(
        counting_output_iterator<0>::increments.load(), passes * count_true);
    HPX_TEST_LTE(
        counting_output_iterator<1>::increments.load(), passes * count_false);
}

template <typename OutIter1, typename OutIter2>
void test_partition_copy_output_traversal()
{
    for (std::size_t const chunk_size : {std::size_t(256), std::size_t(4096)})
    {
        // elements in both outputs, then one of the outputs is empty
        for (int const divisor : {3, 1, 5000})
        {
            test_partition_copy_output_traversal<OutIter1, OutIter2>(
                chunk_size, is_multiple_of{divisor});
        }
    }
}

void partition_copy_output_traversal_test()
{
    std::cout << "--- partition_copy_output_traversal_test ---" << std::endl;

    using random = std::vector<int>::iterator;
    using forward_true = counting_output_iterator<0>;
    using forward_false = counting_output_iterator<1>;

    test_partition_copy_output_traversal<forward_true, forward_false>();
    test_partition_copy_output_traversal<forward_true, random>();
    test_partition_copy_output_traversal<random, forward_false>();
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    _gen.seed(seed);

    partition_copy_test();
    partition_copy_exception_test();
    partition_copy_bad_alloc_test();
    partition_copy_output_traversal_test();

    std::cout << "Test Finish!" << std::endl;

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
