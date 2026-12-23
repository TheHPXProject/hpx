//  Copyright (c) 2021 Akhil J Nair
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>
#include <hpx/program_options.hpp>

#include <array>
#include <cstddef>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <string>
#include <vector>

//#define OUTPUT_TO_CSV

enum class ALGORITHM
{
    EXCLUSIVE_SCAN,
    INCLUSIVE_SCAN,
    TRANSFORM_EXCLUSIVE_SCAN,
    TRANSFORM_INCLUSIVE_SCAN,
    COPY_IF,
    UNIQUE_COPY
};

constexpr char const* algorithm_names[] = {"exclusive_scan", "inclusive_scan",
    "transform_exclusive_scan", "transform_inclusive_scan", "copy_if",
    "unique_copy"};

// the parallel runs use par (and par_simd) on exec; algorithm is one of
// algorithm_names or "all"; the sizes double from start up to till
template <typename Executor>
void measureScanAlgorithms(Executor const& exec, std::string const& algorithm,
    std::size_t const start, std::size_t const till, int const iterations)
{
    auto const par_policy = hpx::execution::par.on(exec);
#if defined(HPX_HAVE_DATAPAR)
    auto const par_simd_policy = hpx::execution::par_simd.on(exec);
#endif

#if defined(OUTPUT_TO_CSV)
    std::map<ALGORITHM, std::string> filenames = {
        {ALGORITHM::EXCLUSIVE_SCAN, "exclusiveScanCompare.csv"},
        {ALGORITHM::INCLUSIVE_SCAN, "inclusiveScanCompare.csv"},
        {ALGORITHM::TRANSFORM_EXCLUSIVE_SCAN,
            "transformExclusiveScanCompare.csv"},
        {ALGORITHM::TRANSFORM_INCLUSIVE_SCAN,
            "transformInclusiveScanCompare.csv"},
        {ALGORITHM::COPY_IF, "copyIfCompare.csv"},
        {ALGORITHM::UNIQUE_COPY, "uniqueCopyCompare.csv"},
    };
#endif

    for (int alg = (int) ALGORITHM::EXCLUSIVE_SCAN;
        alg <= (int) ALGORITHM::UNIQUE_COPY; alg++)
    {
        if (algorithm != "all" && algorithm != algorithm_names[alg])
        {
            continue;
        }

        auto const NUM_ITERATIONS = iterations;

#if defined(OUTPUT_TO_CSV)
#if defined(HPX_HAVE_DATAPAR)
        std::vector<std::array<double, 5>> data;
#else
        std::vector<std::array<double, 3>> data;
#endif
#endif

        for (std::size_t s = start; s <= till; s *= 2)
        {
            // values whose sums stay small: 1, -1, 2, -2, 3, -3, 4, -4 over
            // and over, so that every prefix sum lies between 0 and 4 and
            // the scans of any input size don't overflow an int
            std::vector<int> arr(s);
            for (std::size_t i = 0; i != s; ++i)
            {
                int const v = static_cast<int>(i % 8 / 2) + 1;
                arr[i] = (i % 2 == 0) ? v : -v;
            }

            double seqTime = 0;
            double parTime = 0;

            for (int i = 0; i < NUM_ITERATIONS + 5; i++)
            {
                std::vector<int> res(s);
                auto t1 = std::chrono::high_resolution_clock::now();

                switch ((ALGORITHM) alg)
                {
                case ALGORITHM::INCLUSIVE_SCAN:
                    hpx::inclusive_scan(arr.begin(), arr.end(), res.begin(),
                        std::plus<int>(), 0);
                    break;
                case ALGORITHM::EXCLUSIVE_SCAN:
                    hpx::exclusive_scan(arr.begin(), arr.end(), res.begin(), 10,
                        std::plus<int>{});
                    break;
                case ALGORITHM::TRANSFORM_EXCLUSIVE_SCAN:
                    hpx::transform_exclusive_scan(arr.begin(), arr.end(),
                        res.begin(), 10, std::plus<int>{},
                        [](int x) { return x * 10; });
                    break;
                case ALGORITHM::TRANSFORM_INCLUSIVE_SCAN:
                    hpx::transform_inclusive_scan(
                        arr.begin(), arr.end(), res.begin(), std::plus<int>{},
                        [](int x) { return x * 10; }, 10);
                    break;
                case ALGORITHM::COPY_IF:
                    hpx::copy_if(arr.begin(), arr.end(), res.begin(),
                        [](int x) { return (x % 2) != 0; });
                    break;
                case ALGORITHM::UNIQUE_COPY:
                    hpx::unique_copy(arr.begin(), arr.end(), res.begin(),
                        std::equal_to<int>{});
                    break;
                };
                auto end1 = std::chrono::high_resolution_clock::now();

                // don't consider first 5 iterations
                if (i < 5)
                {
                    continue;
                }

                std::chrono::duration<double> time_span1 =
                    std::chrono::duration_cast<std::chrono::duration<double>>(
                        end1 - t1);

                seqTime += time_span1.count();
            }

            for (int i = 0; i < NUM_ITERATIONS + 5; i++)
            {
                std::vector<int> res1(s);
                auto t2 = std::chrono::high_resolution_clock::now();
                switch ((ALGORITHM) alg)
                {
                case ALGORITHM::INCLUSIVE_SCAN:
                    hpx::inclusive_scan(par_policy, arr.begin(), arr.end(),
                        res1.begin(), std::plus<int>(), 0);
                    break;
                case ALGORITHM::EXCLUSIVE_SCAN:
                    hpx::exclusive_scan(par_policy, arr.begin(), arr.end(),
                        res1.begin(), 10, std::plus<int>{});
                    break;
                case ALGORITHM::TRANSFORM_EXCLUSIVE_SCAN:
                    hpx::transform_exclusive_scan(par_policy, arr.begin(),
                        arr.end(), res1.begin(), 10, std::plus<int>{},
                        [](int x) { return x * 10; });
                    break;
                case ALGORITHM::TRANSFORM_INCLUSIVE_SCAN:
                    hpx::transform_inclusive_scan(
                        par_policy, arr.begin(), arr.end(), res1.begin(),
                        std::plus<int>{}, [](int x) { return x * 10; }, 10);
                    break;
                case ALGORITHM::COPY_IF:
                    hpx::copy_if(par_policy, arr.begin(), arr.end(),
                        res1.begin(), [](int x) { return (x % 2) != 0; });
                    break;
                case ALGORITHM::UNIQUE_COPY:
                    hpx::unique_copy(par_policy, arr.begin(), arr.end(),
                        res1.begin(), std::equal_to<int>{});
                    break;
                };
                auto end2 = std::chrono::high_resolution_clock::now();

                // don't consider first 5 iterations
                if (i < 5)
                {
                    continue;
                }

                std::chrono::duration<double> time_span2 =
                    std::chrono::duration_cast<std::chrono::duration<double>>(
                        end2 - t2);

                parTime += time_span2.count();
            }

#if defined(HPX_HAVE_DATAPAR)
            double simdTime = 0;
            double parSimdTime = 0;

            if (alg == (int) ALGORITHM::INCLUSIVE_SCAN ||
                alg == (int) ALGORITHM::EXCLUSIVE_SCAN)
            {
                for (int i = 0; i < NUM_ITERATIONS + 5; i++)
                {
                    std::vector<int> res2(s);
                    auto t3 = std::chrono::high_resolution_clock::now();
                    switch ((ALGORITHM) alg)
                    {
                    case ALGORITHM::INCLUSIVE_SCAN:
                        hpx::inclusive_scan(hpx::execution::simd, arr.begin(),
                            arr.end(), res2.begin(), std::plus<int>(), 0);
                        break;
                    case ALGORITHM::EXCLUSIVE_SCAN:
                        hpx::exclusive_scan(hpx::execution::simd, arr.begin(),
                            arr.end(), res2.begin(), 10, std::plus<int>{});
                        break;
                    default:
                        break;
                    };
                    auto end3 = std::chrono::high_resolution_clock::now();

                    // don't consider first 5 iterations
                    if (i < 5)
                    {
                        continue;
                    }

                    std::chrono::duration<double> time_span3 =
                        std::chrono::duration_cast<
                            std::chrono::duration<double>>(end3 - t3);

                    simdTime += time_span3.count();
                }

                for (int i = 0; i < NUM_ITERATIONS + 5; i++)
                {
                    std::vector<int> res3(s);
                    auto t4 = std::chrono::high_resolution_clock::now();
                    switch ((ALGORITHM) alg)
                    {
                    case ALGORITHM::INCLUSIVE_SCAN:
                        hpx::inclusive_scan(par_simd_policy, arr.begin(),
                            arr.end(), res3.begin(), std::plus<int>(), 0);
                        break;
                    case ALGORITHM::EXCLUSIVE_SCAN:
                        hpx::exclusive_scan(par_simd_policy, arr.begin(),
                            arr.end(), res3.begin(), 10, std::plus<int>{});
                        break;
                    default:
                        break;
                    };
                    auto end4 = std::chrono::high_resolution_clock::now();

                    // don't consider first 5 iterations
                    if (i < 5)
                    {
                        continue;
                    }

                    std::chrono::duration<double> time_span4 =
                        std::chrono::duration_cast<
                            std::chrono::duration<double>>(end4 - t4);

                    parSimdTime += time_span4.count();
                }

                simdTime /= NUM_ITERATIONS;
                parSimdTime /= NUM_ITERATIONS;
            }
#endif

            seqTime /= NUM_ITERATIONS;
            parTime /= NUM_ITERATIONS;

#if defined(OUTPUT_TO_CSV)
#if defined(HPX_HAVE_DATAPAR)
            data.push_back(std::array<double, 5>{
                (double) s, seqTime, parTime, simdTime, parSimdTime});
#else
            data.push_back(std::array<double, 3>{(double) s, seqTime, parTime});
#endif
#else
            std::cout << "N : " << s << '\n';
            std::cout << "SEQ: " << seqTime << '\n';
            std::cout << "PAR: " << parTime << '\n';
#if defined(HPX_HAVE_DATAPAR)
            if (simdTime > 0)
            {
                std::cout << "SIMD: " << simdTime << '\n';
                std::cout << "PAR_SIMD: " << parSimdTime << '\n';
            }
#endif
            std::cout << "\n";
#endif
        }

#if defined(OUTPUT_TO_CSV)
        std::ofstream outputFile(filenames[(ALGORITHM) alg]);
        for (auto& d : data)
        {
#if defined(HPX_HAVE_DATAPAR)
            outputFile << d[0] << "," << d[1] << "," << d[2] << "," << d[3]
                       << "," << d[4] << "\n";
#else
            outputFile << d[0] << "," << d[1] << "," << d[2] << "\n";
#endif
        }
#endif
    }
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    auto const executor = vm["executor"].as<std::string>();
    auto const algorithm = vm["algorithm"].as<std::string>();
    auto const start = vm["start"].as<std::size_t>();
    auto const till = vm["till"].as<std::size_t>();
    auto const iterations = vm["iterations"].as<int>();

    if (start == 0 || till < start || iterations <= 0)
    {
        std::cerr << "start and iterations have to be positive, and till "
                     "no smaller than start\n";
        hpx::local::finalize();
        return EXIT_FAILURE;
    }

    if (executor == "parallel")
    {
        measureScanAlgorithms(hpx::execution::parallel_executor(), algorithm,
            start, till, iterations);
    }
    else if (executor == "fork_join")
    {
        hpx::execution::experimental::fork_join_executor const exec;
        measureScanAlgorithms(exec, algorithm, start, till, iterations);
    }
    else if (executor == "suspending_fork_join")
    {
        hpx::execution::experimental::suspending_fork_join_executor const exec;
        measureScanAlgorithms(exec, algorithm, start, till, iterations);
    }
    else
    {
        std::cerr << "unknown executor: " << executor << '\n';
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    using hpx::program_options::value;
    hpx::program_options::options_description desc_commandline(
        "usage: benchmark_scan_algorithms [options]");
    // clang-format off
    desc_commandline.add_options()
        ("executor", value<std::string>()->default_value("parallel"),
            "the executor of the parallel runs (parallel, fork_join, "
            "suspending_fork_join)")
        ("algorithm", value<std::string>()->default_value("all"),
            "the algorithm to measure (exclusive_scan, inclusive_scan, "
            "transform_exclusive_scan, transform_inclusive_scan, copy_if, "
            "unique_copy, all)")
        ("start", value<std::size_t>()->default_value(32),
            "the smallest number of elements")
        ("till", value<std::size_t>()->default_value(1024),
            "the largest number of elements (the sizes double from start)")
        ("iterations", value<int>()->default_value(5),
            "the number of timed runs of each case, after 5 untimed ones");
    // clang-format on

    std::vector<std::string> cfg;
    cfg.push_back("hpx.os_threads=all");
    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    // Initialize and run HPX.
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
