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
#include <vector>

template <typename T, typename Policy>
void run(Policy policy, int max_size, int repeats)
{
    for (int size : {128, 65536, 4194304})
    {
        if (size > max_size)
            continue;
        for (int count : {1, 2, 3, 4, 5})
            for (int pos : {-1, 0, 11, size - 1})
            {
                std::vector<T> data(size, T{1}), keys(count, T{2});
                if (pos >= 0)
                    data[pos] = T{2};
                auto const expected = std::find_first_of(
                    data.begin(), data.end(), keys.begin(), keys.end());
                auto call = [&] {
                    return hpx::find_first_of(policy, data.begin(), data.end(),
                        keys.begin(), keys.end());
                };
                if (call() != expected)
                    std::abort();
                int const reps = repeats;
                std::array<double, 5> samples;
                for (auto& x : samples)
                {
                    auto const start = std::chrono::steady_clock::now();
                    for (int i = 0; i != reps; ++i)
                    {
                        auto result = call();
#if defined(__GNUC__) || defined(__clang__)
                        asm volatile("" : : "g"(result.base()) : "memory");
#endif
                        if (result != expected)
                            std::abort();
                    }
                    x = std::chrono::duration<double, std::nano>(
                            std::chrono::steady_clock::now() - start)
                            .count() /
                        reps;
                }
                std::sort(samples.begin(), samples.end());
                std::cout << sizeof(T) * 8 << ',' << size << ',' << count << ','
                          << pos << ',' << samples[2] << ','
                          << samples.back() - samples.front() << '\n';
            }
    }
}
int hpx_main(hpx::program_options::variables_map& options)
{
    auto const size = options["max-size"].as<int>();
    auto const repeats = options["iterations"].as<int>();
    if (size < 128 || repeats < 1)
        std::abort();
    auto test = [&](auto policy) {
        run<std::int8_t>(policy, size, repeats);
        run<std::int16_t>(policy, size, repeats);
        run<std::int32_t>(policy, size, repeats);
        run<std::int64_t>(policy, size, repeats);
    };
    namespace ex = hpx::execution;
    std::cout << "bits,size,needles,result,median-ns,spread-ns\n";
    if (options.count("parallel"))
    {
        std::cout << "parallel_executor\n";
        test(ex::par_simd.on(ex::parallel_executor{}));
        std::cout << "shared_suspending_fork_join_executor\n";
        test(ex::par_simd.on(
            ex::experimental::shared_suspending_fork_join_executor{}));
    }
    else
        test(ex::simd);
    return hpx::finalize();
}

int main(int argc, char** argv)
{
    namespace po = hpx::program_options;
    po::options_description options("Find first of benchmark");
    options.add_options()("max-size", po::value<int>()->default_value(65536),
        "maximum haystack length")("iterations",
        po::value<int>()->default_value(20),
        "calls per sample")("parallel", "measure both parallel executors");
    hpx::init_params params;
    params.desc_cmdline = options;
    return hpx::init(argc, argv, params);
}
