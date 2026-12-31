//  Copyright (c) 2026 praykaria31
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <vector>

namespace ex = hpx::execution;
namespace traits = hpx::parallel::traits;

template <bool Vector, typename T>
T const* skip(T const* first, T const* last, T key)
{
    using pack = traits::datapar_pack_t<
        traits::policy_datapar_packs_t<decltype(ex::simd)>, T>;
    constexpr auto width =
        static_cast<std::ptrdiff_t>(traits::vector_pack_size_v<pack>);
    if (last - first < width)
        return first + 1;

    if constexpr (Vector)
    {
        auto const block = traits::vector_pack_load<pack, T>::unaligned(first);
        int const lane = traits::find_first_of(!(block < pack(key)));
        return first + (lane == -1 ? width : lane);
    }
    else
    {
        return first + (first[width - 1] < key ? width : 1);
    }
}

template <bool Vector, typename T, bool Guarded = false>
T* intersect(T const* a, T const* ae, T const* b, T const* be, T* out)
{
    if constexpr (Guarded)
    {
        using pack = traits::datapar_pack_t<
            traits::policy_datapar_packs_t<decltype(ex::simd)>, T>;
        return hpx::parallel::detail::guarded_set_intersection<pack, false>(
            a, ae, b, be, out)
            .out;
    }
    while (a != ae && b != be)
    {
        if (*a < *b)
            a = skip<Vector>(a, ae, *b);
        else if (*b < *a)
            b = skip<Vector>(b, be, *a);
        else
        {
            *out++ = *a++;
            ++b;
        }
    }
    return out;
}

// Use the same chunk bounds and result assembly for the benchmark controls.
template <bool Vector, bool Guarded>
struct intersection_control
{
    static std::size_t max_results(std::size_t left, std::size_t right)
    {
        return (std::min) (left, right);
    }

    template <typename T, typename Comp, typename Proj1, typename Proj2>
    T* operator()(
        T* a, T* ae, T* b, T* be, T* out, Comp&&, Proj1&&, Proj2&&) const
    {
        return intersect<Vector, T, Guarded>(a, ae, b, be, out);
    }
};

template <bool Vector, bool Guarded = false, typename Policy, typename T>
T* intersect_parallel(Policy policy, T* a, T* ae, T* b, T* be, T* out)
{
    return hpx::parallel::detail::set_operation<
        intersection_control<Vector, Guarded>>(policy, a, ae, b, be, out,
        hpx::parallel::detail::less{}, hpx::identity_v, hpx::identity_v)
        .out;
}

template <typename T, typename F>
void measure(char const* label, int iterations, std::vector<T>& out,
    std::vector<T> const& expected, F&& call)
{
    auto validate = [&](T const* end) {
        if (end - out.data() != static_cast<std::ptrdiff_t>(expected.size()) ||
            !std::equal(expected.begin(), expected.end(), out.begin()))
            std::abort();
    };
    // Generated keys are nonnegative and below 4 * n, with n <= 2^28.
    std::fill(out.begin(), out.end(), T{-1});
    validate(call());
    std::vector<double> samples;
    for (int round = 0; round != 5; ++round)
    {
        auto const start = std::chrono::steady_clock::now();
        T const* end = nullptr;
        for (int i = 0; i != iterations; ++i)
        {
            end = call();
#if defined(__GNUC__) || defined(__clang__)
            asm volatile("" : : "g"(end) : "memory");
#endif
        }
        auto const elapsed = std::chrono::steady_clock::now() - start;
        validate(end);
        samples.push_back(
            std::chrono::duration<double, std::micro>(elapsed).count() /
            iterations);
    }
    std::sort(samples.begin(), samples.end());
    std::cout << ',' << label << '=' << samples[2];
}

