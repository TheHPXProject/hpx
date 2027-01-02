//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The datapar algorithms know the comparison of a comparator or predicate
// wrapped by another library (see hpx::traits::wrapped_function_traits) as
// they know the one of the function it wraps. So they do for a function that
// was given a task size, a run time or a stack size.

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <numeric>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// a wrapper as other libraries put around the functions users give them; it
// counts its calls
template <typename F>
struct wrapper
{
    F f;

    static inline std::atomic<std::size_t> calls{0};

    template <typename... Ts>
    decltype(auto) operator()(Ts&&... ts) const
    {
        ++calls;
        return f(std::forward<Ts>(ts)...);
    }
};

template <typename F>
struct hpx::traits::wrapped_function_traits<wrapper<F>>
{
    using type = F;

    static constexpr F const& unwrap(wrapper<F> const& w) noexcept
    {
        return w.f;
    }
};

// a wrapper that declares the function it wraps with its members
template <typename F>
class member_wrapper
{
public:
    using wrapped_function_type = F;

    static inline std::atomic<std::size_t> calls{0};

    F const& wrapped_function() const noexcept
    {
        return f_;
    }

    template <typename... Ts>
    decltype(auto) operator()(Ts&&... ts) const
    {
        ++calls;
        return f_(std::forward<Ts>(ts)...);
    }

private:
    F f_;
};

// a wrapper that compares single elements only, even where the function it
// wraps takes packs
template <typename F>
struct scalar_wrapper
{
    using wrapped_function_type = F;

    F f;

    F const& wrapped_function() const noexcept
    {
        return f;
    }

    bool operator()(int a, int b) const
    {
        return f(a, b);
    }
};

// F counting its calls, with a task size, a run time or a stack size
template <typename F>
using sized_wrapper = decltype(hpx::nano_task(std::declval<wrapper<F>>()));
template <typename F>
using timed_wrapper = decltype(hpx::timed_task(
    std::declval<wrapper<F>>(), std::chrono::nanoseconds(1)));
template <typename F>
using stack_sized_wrapper =
    decltype(hpx::small_stack(std::declval<wrapper<F>>()));

using hpx::traits::comparison_order;

static_assert(hpx::traits::comparator_order_v<wrapper<std::less<>>, int> ==
    comparison_order::ascending);
static_assert(
    hpx::traits::comparator_order_v<wrapper<std::greater<int>>, int> ==
    comparison_order::descending);
static_assert(
    hpx::traits::comparator_order_v<wrapper<std::ranges::less> const&, int> ==
    comparison_order::ascending);
static_assert(
    hpx::traits::comparator_order_v<wrapper<wrapper<std::less<>>>, int> ==
    comparison_order::ascending);
// std::less<long> converts to long first, which may change the order of
// other types
static_assert(hpx::traits::comparator_order_v<wrapper<std::less<long>>, int> ==
    comparison_order::none);
static_assert(
    hpx::traits::comparator_order_v<wrapper<std::less_equal<>>, int> ==
    comparison_order::none);

static_assert(
    hpx::traits::comparator_order_v<member_wrapper<std::greater<>>, int> ==
    comparison_order::descending);

// the qualifiers of the wrapped function don't matter
static_assert(
    hpx::traits::comparator_order_v<wrapper<std::less<> const>, int> ==
    comparison_order::ascending);
static_assert(
    hpx::traits::comparator_order_v<wrapper<std::greater<int> const&>, int> ==
    comparison_order::descending);
static_assert(
    hpx::traits::is_equality_predicate_v<wrapper<std::equal_to<int> const>,
        int>);

static_assert(
    hpx::traits::is_equality_predicate_v<wrapper<std::equal_to<>>, double>);
static_assert(
    hpx::traits::is_equality_predicate_v<member_wrapper<std::equal_to<>>, int>);
static_assert(
    hpx::traits::is_equality_predicate_v<wrapper<std::equal_to<int>>, int>);
static_assert(
    !hpx::traits::is_equality_predicate_v<wrapper<std::equal_to<long>>, int>);
static_assert(
    !hpx::traits::is_equality_predicate_v<wrapper<std::not_equal_to<>>, int>);

