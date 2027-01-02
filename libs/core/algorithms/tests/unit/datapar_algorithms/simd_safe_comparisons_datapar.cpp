//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The algorithms comparing two ranges element by element (equal, mismatch,
// adjacent_find, search, find_end, find_first_of) call a predicate marked
// with hpx::simd_safe with packs under the policies other than the vectorpack
// ones, and keep the scalar loop for a known comparison whose is_simd_safe is
// specialized to false. Check which calls do, and the results against the
// algorithms of the standard library. (With the emulation, these policies
// keep the scalar loops.)

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <numeric>
#include <type_traits>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace detail = hpx::parallel::detail;
namespace ptraits = hpx::parallel::traits;

// a known comparison the user doesn't want to be called with packs
template <>
struct hpx::traits::is_simd_safe<std::equal_to<std::int16_t>, std::int16_t>
  : std::false_type
{
};

using seq_policy = hpx::execution::sequenced_policy;
using par_policy = hpx::execution::parallel_policy;
using simd_policy = hpx::execution::simd_policy;

// how often the predicate below was called with packs
std::atomic<std::size_t> pack_calls{0};

// a predicate HPX knows nothing about, for elements and packs
struct user_equal
{
    template <typename V>
    auto operator()(V const& a, V const& b) const
    {
        if constexpr (ptraits::is_vector_pack_v<V>)
        {
            ++pack_calls;
        }
        return a == b;
    }
};

using marked_equal = hpx::simd_safe_function<user_equal>;

///////////////////////////////////////////////////////////////////////////////
template <typename ExPolicy, typename Pred, typename T = int>
constexpr bool equal_kernel = detail::datapar_equality_applies<ExPolicy,
    typename std::vector<T>::iterator, typename std::vector<T>::iterator,
    Pred>();

template <typename ExPolicy, typename Pred>
constexpr bool adjacent_find_kernel = detail::datapar_equality_applies<ExPolicy,
    std::vector<int>::iterator, std::vector<int>::iterator,
    hpx::parallel::util::invoke_projected<Pred, hpx::identity>>();

template <typename ExPolicy, typename Pred>
constexpr bool find_end_kernel =
    detail::datapar_find_end_kernel_applies<ExPolicy,
        std::vector<int>::iterator, std::vector<int>::iterator, Pred,
        hpx::identity, hpx::identity>();

template <typename ExPolicy, typename Pred>
constexpr bool find_first_of_kernel =
    detail::datapar_find_first_of_applies<ExPolicy, std::vector<int>::iterator,
        std::vector<int>::iterator, Pred, hpx::identity, hpx::identity>();

#if defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
constexpr bool takes_kernel = false;
#else
constexpr bool takes_kernel = true;
#endif

// a marked predicate takes the kernels
static_assert(equal_kernel<seq_policy, marked_equal> == takes_kernel);
static_assert(equal_kernel<par_policy, marked_equal> == takes_kernel);
static_assert(equal_kernel<seq_policy, marked_equal, double> == takes_kernel);
static_assert(adjacent_find_kernel<seq_policy, marked_equal> == takes_kernel);
static_assert(find_end_kernel<seq_policy, marked_equal> == takes_kernel);
static_assert(find_first_of_kernel<par_policy, marked_equal> == takes_kernel);

// an unmarked one doesn't, nor a projection that isn't an identity
static_assert(!equal_kernel<seq_policy, user_equal>);
static_assert(!adjacent_find_kernel<par_policy, user_equal>);
static_assert(!find_end_kernel<seq_policy, user_equal>);
static_assert(!find_first_of_kernel<seq_policy, user_equal>);
static_assert(!detail::datapar_equality_applies<seq_policy,
    std::vector<int>::iterator, std::vector<int>::iterator, marked_equal,
    int (*)(int), int (*)(int)>());

// a known comparison whose is_simd_safe is false keeps the scalar loop
static_assert(
    equal_kernel<seq_policy, std::equal_to<std::int32_t>, std::int32_t> ==
    takes_kernel);
static_assert(
    !equal_kernel<seq_policy, std::equal_to<std::int16_t>, std::int16_t>);

