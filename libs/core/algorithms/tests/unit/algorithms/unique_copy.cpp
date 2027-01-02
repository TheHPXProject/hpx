//  Copyright (c) 2017 Taeguk Kwon
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include "test_utils.hpp"
#include "unique_copy_tests.hpp"

////////////////////////////////////////////////////////////////////////////
void unique_copy_test()
{
    std::cout << "--- unique_copy_test ---" << std::endl;
    test_unique_copy<std::random_access_iterator_tag>();
    test_unique_copy<std::bidirectional_iterator_tag>();
    test_unique_copy<std::forward_iterator_tag>();
}

void unique_copy_predicate_calls_test()
{
    std::cout << "--- unique_copy_predicate_calls_test ---" << std::endl;
    test_unique_copy_predicate_calls<std::random_access_iterator_tag>();
    test_unique_copy_predicate_calls<std::bidirectional_iterator_tag>();
    test_unique_copy_predicate_calls<std::forward_iterator_tag>();
}

void unique_copy_exception_test()
{
    std::cout << "--- unique_copy_exception_test ---" << std::endl;
    test_unique_copy_exception<std::random_access_iterator_tag>();
    test_unique_copy_exception<std::bidirectional_iterator_tag>();
    test_unique_copy_exception<std::forward_iterator_tag>();
}

void unique_copy_bad_alloc_test()
{
    std::cout << "--- unique_copy_bad_alloc_test ---" << std::endl;
    test_unique_copy_bad_alloc<std::random_access_iterator_tag>();
    test_unique_copy_bad_alloc<std::bidirectional_iterator_tag>();
    test_unique_copy_bad_alloc<std::forward_iterator_tag>();
}

void unique_copy_constraint_test()
{
    std::cout << "--- unique_copy_constraint_test ---" << std::endl;
    // Exercises the corrected predicate constraint in hpx::unique_copy:
    // the requires clause must check iter_value_t<InIter> for both arguments,
    // not iter_value_t<OutIter> for the second argument.
    test_unique_copy_constraint<std::random_access_iterator_tag>();
    test_unique_copy_constraint<std::bidirectional_iterator_tag>();
    test_unique_copy_constraint<std::forward_iterator_tag>();
}

// unique_copy on the fork-join executors, in both of its forms (a comparison
// it knows, which it calls twice per element, and a lambda, whose results it
// keeps in a buffer), on one chunk (run on the calling thread) and on many:
// the fork_join_executor runs only functions that return void as single
// tasks
template <typename Executor>
void test_unique_copy_on(Executor& exec)
{
    auto const policy = hpx::execution::par.on(exec);
    auto const one_chunk = policy.with(
        hpx::execution::experimental::static_chunk_size(std::size_t(1) << 20));
    auto const lambda = [](int x, int y) { return x == y; };

    for (std::size_t const n : {std::size_t(10), std::size_t(10007)})
    {
        std::vector<int> input(n);
        for (int& x : input)
            x = std::rand() % 4;

        std::vector<int> expected(n);
        expected.erase(
            std::unique_copy(input.begin(), input.end(), expected.begin()),
            expected.end());

        auto const run_and_compare = [&](auto const& p, auto... pred) {
            std::vector<int> output(n);
            auto const r = hpx::unique_copy(
                p, input.begin(), input.end(), output.begin(), pred...);
            output.erase(r, output.end());
            HPX_TEST(output == expected);
        };
        run_and_compare(policy);
        run_and_compare(policy, lambda);
        run_and_compare(one_chunk);
        run_and_compare(one_chunk, lambda);
    }
}

void unique_copy_executors_test()
{
    std::cout << "--- unique_copy_executors_test ---" << std::endl;
    hpx::execution::experimental::fork_join_executor fj;
    test_unique_copy_on(fj);
    hpx::execution::experimental::suspending_fork_join_executor sfj;
    test_unique_copy_on(sfj);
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

// Forward outputs are walked once to find the places of the chunks and once to
// write the elements, not from their beginning for each chunk. A single chunk
// writes its elements in one pass.
template <typename Pred>
void test_unique_copy_output_traversal(
    std::vector<int> const& input, std::size_t const chunk_size, Pred pred)
{
    using iterator = counting_output_iterator<0>;

    std::vector<int> output(input.size(), -1);
    std::vector<int> expected(output);
    auto const end = std::unique_copy(
        input.begin(), input.end(), expected.begin(), std::equal_to<>());
    auto const kept =
        static_cast<std::size_t>(std::distance(expected.begin(), end));

    iterator::increments = 0;
    auto const result = hpx::unique_copy(
        hpx::execution::par.with(
            hpx::execution::experimental::static_chunk_size(chunk_size)),
        input.begin(), input.end(), iterator(output.begin()), pred);
    std::size_t const increments = iterator::increments;

    HPX_TEST(output == expected);
    HPX_TEST_EQ(
        static_cast<std::size_t>(std::distance(output.begin(), result.base())),
        kept);
    std::size_t const passes = chunk_size < input.size() ? 2 : 1;
    HPX_TEST_LTE(increments, passes * kept);
}

void unique_copy_output_traversal_test()
{
    std::cout << "--- unique_copy_output_traversal_test ---" << std::endl;

    std::size_t const n = 4096;
    std::vector<int> pairs(n);
    for (std::size_t i = 0; i != n; ++i)
    {
        // (the chunks start in the middle of a pair of equal elements)
        pairs[i] = static_cast<int>((i + 1) / 2);
    }
    std::vector<int> const equal(n, 42);

    for (std::size_t const chunk_size : {std::size_t(256), n})
    {
        for (auto const& input : {pairs, equal})
        {
            // the first is called again to copy, the results of the second
            // are kept in a buffer
            test_unique_copy_output_traversal(
                input, chunk_size, std::equal_to<>());
            test_unique_copy_output_traversal(input, chunk_size,
                [](int const a, int const b) { return a == b; });
        }
    }
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    unsigned int seed = (unsigned int) std::time(nullptr);
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    std::srand(seed);

    unique_copy_test();
    unique_copy_predicate_calls_test();
    unique_copy_exception_test();
    unique_copy_bad_alloc_test();
    unique_copy_constraint_test();
    unique_copy_executors_test();
    unique_copy_output_traversal_test();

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
