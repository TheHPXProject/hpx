//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Compares hpx::sort (sequential and parallel) with std::sort for several
// element types, comparators and input distributions. Every timed run first
// restores the unsorted input; the "copy" entries measure that restore alone
// so it can be subtracted.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <random>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

    struct record
    {
        std::uint64_t key;
        std::uint64_t payload[3];
    };

    template <typename T>
    T make_value(std::uint64_t key)
    {
        if constexpr (std::is_same_v<T, record>)
            return record{key, {key, key, key}};
        else if constexpr (std::is_same_v<T, std::string>)
            return std::to_string(key);
        else if constexpr (std::is_floating_point_v<T>)
            return static_cast<T>(static_cast<double>(key) / 1024.0 - 1e12);
        else
            return static_cast<T>(key);
    }

    // uniform:   keys uniform over the full range
    // narrow:    1000 distinct keys
    // sorted:    uniform keys in the order of the comparison
    // reversed:  uniform keys in the reverse order of the comparison
    // nearly:    sorted, with 1% of the elements swapped
    std::vector<std::string> const known_distributions = {
        "uniform", "narrow", "sorted", "reversed", "nearly"};

    template <typename T, typename Comp>
    std::vector<T> make_input(std::string const& distribution, std::size_t n,
        std::mt19937_64& gen, Comp const& comp)
    {
        std::vector<T> v;
        v.reserve(n);
        for (std::size_t i = 0; i != n; ++i)
        {
            std::uint64_t key = gen();
            if (distribution == "narrow")
                key %= 1000;
            v.push_back(make_value<T>(key));
        }
        // ordered by the comparison itself (numeric order of the keys isn't
        // the order of their strings or of slow_less)
        if (distribution == "sorted" || distribution == "reversed" ||
            distribution == "nearly")
        {
            std::sort(v.begin(), v.end(), comp);
        }
        if (distribution == "reversed")
            std::reverse(v.begin(), v.end());
        if (distribution == "nearly" && n > 1)
        {
            for (std::size_t i = 0; i != n / 100; ++i)
                std::swap(v[gen() % n], v[gen() % n]);
        }
        return v;
    }

    // an expensive key for an expensive comparison: rounds of a
    // multiply-xorshift mix (a bijection, so the order is a strict weak one)
    std::uint64_t slow_mix(std::uint64_t x) noexcept
    {
        for (int i = 0; i != 64; ++i)
        {
            x ^= x >> 31;
            x *= 0x9e3779b97f4a7c15ULL;
        }
        return x;
    }

    struct slow_less
    {
        bool operator()(std::uint64_t a, std::uint64_t b) const noexcept
        {
            return slow_mix(a) < slow_mix(b);
        }
    };

    // the run time of one call of slow_less, measured on this core
    std::chrono::nanoseconds measure_slow_less()
    {
        constexpr std::size_t calls = 100000;
        std::uint64_t sink = 0;
        // slow_mix(0) is 0, so comparing against sink (0 at the start) was
        // always false and GCC folded the loop away (0 ns): compare with an
        // operand that changes every call; the volatile store keeps the calls
        // between the two clock reads
        std::uint64_t volatile keep = 0;
        auto const start = std::chrono::steady_clock::now();
        for (std::size_t i = 0; i != calls; ++i)
        {
            sink += slow_less{}(i, i + sink + 1) ? 1 : 0;
            keep = sink;
        }
        auto const elapsed = std::chrono::steady_clock::now() - start;
        (void) keep;
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
            elapsed / calls);
    }

    // par_policy is the policy of the parallel sort
    template <typename T, typename Comp,
        typename ParPolicy = hpx::execution::parallel_policy>
    void bench_type(std::string const& type_name, Comp comp, std::size_t n,
        int test_count, std::vector<std::string> const& distributions,
        std::mt19937_64& gen, ParPolicy const& par_policy = ParPolicy())
    {
        for (auto const& distribution : distributions)
        {
            std::vector<T> const input =
                make_input<T>(distribution, n, gen, comp);
            std::vector<T> data = input;
            std::string const name = type_name + " " + distribution;

            hpx::util::perftests_report(
                name + " copy", "seq", test_count, [&] { data = input; });

            hpx::util::perftests_report(
                name + " std::sort", "seq", test_count, [&] {
                    data = input;
                    std::sort(data.begin(), data.end(), comp);
                });
            hpx::util::perftests_report(name + " sort", "seq", test_count, [&] {
                data = input;
                hpx::sort(hpx::execution::seq, data.begin(), data.end(), comp);
            });
            hpx::util::perftests_report(name + " sort", "par", test_count, [&] {
                data = input;
                hpx::sort(par_policy, data.begin(), data.end(), comp);
            });
        }
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    int const test_count = vm["test_count"].as<int>();
    std::size_t const n = vm["vector_size"].as<std::size_t>();
    std::string const distribution = vm["distribution"].as<std::string>();

    if (test_count <= 0)
    {
        std::cerr << "test_count must be positive\n";
        hpx::local::finalize();
        return -1;
    }

    std::vector<std::string> distributions;
    if (distribution == "all")
    {
        distributions = known_distributions;
    }
    else if (std::find(known_distributions.begin(), known_distributions.end(),
                 distribution) != known_distributions.end())
    {
        distributions = {distribution};
    }
    else
    {
        std::cerr << "unknown distribution: " << distribution << "\n";
        hpx::local::finalize();
        return -1;
    }

    hpx::util::perftests_init(vm, "benchmark_sort");

    std::mt19937_64 gen(vm["seed"].as<unsigned int>());

    // radix sort paths
    bench_type<std::uint32_t>(
        "uint32", std::less<>(), n, test_count, distributions, gen);
    bench_type<std::int64_t>(
        "int64 greater", std::greater<>(), n, test_count, distributions, gen);
    bench_type<double>(
        "double", std::less<>(), n, test_count, distributions, gen);

    // comparison-based paths
    bench_type<std::uint64_t>(
        "uint64 lambda", [](auto a, auto b) { return a < b; }, n, test_count,
        distributions, gen);
    bench_type<record>(
        "record",
        [](record const& a, record const& b) { return a.key < b.key; }, n,
        test_count, distributions, gen);
    bench_type<std::string>(
        "string", std::less<>(), n, test_count, distributions, gen);

    // an expensive comparison, without and with its run time (see
    // hpx::timed_task): only with the run time can the sort choose its cores
    // from the work of the comparisons, and only with parameters that use
    // the run time (the default parameters of par do only with
    // HPX_WITH_TASK_SIZE_DEFAULT_PARAMETERS)
    if (vm.count("slow_comparison"))
    {
        auto const slow_time = measure_slow_less();
        std::cout << "slow comparison: " << slow_time.count() << " ns\n";
        auto const timed_par = hpx::execution::par.with(
            hpx::execution::experimental::task_size_chunk_size());
        bench_type<std::uint64_t>("uint64 slow", slow_less{}, n, test_count,
            distributions, gen, timed_par);
        bench_type<std::uint64_t>("uint64 slow timed",
            hpx::timed_task(slow_less{}, slow_time), n, test_count,
            distributions, gen, timed_par);
    }

    hpx::util::perftests_print_times();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;

    options_description cmdline("usage: " HPX_APPLICATION_STRING " [options]");

    // clang-format off
    cmdline.add_options()
        ("test_count", value<int>()->default_value(10),
            "number of runs to be averaged")
        ("vector_size", value<std::size_t>()->default_value(1000000),
            "number of elements to sort")
        ("distribution", value<std::string>()->default_value("all"),
            "key distribution: uniform, narrow, sorted, reversed, nearly or "
            "all")
        ("seed", value<unsigned int>()->default_value(42),
            "random number generator seed")
        ("slow_comparison",
            "also sort with an expensive comparison, without and with its "
            "run time (hpx::timed_task)")
        ;
    // clang-format on

    hpx::util::perftests_cfg(cmdline);
    hpx::local::init_params init_args;
    init_args.desc_cmdline = cmdline;
    init_args.cfg = {"hpx.os_threads=all"};

    return hpx::local::init(hpx_main, argc, argv, init_args);
}
#endif
