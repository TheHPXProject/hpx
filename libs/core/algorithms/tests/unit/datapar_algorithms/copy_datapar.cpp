//  Copyright (c) 2021 Srinivas Yadav
//  Copyright (c) 2014 Grant Mercer
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/datapar.hpp>
#include <hpx/init.hpp>

#include <cstdint>
#include <iostream>
#include <numeric>
#include <string>
#include <vector>

#include "../algorithms/copy_tests.hpp"

////////////////////////////////////////////////////////////////////////////
using simd_policy = decltype(hpx::execution::simd);
static_assert(hpx::parallel::util::detail::copy_pack_size<simd_policy,
                  std::int32_t*, std::uint32_t*>::value == 1);
static_assert(hpx::parallel::util::detail::copy_pack_size<simd_policy, float*,
                  std::int32_t*>::value == 1);

template <typename IteratorTag>
void test_copy()
{
    using namespace hpx::execution;

    test_copy(IteratorTag());

    test_copy(simd, IteratorTag());
    test_copy(par_simd, IteratorTag());

    test_copy_async(simd(task), IteratorTag());
    test_copy_async(par_simd(task), IteratorTag());
}

template <typename Source, typename Destination, typename ExPolicy>
void test_copy_converting(ExPolicy policy)
{
    static_assert(sizeof(Source) == sizeof(Destination));

    std::vector<Source> source(10007);
    std::iota(source.begin(), source.end(), Source{1});
    std::vector<Destination> expected(source.begin(), source.end());
    std::vector<Destination> dest(source.size());

    auto const end =
        hpx::copy(policy, source.begin(), source.end(), dest.begin());
    HPX_TEST(end == dest.end());
    HPX_TEST(dest == expected);
}

void copy_test()
{
    test_copy<std::random_access_iterator_tag>();
    test_copy<std::forward_iterator_tag>();

    using namespace hpx::execution;
    test_copy_converting<std::int32_t, std::uint32_t>(simd);
    test_copy_converting<std::int32_t, std::uint32_t>(par_simd);
    test_copy_converting<float, std::int32_t>(simd);
    test_copy_converting<float, std::int32_t>(par_simd);

#if defined(_WIN32)
    test_copy_converting<int, long>(simd);
    test_copy_converting<int, long>(par_simd);
#endif
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    gen.seed(seed);

    copy_test();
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
