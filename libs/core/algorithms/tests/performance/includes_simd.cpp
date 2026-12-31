//  Copyright (c) 2026 praykaria31
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/executors.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <vector>

namespace ex = hpx::execution;

template <typename F>
void measure(char const* name, int iterations, bool expected, F&& call)
{
    if (call() != expected)
        std::abort();
    std::array<double, 5> times{};
    for (auto& sample : times)
    {
        auto const start = std::chrono::steady_clock::now();
        for (int i = 0; i != iterations; ++i)
        {
            bool const result = call();
#if defined(__GNUC__) || defined(__clang__)
            asm volatile("" : : "g"(result) : "memory");
#endif
            if (result != expected)
                std::abort();
        }
        sample = std::chrono::duration<double, std::micro>(
                     std::chrono::steady_clock::now() - start)
                     .count() /
            iterations;
    }
    std::sort(times.begin(), times.end());
    std::cout << ',' << name << '=' << times[2];
}

template <typename T>
void run(std::size_t size, int iterations, bool parallel)
{
    for (std::string_view workload : {"sparse", "interleaved", "overlap",
             "duplicates", "clustered", "skewed", "late-miss", "early-miss"})
    {
        std::vector<T> left(size), right;
        for (std::size_t i = 0; i != size; ++i)
        {
            left[i] = static_cast<T>(workload == "duplicates" ? i / 32 : 2 * i);
            if (workload == "overlap" ||
                (workload == "duplicates" && i % 32 < 24) ||
                (workload == "interleaved" && i % 2 == 0) ||
                (workload == "clustered" && i % 128 < 64) ||
                (workload == "skewed" && i % 1024 == 0) ||
                ((workload == "sparse" || workload == "late-miss" ||
                     workload == "early-miss") &&
                    i % 32 == 0))
                right.push_back(left[i]);
        }
        if (workload == "late-miss")
            right.push_back(static_cast<T>(2 * size));
        if (workload == "early-miss")
            right[0] = 1;

        auto const call = [&](auto policy) {
            return hpx::includes(
                policy, left.begin(), left.end(), right.begin(), right.end());
        };
        bool const expected =
            std::includes(left.begin(), left.end(), right.begin(), right.end());
        std::cout << sizeof(T) * 8 << ',' << size << ',' << workload;
        if (!parallel)
        {
            measure(
                "scalar", iterations, expected, [&] { return call(ex::seq); });
            measure(
                "simd", iterations, expected, [&] { return call(ex::simd); });
        }
        else
        {
            auto const pool = ex::parallel_executor{};
            auto const fork =
                ex::experimental::shared_suspending_fork_join_executor{};
            measure("pool-scalar", iterations, expected,
                [&] { return call(ex::par.on(pool)); });
            measure("pool-simd", iterations, expected,
                [&] { return call(ex::par_simd.on(pool)); });
            measure("fork-scalar", iterations, expected,
                [&] { return call(ex::par.on(fork)); });
            measure("fork-simd", iterations, expected,
                [&] { return call(ex::par_simd.on(fork)); });
        }
        std::cout << '\n';
    }
}

int hpx_main(hpx::program_options::variables_map& options)
{
    auto const n = options["size"].as<std::size_t>();
    auto const iterations = options["iterations"].as<int>();
    auto const parallel = options.count("parallel") != 0;
    if (n < 32 || n > (1u << 28) || iterations <= 0)
        std::abort();
    std::cout << "bits,left-size,workload,median-us\n";
    run<std::int32_t>(n, iterations, parallel);
    run<std::int64_t>(n, iterations, parallel);
    return hpx::finalize();
}

int main(int argc, char** argv)
{
    namespace po = hpx::program_options;
    po::options_description options("Includes benchmark");
    options.add_options()("size",
        po::value<std::size_t>()->default_value(65536),
        "left input length")("iterations", po::value<int>()->default_value(20),
        "iterations per sample")("parallel", "run both parallel executors");
    hpx::init_params params;
    params.desc_cmdline = options;
    return hpx::init(argc, argv, params);
}
