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
#include <limits>
#include <random>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace ex = hpx::execution;
namespace traits = hpx::parallel::traits;

template <bool Vector, int Threshold, typename T>
T const* skip(T const* first, T const* last, T key)
{
    for (int n = 1; n < Threshold; ++n)
    {
        ++first;
        if (first == last || !(*first < key))
            return first;
    }

    using pack = traits::datapar_pack_t<
        traits::policy_datapar_packs_t<decltype(ex::simd)>, T>;
    constexpr auto width =
        static_cast<std::ptrdiff_t>(traits::vector_pack_size_v<pack>);
    for (++first; first != last && *first < key;)
    {
        if (last - first >= width)
        {
            if (first[width - 1] < key)
            {
                first += width;
                continue;
            }
            if constexpr (Vector && width > 2)
            {
                if (first[1] < key)
                {
                    auto const block =
                        traits::vector_pack_load<pack, T>::unaligned(first);
                    return first + traits::find_first_of(!(block < pack(key)));
                }
            }
        }
        ++first;
    }
    return first;
}

template <bool Vector, int Threshold, typename T>
T* intersect(T const* a, T const* ae, T const* b, T const* be, T* out)
{
    if constexpr (Threshold == 0)
    {
        auto const left = ae - a;
        auto const right = be - b;
        if ((std::max) (left, right) / 16 < (std::min) (left, right))
        {
            return hpx::parallel::detail::sequential_set_intersection(a, ae, b,
                be, out, hpx::parallel::detail::less{}, hpx::identity_v,
                hpx::identity_v)
                .out;
        }
        return intersect<false, 4>(a, ae, b, be, out);
    }
    else
    {
        while (a != ae && b != be)
        {
            if (*a < *b)
                a = skip<Vector, Threshold>(a, ae, *b);
            else if (*b < *a)
                b = skip<Vector, Threshold>(b, be, *a);
            else
            {
                *out++ = *a++;
                ++b;
            }
        }
        return out;
    }
}

// Use the same chunk bounds and result assembly for the benchmark controls.
template <bool Vector, int Threshold>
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
        return intersect<Vector, Threshold>(a, ae, b, be, out);
    }
};

template <bool Vector, int Threshold, typename Policy, typename T>
T* intersect_parallel(Policy policy, T* a, T* ae, T* b, T* be, T* out)
{
    return hpx::parallel::detail::set_operation<
        intersection_control<Vector, Threshold>>(policy, a, ae, b, be, out,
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
    std::fill(out.begin(), out.end(), (std::numeric_limits<T>::max)());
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
    for (std::string_view workload :
        {"sparse", "interleaved", "overlap", "duplicates", "clustered",
            "skewed", "random1", "random8", "random64"})
    {
        auto const ratio = workload == "skewed" ? 32u :
            workload == "random8"               ? 8u :
            workload == "random64"              ? 64u :
                                                  1u;
        std::vector<T> a(n), b((std::max) (std::size_t{1}, n / ratio));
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

        if (workload.starts_with("random"))
        {
            std::mt19937 generator(9213);
            auto random_key = [&] {
                return static_cast<T>(generator() % (4 * n));
            };
            std::generate(a.begin(), a.end(), random_key);
            std::generate(b.begin(), b.end(), random_key);
            std::sort(a.begin(), a.end());
            std::sort(b.begin(), b.end());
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
                  << workload << ','
                  << (std::is_signed_v<T> ? "signed" : "unsigned");
        auto measure_controls = [&]<typename Policy>(
                                    Policy policy, std::string_view prefix) {
            auto label = [&](std::string_view suffix) {
                return std::string(prefix) + std::string(suffix);
            };
            measure(label("merge").c_str(), iterations, out, expected,
                [&] { return hpx_call(policy); });
            auto control = [&]<bool Vector, int Threshold>(
                               std::string_view name) {
                measure(label(name).c_str(), iterations, out, expected, [&] {
                    if constexpr (hpx::is_parallel_execution_policy_v<Policy>)
                        return intersect_parallel<Vector, Threshold>(
                            policy, a.data(), ae, b.data(), be, dest);
                    else
                        return intersect<Vector, Threshold>(
                            a.data(), ae, b.data(), be, dest);
                });
            };
            control.template operator()<false, 4>("scalar4");
            control.template operator()<true, 4>("simd4");
            control.template operator()<false, 8>("scalar8");
            control.template operator()<true, 8>("simd8");
            control.template operator()<false, 0>("scalar-skew");
        };
        if (!parallel)
            measure_controls(ex::seq, "");
        else
        {
            measure_controls(ex::par.on(ex::parallel_executor{}), "pool-");
            measure_controls(
                ex::par.on(
                    ex::experimental::shared_suspending_fork_join_executor{}),
                "fork-");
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
    std::cout << "bits,lanes,left-size,workload,signedness,median-us" << '\n';
    run<std::int32_t>(n, iterations, parallel);
    run<std::int64_t>(n, iterations, parallel);
    run<std::uint32_t>(n, iterations, parallel);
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
