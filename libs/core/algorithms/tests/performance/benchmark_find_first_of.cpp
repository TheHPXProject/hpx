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

template <typename T, typename Policy>
void run(Policy policy, std::string_view executor, std::string_view policy_name,
    int max_size, int repeats)
{
    for (int size : {128, 65536, 4194304})
    {
        if (size > max_size)
            continue;
        auto measure = [&](std::string_view workload, int pos, auto const& keys,
                           std::vector<T>& data) {
            auto const expected = std::find_first_of(
                data.begin(), data.end(), keys.begin(), keys.end());
            auto call = [&] {
                return hpx::find_first_of(
                    policy, data.begin(), data.end(), keys.begin(), keys.end());
            };
            if (call() != expected)
                std::abort();
            std::array<double, 5> samples;
            for (auto& x : samples)
            {
                auto const start = std::chrono::steady_clock::now();
                for (int i = 0; i != repeats; ++i)
                {
                    auto result = call();
#if defined(__GNUC__) || defined(__clang__)
                    asm volatile("" : : "g"(&result) : "memory");
#endif
                    if (result != expected)
                        std::abort();
                }
                x = std::chrono::duration<double, std::nano>(
                        std::chrono::steady_clock::now() - start)
                        .count() /
                    repeats;
            }
            std::sort(samples.begin(), samples.end());
            std::cout << executor << ',' << policy_name << ',' << workload
                      << ',' << sizeof(T) * 8 << ',' << size << ','
                      << keys.size() << ',' << pos << ',' << samples[2] << ','
                      << samples.back() - samples.front() << '\n';
        };
        for (int count : {1, 2, 3, 4, 5})
            for (int pos : {-1, 0, 11, size - 1})
            {
                std::vector<T> data(size, T{1}), keys(count, T{2});
                if (pos >= 0)
                    data[pos] = T{2};
                measure("original", pos, keys, data);
            }

        std::array<T, 4> const distinct{{T{2}, T{3}, T{4}, T{5}}};
        for (int pos : {size / 2, size - 1})
        {
            std::vector<T> data(size, T{1});
            data[pos] = distinct[2];
            std::array<T, 3> const third{
                {distinct[0], distinct[1], distinct[2]}};
            measure("third-only", pos, third, data);
            data[pos] = distinct[3];
            measure("fourth-only", pos, distinct, data);
        }
    }
}
int hpx_main(hpx::program_options::variables_map& options)
{
    auto const size = options["max-size"].as<int>();
    auto const repeats = options["iterations"].as<int>();
    if (size < 128 || repeats < 1)
        std::abort();
    auto test = [&](auto policy, std::string_view executor,
                    std::string_view name) {
        run<std::int8_t>(policy, executor, name, size, repeats);
        run<std::int16_t>(policy, executor, name, size, repeats);
        run<std::int32_t>(policy, executor, name, size, repeats);
        run<std::int64_t>(policy, executor, name, size, repeats);
    };
    namespace ex = hpx::execution;
    std::cout << "executor,policy,workload,bits,size,needles,result,median-ns,"
                 "spread-ns\n";
    if (options.count("parallel"))
    {
        auto test_executor = [&](auto executor, std::string_view name) {
            test(ex::par.on(executor), name, "par");
            test(ex::par_simd.on(executor), name, "par_simd");
        };
        test_executor(ex::parallel_executor{}, "parallel_executor");
        test_executor(ex::experimental::shared_suspending_fork_join_executor{},
            "shared_suspending_fork_join_executor");
    }
    else
    {
        test(ex::seq, "single-worker", "seq");
        test(ex::simd, "single-worker", "simd");
    }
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
