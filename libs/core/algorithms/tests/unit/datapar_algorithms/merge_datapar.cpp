//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::merge with simd and par_simd, and which calls take the vector
// kernel; the other merge_datapar_* tests test the other policies

#include "merge_datapar_tests.hpp"

#include <cstdint>
#include <functional>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// which calls take the vector kernel; the backends std::experimental::simd,
// the emulation and EVE provide it, SVE doesn't
template <typename ExPolicy, typename T, typename Comp = std::less<>,
    typename Proj = hpx::identity,
    typename Iter = typename std::vector<T>::iterator>
constexpr bool vectorized =
    hpx::parallel::detail::datapar_merge_applies<ExPolicy, Iter, Iter, Iter,
        Comp, Proj, Proj>();

using simd_policy = hpx::execution::simd_policy;
using par_simd_policy = hpx::execution::par_simd_policy;

#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD) ||                         \
    defined(HPX_HAVE_DATAPAR_EMULATION) || defined(HPX_HAVE_DATAPAR_EVE) ||    \
    defined(HPX_HAVE_DATAPAR_STD_SIMD)
static_assert(vectorized<simd_policy, int>);
static_assert(vectorized<par_simd_policy, std::int8_t>);
static_assert(vectorized<simd_policy, std::uint32_t, std::greater<>>);
static_assert(vectorized<simd_policy, std::int64_t, hpx::ranges::less>);
static_assert(vectorized<simd_policy, int, std::ranges::less, std::identity>);
static_assert(vectorized<simd_policy, int, std::less<int>>);
static_assert(
    vectorized<simd_policy, std::uint8_t, std::greater<std::uint8_t>>);
static_assert(vectorized<
    std::decay_t<decltype(hpx::execution::simd(hpx::execution::task))>, int>);
static_assert(vectorized<hpx::execution::fixed_size_simd_policy<8>, int>);
static_assert(
    vectorized<hpx::execution::par_fixed_size_simd_policy<16>, std::int64_t>);
#else
static_assert(!vectorized<simd_policy, int>);
static_assert(!vectorized<par_simd_policy, int>);
#endif

static_assert(!vectorized<simd_policy, double>);
static_assert(!vectorized<simd_policy, bool>);
// the bitonic network needs a power of two lanes (the backends with packs of
// other widths)
#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD) ||                         \
    defined(HPX_HAVE_DATAPAR_EMULATION) || defined(HPX_HAVE_DATAPAR_STD_SIMD)
static_assert(!vectorized<hpx::execution::fixed_size_simd_policy<3>, int>);
static_assert(
    !vectorized<hpx::execution::par_fixed_size_simd_policy<6>, std::int64_t>);
#endif
static_assert(!vectorized<simd_policy, int, std::less_equal<>>);
static_assert(!vectorized<simd_policy, int, std::less<unsigned>>);
static_assert(!vectorized<simd_policy, std::int64_t, std::greater<int>>);
static_assert(!vectorized<simd_policy, int, std::less<>, int (*)(int)>);
static_assert(!vectorized<simd_policy, int, std::less<>, hpx::identity,
    std::deque<int>::iterator>);
static_assert(
    !vectorized<simd_policy, int, std::less<>, hpx::identity, int volatile*>);

// the other policies take the kernel with the native pack, except with the
// emulation (slower than the scalar merge there)
using seq_policy = hpx::execution::sequenced_policy;
using par_policy = hpx::execution::parallel_policy;

#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD) ||                         \
    defined(HPX_HAVE_DATAPAR_EVE) || defined(HPX_HAVE_DATAPAR_STD_SIMD)
static_assert(vectorized<seq_policy, int>);
static_assert(vectorized<par_policy, std::uint16_t, std::greater<>>);
static_assert(
    vectorized<hpx::execution::parallel_unsequenced_policy, std::int64_t>);
static_assert(vectorized<
    std::decay_t<decltype(hpx::execution::par(hpx::execution::task))>, int>);
#else
static_assert(!vectorized<seq_policy, int>);
static_assert(!vectorized<par_policy, int>);
#endif

static_assert(!vectorized<seq_policy, double>);
static_assert(!vectorized<par_policy, int, std::less_equal<>>);
static_assert(!vectorized<par_policy, int, std::less<>, int (*)(int)>);
static_assert(!vectorized<seq_policy, int, std::less<>, hpx::identity,
    std::deque<int>::iterator>);
static_assert(
    !vectorized<seq_policy, int, std::less<>, hpx::identity, int volatile*>);

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    set_seed(vm);

    using namespace hpx::execution;

    test_merge(simd);
    test_merge(par_simd);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    return run_merge_tests(argc, argv, hpx_main);
}