///////////////////////////////////////////////////////////////////////////////
// equal and mismatch compare with the lane-wise kernels instead of calling
// the predicate where they would for the wrapped predicate itself (Counter is
// the wrapper that counts the calls)
template <typename Predicate, typename Counter = Predicate, typename ExPolicy>
void test_equal(ExPolicy const& policy)
{
    using iterator = std::vector<int>::iterator;
    using predicate = Predicate;

    // the ordinary policies take the kernel for ranges of int, except with
    // the emulation, whose pack operations are slower than the scalar loop
    // (the vectorpack policies replace the predicate, see below)
#if defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
    constexpr bool takes_kernel = false;
#else
    constexpr bool takes_kernel =
        !hpx::is_vectorpack_execution_policy_v<ExPolicy>;
#endif
    static_assert(takes_kernel ==
        hpx::parallel::detail::datapar_equality_applies<ExPolicy, iterator,
            iterator, predicate>());
    static_assert(takes_kernel ==
        hpx::parallel::detail::datapar_equality_applies<ExPolicy, iterator,
            iterator, std::equal_to<>>());

    // the vectorpack policies replace a predicate known to compare with ==
    // as well (the wrappers accept packs, kernels that called them would
    // count calls)
    constexpr bool replaced =
        takes_kernel || hpx::is_vectorpack_execution_policy_v<ExPolicy>;

    constexpr std::size_t size = 10007;
    std::vector<int> a(size);
    std::iota(a.begin(), a.end(), 0);
    std::vector<int> b = a;

    Counter::calls = 0;
    HPX_TEST(hpx::equal(policy, a.begin(), a.end(), b.begin(), predicate{}));

    b[size / 2 + 3] = -1;
    auto const result =
        hpx::mismatch(policy, a.begin(), a.end(), b.begin(), predicate{});
    HPX_TEST(result.first == a.begin() + (size / 2 + 3));

    if constexpr (replaced)
    {
        HPX_TEST_EQ(Counter::calls.load(), static_cast<std::size_t>(0));
    }
    else
    {
        HPX_TEST_LT(static_cast<std::size_t>(0), Counter::calls.load());
    }
}

///////////////////////////////////////////////////////////////////////////////
// merge and is_heap give the results of the scalar algorithms with wrapped
// comparators
template <typename ExPolicy>
void test_merge(ExPolicy const& policy)
{
    std::vector<int> a(5003), b(4001);
    for (std::size_t i = 0; i != a.size(); ++i)
    {
        a[i] = static_cast<int>(3 * i);
    }
    for (std::size_t i = 0; i != b.size(); ++i)
    {
        b[i] = static_cast<int>(5 * i + 1);
    }

    std::vector<int> expected(a.size() + b.size());
    std::merge(a.begin(), a.end(), b.begin(), b.end(), expected.begin());

    std::vector<int> result(a.size() + b.size());
    hpx::merge(policy, a.begin(), a.end(), b.begin(), b.end(), result.begin(),
        wrapper<std::less<>>{});
    HPX_TEST(result == expected);

    std::reverse(a.begin(), a.end());
    std::reverse(b.begin(), b.end());
    std::reverse(expected.begin(), expected.end());
    hpx::merge(policy, a.begin(), a.end(), b.begin(), b.end(), result.begin(),
        wrapper<std::greater<int>>{});
    HPX_TEST(result == expected);

    std::fill(result.begin(), result.end(), 0);
    hpx::merge(policy, a.begin(), a.end(), b.begin(), b.end(), result.begin(),
        member_wrapper<std::greater<>>{});
    HPX_TEST(result == expected);
}

// (Comp is transparent, as std::less<>, or typed, as std::less<int>, which
// can't be called with packs)
template <typename Comp, typename ExPolicy>
void test_is_heap(ExPolicy const& policy)
{
    std::vector<int> v(10007);
    std::iota(v.begin(), v.end(), 0);
    std::make_heap(v.begin(), v.end());

    HPX_TEST(hpx::is_heap(policy, v.begin(), v.end(), Comp{}));

    v[v.size() / 2 + 7] = static_cast<int>(v.size()) + 1;
    HPX_TEST(hpx::is_heap_until(policy, v.begin(), v.end(), Comp{}) ==
        v.begin() + (v.size() / 2 + 7));
}

template <typename ExPolicy>
void test_wrapped_comparators(ExPolicy const& policy)
{
    test_equal<wrapper<std::equal_to<>>>(policy);
    test_equal<member_wrapper<std::equal_to<>>>(policy);
    test_equal<wrapper<std::equal_to<int>>>(policy);
    test_equal<member_wrapper<std::equal_to<int>>>(policy);
    test_equal<sized_wrapper<std::equal_to<>>, wrapper<std::equal_to<>>>(
        policy);
    test_equal<sized_wrapper<std::equal_to<int>>, wrapper<std::equal_to<int>>>(
        policy);
    test_equal<timed_wrapper<std::equal_to<>>, wrapper<std::equal_to<>>>(
        policy);
    test_equal<stack_sized_wrapper<std::equal_to<int>>,
        wrapper<std::equal_to<int>>>(policy);
    test_merge(policy);
    test_is_heap<wrapper<std::less<>>>(policy);
    test_is_heap<wrapper<std::less<int>>>(policy);
    test_is_heap<member_wrapper<std::less<int>>>(policy);
    test_is_heap<scalar_wrapper<std::less<>>>(policy);
    test_is_heap<sized_wrapper<std::less<>>>(policy);
    test_is_heap<sized_wrapper<std::less<int>>>(policy);
}

int hpx_main()
{
    using namespace hpx::execution;

    test_wrapped_comparators(seq);
    test_wrapped_comparators(par);
    test_wrapped_comparators(par_unseq);
    test_wrapped_comparators(simd);
    test_wrapped_comparators(par_simd);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
