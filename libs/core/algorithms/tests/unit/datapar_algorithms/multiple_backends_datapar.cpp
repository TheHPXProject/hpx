//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The backends of one build (HPX_WITH_DATAPAR_BACKEND and
// HPX_WITH_DATAPAR_BACKENDS), each named by the policy: the functions passed to
// the algorithms see the packs of that backend only, and the results are the
// same whatever backend runs which of the algorithms. With a single backend
// this names the configured one.

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <functional>
#include <iterator>
#include <numeric>
#include <type_traits>
#include <vector>

namespace ex = hpx::execution;
namespace backends = hpx::execution::datapar_backend;
namespace traits = hpx::parallel::traits;

///////////////////////////////////////////////////////////////////////////////
// calls f with the tag of each backend of this build
template <typename F>
void for_each_backend(F&& f)
{
#if defined(HPX_HAVE_DATAPAR_EVE)
    f(backends::eve);
#endif
#if defined(HPX_HAVE_DATAPAR_STD_SIMD)
    f(backends::std_simd);
#endif
#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD)
    f(backends::std_experimental_simd);
#endif
#if defined(HPX_HAVE_DATAPAR_SVE)
    f(backends::sve);
#endif
#if defined(HPX_HAVE_DATAPAR_RVV)
    f(backends::rvv);
#endif
#if defined(HPX_HAVE_DATAPAR_EMULATION)
    f(backends::emulate);
#endif
}

///////////////////////////////////////////////////////////////////////////////
std::atomic<std::size_t> own_packs(0);
std::atomic<std::size_t> other_packs(0);

// counts the calls with packs of Backend and of other backends
template <typename Backend, typename V>
void record() noexcept
{
    if constexpr (traits::is_vector_pack_v<V> &&
        !traits::is_scalar_vector_pack_v<V>)
    {
        if constexpr (std::is_same_v<traits::vector_pack_backend_t<V>, Backend>)
            ++own_packs;
        else
            ++other_packs;
    }
}

template <typename Backend>
struct twice
{
    template <typename V>
    V operator()(V const& v) const
    {
        record<Backend, V>();
        return v + v;
    }
};

template <typename Backend>
struct sum
{
    template <typename V>
    V operator()(V const& lhs, V const& rhs) const
    {
        record<Backend, V>();
        return lhs + rhs;
    }
};

template <typename Backend, typename T>
struct equals
{
    T value;

    template <typename V>
    auto operator()(V const& v) const
    {
        record<Backend, V>();
        return v == V(value);
    }
};

template <typename Backend, typename T>
struct less_than
{
    T value;

    template <typename V>
    auto operator()(V const& v) const
    {
        record<Backend, V>();
        return v < V(value);
    }
};

// runs f, whose functions have to see packs, all of them of its backend
template <typename F>
void expect_own_packs(F&& f)
{
    own_packs = 0;
    other_packs = 0;
    f();
    HPX_TEST_LT(std::size_t(0), own_packs.load());
    HPX_TEST_EQ(std::size_t(0), other_packs.load());
}

template <typename T, typename ExPolicy, typename Backend>
void test_backend(ExPolicy const& base, Backend const& backend)
{
    auto const policy = base.with(backend);
    static_assert(std::is_same_v<
        traits::policy_datapar_backend_t<std::decay_t<decltype(policy)>>,
        Backend>);
    using pack = traits::vector_pack_type_t<T, 0, void, Backend>;
    static_assert(std::is_same_v<traits::vector_pack_backend_t<pack>, Backend>);

    std::vector<T> a(1007);
    std::iota(a.begin(), a.end(), T(1));
    std::vector<T> expected(a.size());
    std::transform(
        a.begin(), a.end(), expected.begin(), [](T v) { return v + v; });
    T const total = std::accumulate(a.begin(), a.end(), T(0));

    std::vector<T> b(a.size());
    expect_own_packs([&] {
        hpx::transform(policy, a.begin(), a.end(), b.begin(), twice<Backend>());
    });
    HPX_TEST(b == expected);

    expect_own_packs([&] {
        HPX_TEST_EQ(
            hpx::reduce(policy, a.begin(), a.end(), T(0), sum<Backend>()),
            total);
    });

    expect_own_packs([&] {
        HPX_TEST(hpx::find_if(policy, a.begin(), a.end(),
                     equals<Backend, T>{a[900]}) == a.begin() + 900);
        HPX_TEST_EQ(hpx::count_if(
                        policy, a.begin(), a.end(), equals<Backend, T>{a[900]}),
            1);
    });

    // the kernels for the operations HPX knows
    HPX_TEST_EQ(hpx::reduce(policy, a.begin(), a.end(), T(0)), total);
    HPX_TEST(
        hpx::max_element(policy, a.begin(), a.end()) == std::prev(a.end()));
    std::reverse(b.begin(), b.end());
    hpx::sort(policy, b.begin(), b.end());
    HPX_TEST(b == expected);

    std::vector<T> merged(2 * a.size());
    std::vector<T> expected_merged(merged.size());
    hpx::merge(policy, a.begin(), a.end(), b.begin(), b.end(), merged.begin());
    std::merge(a.begin(), a.end(), b.begin(), b.end(), expected_merged.begin());
    HPX_TEST(merged == expected_merged);
}