// the vectorpack policies don't ask for the mark
static_assert(!equal_kernel<simd_policy, marked_equal>);
static_assert(find_first_of_kernel<simd_policy, user_equal>);

///////////////////////////////////////////////////////////////////////////////
// the algorithms against those of the standard library, with a marked
// predicate (called with packs where the kernels run) and an unmarked one
template <typename ExPolicy, typename Pred>
void test_algorithms(ExPolicy const& policy, Pred pred, bool with_packs)
{
    constexpr std::ptrdiff_t size = 10007;
    std::vector<int> a(static_cast<std::size_t>(size));
    std::iota(a.begin(), a.end(), 0);
    std::vector<int> b = a;

    pack_calls = 0;

    // equal and mismatch
    HPX_TEST(hpx::equal(policy, a.begin(), a.end(), b.begin(), pred));
    b[static_cast<std::size_t>(size / 2 + 3)] = -1;
    HPX_TEST(!hpx::equal(policy, a.begin(), a.end(), b.begin(), b.end(), pred));
    auto const r1 = hpx::mismatch(policy, a.begin(), a.end(), b.begin(), pred);
    HPX_TEST(r1.first == a.begin() + (size / 2 + 3));
    HPX_TEST(r1.second == b.begin() + (size / 2 + 3));
    auto const r2 =
        hpx::mismatch(policy, a.begin(), a.end(), b.begin(), b.end(), pred);
    HPX_TEST(r2.first == r1.first);

    // adjacent_find
    b = a;
    b[static_cast<std::size_t>(size / 3)] =
        b[static_cast<std::size_t>(size / 3 + 1)];
    HPX_TEST(hpx::adjacent_find(policy, b.begin(), b.end(), pred) ==
        std::adjacent_find(b.begin(), b.end()));
    HPX_TEST(hpx::adjacent_find(policy, a.begin(), a.end(), pred) == a.end());

    // search and find_end
    std::vector<int> const needle(
        a.begin() + size / 4, a.begin() + size / 4 + 5);
    HPX_TEST(hpx::search(policy, a.begin(), a.end(), needle.begin(),
                 needle.end(), pred) ==
        std::search(a.begin(), a.end(), needle.begin(), needle.end()));
    HPX_TEST(hpx::find_end(policy, a.begin(), a.end(), needle.begin(),
                 needle.end(), pred) ==
        std::find_end(a.begin(), a.end(), needle.begin(), needle.end()));

    // find_first_of
    std::vector<int> const values = {
        -5, static_cast<int>(size / 5 * 3), static_cast<int>(size / 5 * 2)};
    HPX_TEST(hpx::find_first_of(policy, a.begin(), a.end(), values.begin(),
                 values.end(), pred) ==
        std::find_first_of(a.begin(), a.end(), values.begin(), values.end()));

    HPX_TEST_EQ(pack_calls != 0, with_packs);
}

int hpx_main()
{
    using namespace hpx::execution;

    test_algorithms(seq, marked_equal{}, takes_kernel);
    test_algorithms(par, marked_equal{}, takes_kernel);
    test_algorithms(par.with(hpx::execution::experimental::num_cores(4)),
        hpx::simd_safe(user_equal{}), takes_kernel);
    test_algorithms(seq, user_equal{}, false);
    test_algorithms(par, user_equal{}, false);

    // the vectorpack policies call either with packs
    test_algorithms(simd, user_equal{}, true);
    test_algorithms(par_simd, marked_equal{}, true);

    // a known comparison under the ordinary policies: != finds the first
    // pair of elements that are the same
    std::vector<int> a(1000), b(1000);
    std::iota(a.begin(), a.end(), 0);
    std::iota(b.begin(), b.end(), 1);
    b[700] = 700;
    HPX_TEST(
        hpx::mismatch(seq, a.begin(), a.end(), b.begin(), std::not_equal_to<>())
            .first == a.begin() + 700);
    HPX_TEST(hpx::adjacent_find(
                 par, b.begin(), b.end(), std::not_equal_to<>()) == b.begin());

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
