//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The run time of adjacent_difference with std::minus<> on a vector of int,
// float or double values, for std::adjacent_difference and each policy.

#include <hpx/algorithm.hpp>
#include <hpx/chrono.hpp>
#if defined(HPX_HAVE_DATAPAR)
#include <hpx/datapar.hpp>
#endif
#include <hpx/format.hpp>
#include <hpx/init.hpp>
#include <hpx/numeric.hpp>
#include <hpx/program_options.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <numeric>
#include <random>
#include <string>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
unsigned int seed = std::random_device{}();

template <typename F>
double run(int test_count, F&& f)
{
    // untimed first run (page faults, caches)
    f();

    std::uint64_t time = 0;
    for (int i = 0; i != test_count; ++i)
    {
        std::uint64_t const start = hpx::chrono::high_resolution_clock::now();
        f();
        time += hpx::chrono::high_resolution_clock::now() - start;
    }
    return (static_cast<double>(time) * 1e-9) / test_count;
}

template <typename T>
void run_benchmark(std::size_t vector_size, int test_count)
{
    std::vector<T> in(vector_size);
    std::vector<T> out(vector_size);

    std::mt19937 gen(seed);
    std::uniform_int_distribution<int> dist(0, 1000);
    for (auto& e : in)
    {
        e = static_cast<T>(dist(gen));
    }

    auto const bench = [&](auto const& policy) {
        return run(test_count, [&] {
            hpx::adjacent_difference(
                policy, in.begin(), in.end(), out.begin(), std::minus<>());
        });
    };

    using namespace hpx::execution;

    double const time_std = run(test_count, [&] {
        std::adjacent_difference(
            in.begin(), in.end(), out.begin(), std::minus<>());
    });
    double const time_seq = bench(seq);
    double const time_par = bench(par);
    double const time_par_unseq = bench(par_unseq);
#if defined(HPX_HAVE_DATAPAR)
    double const time_simd = bench(simd);
    double const time_par_simd = bench(par_simd);
#endif

    auto const fmt = "adjacent_difference ({1}) : {2}(sec)";
    hpx::util::format_to(std::cout, fmt, "std", time_std) << std::endl;
    hpx::util::format_to(std::cout, fmt, "seq", time_seq) << std::endl;
    hpx::util::format_to(std::cout, fmt, "par", time_par) << std::endl;
    hpx::util::format_to(std::cout, fmt, "par_unseq", time_par_unseq)
        << std::endl;
#if defined(HPX_HAVE_DATAPAR)
    hpx::util::format_to(std::cout, fmt, "simd", time_simd) << std::endl;
    hpx::util::format_to(std::cout, fmt, "par_simd", time_par_simd)
        << std::endl;
#endif
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
    {
        seed = vm["seed"].as<unsigned int>();
    }

    auto const vector_size = vm["vector_size"].as<std::size_t>();
    int const test_count = vm["test_count"].as<int>();
    auto const data_type = vm["data_type"].as<std::string>();

    std::cout << "vector_size  : " << vector_size << "\n"
              << "data_type    : " << data_type << "\n"
              << "test_count   : " << test_count << "\n"
              << "seed         : " << seed << std::endl;

    if (data_type == "float")
    {
        run_benchmark<float>(vector_size, test_count);
    }
    else if (data_type == "double")
    {
        run_benchmark<double>(vector_size, test_count);
    }
    else
    {
        run_benchmark<int>(vector_size, test_count);
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "usage: " HPX_APPLICATION_STRING " [options]");

    // clang-format off
    desc_commandline.add_options()
        ("vector_size", value<std::size_t>()->default_value(1000000),
            "size of vector (default: 1000000)")
        ("data_type", value<std::string>()->default_value("int"),
            "the value type (int/float/double)")
        ("test_count", value<int>()->default_value(10),
            "number of tests to be averaged (default: 10)")
        ("seed,s", value<unsigned int>(),
            "the random number generator seed to use for this run");
    // clang-format on

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;

    return hpx::local::init(hpx_main, argc, argv, init_args);
}