template <typename T>
void run(std::size_t n, int iterations, bool parallel)
{
    using pack = traits::datapar_pack_t<
        traits::policy_datapar_packs_t<decltype(ex::simd)>, T>;
    for (std::string_view workload : {"sparse", "interleaved", "overlap",
             "duplicates", "clustered", "skewed"})
    {
        std::vector<T> a(n), b(workload == "skewed" ? n / 32 : n);
        for (std::size_t i = 0; i != a.size(); ++i)
            a[i] = static_cast<T>(workload == "duplicates" ? i / 24 : 2 * i);
        for (std::size_t i = 0; i != b.size(); ++i)
        {
            std::size_t key = 2 * i;
            if (workload == "sparse")
                key = 2 * n - n / 128 + 2 * i;
            else if (workload == "interleaved")
                ++key;
            else if (workload == "duplicates")
                key = i / 36;
            else if (workload == "clustered")
                key = 128 * (i / 64) + i % 64;
            else if (workload == "skewed")
                key = 64 * i;
            b[i] = static_cast<T>(key);
        }

        std::vector<T> expected((std::min) (a.size(), b.size()));
        expected.erase(std::set_intersection(a.begin(), a.end(), b.begin(),
                           b.end(), expected.begin()),
            expected.end());
        std::vector<T> out((std::min) (a.size(), b.size()));
        auto ae = a.data() + a.size();
        auto be = b.data() + b.size();
        auto const dest = out.data();
        auto hpx_call = [&](auto policy) {
            return hpx::set_intersection(
                policy, a.data(), ae, b.data(), be, dest);
        };

        std::cout << sizeof(T) * 8 << ','
                  << traits::vector_pack_size_v<pack> << ',' << n << ','
                  << workload;
        if (!parallel)
        {
            measure("scalar", iterations, out, expected,
                [&] { return hpx_call(ex::seq); });
            measure("endpoint", iterations, out, expected, [&] {
                return intersect<false>(a.data(), ae, b.data(), be, dest);
            });
            measure("unguarded", iterations, out, expected, [&] {
                return intersect<true>(a.data(), ae, b.data(), be, dest);
            });
            measure("guarded-endpoint", iterations, out, expected, [&] {
                return intersect<false, T, true>(
                    a.data(), ae, b.data(), be, dest);
            });
            measure("guarded", iterations, out, expected,
                [&] { return hpx_call(ex::simd); });
        }
        else
        {
            auto const pool = ex::parallel_executor{};
            auto const fork =
                ex::experimental::shared_suspending_fork_join_executor{};
            measure("pool-scalar", iterations, out, expected,
                [&] { return hpx_call(ex::par.on(pool)); });
            measure("pool-endpoint", iterations, out, expected, [&] {
                return intersect_parallel<false>(
                    ex::par.on(pool), a.data(), ae, b.data(), be, dest);
            });
            measure("pool-unguarded", iterations, out, expected, [&] {
                return intersect_parallel<true>(
                    ex::par.on(pool), a.data(), ae, b.data(), be, dest);
            });
            measure("pool-guarded-endpoint", iterations, out, expected, [&] {
                return intersect_parallel<false, true>(
                    ex::par.on(pool), a.data(), ae, b.data(), be, dest);
            });
            measure("pool-guarded", iterations, out, expected,
                [&] { return hpx_call(ex::par_simd.on(pool)); });
            measure("fork-scalar", iterations, out, expected,
                [&] { return hpx_call(ex::par.on(fork)); });
            measure("fork-endpoint", iterations, out, expected, [&] {
                return intersect_parallel<false>(
                    ex::par.on(fork), a.data(), ae, b.data(), be, dest);
            });
            measure("fork-unguarded", iterations, out, expected, [&] {
                return intersect_parallel<true>(
                    ex::par.on(fork), a.data(), ae, b.data(), be, dest);
            });
            measure("fork-guarded-endpoint", iterations, out, expected, [&] {
                return intersect_parallel<false, true>(
                    ex::par.on(fork), a.data(), ae, b.data(), be, dest);
            });
            measure("fork-guarded", iterations, out, expected,
                [&] { return hpx_call(ex::par_simd.on(fork)); });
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
    std::cout << "bits,lanes,left-size,workload,median-us" << '\n';
    run<std::int32_t>(n, iterations, parallel);
    run<std::int64_t>(n, iterations, parallel);
    return hpx::finalize();
}

int main(int argc, char** argv)
{
    namespace po = hpx::program_options;
    po::options_description options("Intersection benchmark");
    options.add_options()("size",
        po::value<std::size_t>()->default_value(65536),
        "left input length")("iterations", po::value<int>()->default_value(20),
        "iterations per sample")("parallel", "run both parallel executors");
    hpx::init_params params;
    params.desc_cmdline = options;
    return hpx::init(argc, argv, params);
}
