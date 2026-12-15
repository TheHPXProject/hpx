///////////////////////////////////////////////////////////////////////////////
//  Copyright (c) 2026 Harshit Saini
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
///////////////////////////////////////////////////////////////////////////////

#include <hpx/algorithm.hpp>
#include <hpx/chrono.hpp>
#include <hpx/format.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/program_options.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <numeric>
#include <string>
#include <vector>

#include "utils.hpp"

///////////////////////////////////////////////////////////////////////////////
template <typename OrgIter, typename FwdIter>
std::uint64_t run_rotate_once(std::size_t impl, OrgIter org_first,
    OrgIter org_last, FwdIter first, FwdIter middle, FwdIter last)
{
    // Restore [first, last) with original data.
    hpx::copy(hpx::execution::par, org_first, org_last, first);

    std::uint64_t elapsed = hpx::chrono::high_resolution_clock::now();
    switch (impl)
    {
    case 0:
        std::rotate(first, middle, last);
        break;
    case 1:
        hpx::rotate(hpx::execution::seq, first, middle, last);
        break;
    case 2:
        hpx::rotate(hpx::execution::par, first, middle, last);
        break;
    default:
        hpx::rotate(hpx::execution::par_unseq, first, middle, last);
        break;
    }
    return hpx::chrono::high_resolution_clock::now() - elapsed;
}

///////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void run_benchmark(std::size_t vector_size, std::size_t rotate_point,
    int test_count, IteratorTag)
{
    std::cout << "* Preparing Benchmark..." << std::endl;

    typedef test_container<IteratorTag> test_container;
    typedef typename test_container::type container;

    container c = test_container::get_container(vector_size);
    container org_c;

    auto first = std::begin(c);
    auto last = std::end(c);
    auto middle = std::next(first, rotate_point);

    // initialize data
    std::iota(first, last, 0);
    org_c = c;

    auto org_first = std::begin(org_c);
    auto org_last = std::end(org_c);

    // Run std, seq, par and par_unseq in turns, starting each round with the
    // next one, so that clock or thermal changes don't favor any of them.
    constexpr std::size_t num_impls = 4;
    char const* const names[num_impls] = {"std", "seq", "par", "par_unseq"};
    std::uint64_t times[num_impls] = {};

    std::cout << "* Running Benchmark..." << std::endl;
    for (int i = 0; i < test_count; ++i)
    {
        for (std::size_t k = 0; k != num_impls; ++k)
        {
            std::size_t const impl =
                (static_cast<std::size_t>(i) + k) % num_impls;
            times[impl] +=
                run_rotate_once(impl, org_first, org_last, first, middle, last);
        }
    }

    std::cout << "\n-------------- Benchmark Result --------------"
              << std::endl;
    auto fmt = "rotate ({1}) : {2}(sec)";
    for (std::size_t impl = 0; impl != num_impls; ++impl)
    {
        double const time =
            (static_cast<double>(times[impl]) * 1e-9) / test_count;
        hpx::util::format_to(std::cout, fmt, names[impl], time) << std::endl;
    }
    std::cout << "----------------------------------------------" << std::endl;
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    // pull values from cmd
    std::size_t vector_size = vm["vector_size"].as<std::size_t>();
    std::size_t rotate_point = vector_size / 3;
    if (vm.count("rotate_point"))
        rotate_point = vm["rotate_point"].as<std::size_t>();
    int test_count = vm["test_count"].as<int>();
    std::string iterator_tag_str = vm["iterator_tag"].as<std::string>();

    std::size_t const os_threads = hpx::get_os_thread_count();

    if (test_count < 1 || rotate_point > vector_size)
    {
        std::cerr << "test_count must be >= 1, and rotate_point must not be "
                     "larger than vector_size"
                  << std::endl;
        HPX_TEST(false);
        return hpx::local::finalize();
    }

    std::cout << "-------------- Benchmark Config --------------" << std::endl;
    std::cout << "vector_size  : " << vector_size << std::endl;
    std::cout << "rotate_point : " << rotate_point << std::endl;
    std::cout << "iterator_tag : " << iterator_tag_str << std::endl;
    std::cout << "test_count   : " << test_count << std::endl;
    std::cout << "os threads   : " << os_threads << std::endl;
    std::cout << "----------------------------------------------\n"
              << std::endl;

    if (iterator_tag_str == "random")
        run_benchmark(vector_size, rotate_point, test_count,
            std::random_access_iterator_tag());
    else if (iterator_tag_str == "bidirectional")
        run_benchmark(vector_size, rotate_point, test_count,
            std::bidirectional_iterator_tag());
    else if (iterator_tag_str == "forward")
        run_benchmark(
            vector_size, rotate_point, test_count, std::forward_iterator_tag());
    else
    {
        std::cerr << "unsupported iterator tag: " << iterator_tag_str
                  << std::endl;
        HPX_TEST(false);
        return hpx::local::finalize();
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "usage: " HPX_APPLICATION_STRING " [options]");

    desc_commandline.add_options()("vector_size",
        hpx::program_options::value<std::size_t>()->default_value(1000000),
        "size of vector (default: 1000000)")("rotate_point",
        hpx::program_options::value<std::size_t>(),
        "position of the new first element (default: vector_size / 3)")(
        "iterator_tag",
        hpx::program_options::value<std::string>()->default_value("random"),
        "the kind of iterator tag (random/bidirectional/forward)")("test_count",
        hpx::program_options::value<int>()->default_value(10),
        "number of tests to be averaged (default: 10)");

    // initialize program
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    // Initialize and run HPX
    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