// one backend after the other on the same data
template <typename T, typename First, typename Second>
void test_chain(First const& first, Second const& second)
{
    std::vector<T> a(1007);
    std::iota(a.begin(), a.end(), T(1));
    T const total = std::accumulate(a.begin(), a.end(), T(0));

    std::vector<T> b(a.size());
    expect_own_packs([&] {
        hpx::transform(ex::par_simd.with(first), a.begin(), a.end(), b.begin(),
            twice<First>());
    });
    expect_own_packs([&] {
        HPX_TEST_EQ(hpx::reduce(ex::par_simd.with(second), b.begin(), b.end(),
                        T(0), sum<Second>()),
            total + total);
    });
}

// The kernels ask the policy's backend which value types it has packs of, not
// the configured one: SVE has no packs of long long where that isn't one of the
// fixed width integer types, other backends do.
template <typename T, typename ExPolicy, typename Backend>
void test_value_type(ExPolicy const& base, Backend const& backend)
{
    if constexpr (traits::datapar_backend_traits<
                      Backend>::template loads_value_type<T>)
    {
        auto const policy = base.with(backend);
        using policy_type = std::decay_t<decltype(policy)>;
        using iterator = typename std::vector<T>::iterator;

        static_assert(
            hpx::parallel::detail::datapar_scan_update_applies<policy_type,
                iterator, T, std::plus<>>());

        std::vector<T> a(1007);
        std::iota(a.begin(), a.end(), T(1));
        less_than<Backend, T> const pred{T(500)};

        std::vector<T> below(a.size()), above(a.size());
        std::vector<T> expected_below(a.size()), expected_above(a.size());
        auto const expected =
            std::partition_copy(a.begin(), a.end(), expected_below.begin(),
                expected_above.begin(), [](T v) { return v < T(500); });
        expect_own_packs([&] {
            auto const result = hpx::partition_copy(
                policy, a.begin(), a.end(), below.begin(), above.begin(), pred);
            HPX_TEST(result.first - below.begin() ==
                expected.first - expected_below.begin());
            HPX_TEST(result.second - above.begin() ==
                expected.second - expected_above.begin());
        });
        HPX_TEST(below == expected_below);
        HPX_TEST(above == expected_above);

        std::vector<T> sums(a.size()), expected_sums(a.size());
        std::partial_sum(a.begin(), a.end(), expected_sums.begin());
        hpx::inclusive_scan(policy, a.begin(), a.end(), sums.begin());
        HPX_TEST(sums == expected_sums);
    }
}

template <typename T>
void test_type()
{
    for_each_backend([](auto const& backend) {
        test_backend<T>(ex::simd, backend);
        test_backend<T>(ex::par_simd, backend);

        // the ordinary policies ask the backend whether to use its packs
        std::vector<T> a(1007);
        std::iota(a.begin(), a.end(), T(1));
        HPX_TEST_EQ(
            hpx::reduce(ex::par.with(backend), a.begin(), a.end(), T(0)),
            std::accumulate(a.begin(), a.end(), T(0)));

        for_each_backend(
            [&](auto const& second) { test_chain<T>(backend, second); });
    });
}

int hpx_main()
{
    // the configured backend is one of them
    std::size_t defaults = 0;
    for_each_backend([&](auto const& backend) {
        defaults += std::is_same_v<std::decay_t<decltype(backend)>,
            traits::default_datapar_backend_t>;
    });
    HPX_TEST_EQ(defaults, std::size_t(1));

    test_type<int>();
    test_type<float>();
    test_type<double>();

    for_each_backend([](auto const& backend) {
        test_value_type<int>(ex::simd, backend);
        test_value_type<int>(ex::par_simd, backend);
        test_value_type<long long>(ex::simd, backend);
        test_value_type<long long>(ex::par_simd, backend);
    });

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
