//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// find_if and find_if_not called with the policies other than the vectorpack
// ones test packs where the result can't differ from the element-wise loop
// (datapar_find_if_applies): for comparisons bound to a value and predicates
// marked with hpx::simd_safe, without a projection, on contiguous ranges. So
// do the algorithms built on them: all_of, any_of, none_of and is_partitioned,
// whose parts run is_partitioned's kernel for the same predicates. Check
// which calls do, and the results of the algorithms against those of the
// standard library.

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <numeric>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace detail = hpx::parallel::detail;

template <typename ExPolicy, typename T, typename Pred,
    typename Proj = hpx::identity,
    typename Iter = typename std::vector<T>::iterator>
constexpr bool find_if_kernel =
    detail::datapar_find_if_applies<ExPolicy, Iter, Pred, Proj>();

using seq_policy = hpx::execution::sequenced_policy;
using par_policy = hpx::execution::parallel_policy;
using simd_policy = hpx::execution::simd_policy;

template <typename T>
using equal_to_value =
    decltype(hpx::bind_back(std::equal_to<>(), std::declval<T>()));

template <typename T>
using less_than_value =
    decltype(hpx::bind_back(std::less<>(), std::declval<T>()));

// a predicate for elements and packs, marked as one that gives the same
// results for packs, that counts its calls
template <typename T>
struct counted_less_than
{
    T value;
    std::size_t* calls;

    template <typename V>
    auto operator()(V const& v) const
    {
        ++*calls;
        return v < V(value);
    }
};

template <typename T>
struct hpx::traits::is_simd_safe<counted_less_than<T>, T> : std::true_type
{
};

// predicates for elements and packs, marked as ones that give the same
// results for packs
template <typename T>
struct marked_less_than
{
    T value;

    template <typename V>
    auto operator()(V const& v) const
    {
        return v < V(value);
    }
};

template <typename T>
struct hpx::traits::is_simd_safe<marked_less_than<T>, T> : std::true_type
{
};

template <typename T>
struct marked_equal_to
{
    T value;

    template <typename V>
    auto operator()(V const& v) const
    {
        return v == V(value);
    }
};

template <typename T>
struct hpx::traits::is_simd_safe<marked_equal_to<T>, T> : std::true_type
{
};

// the same, counting in an atomic, for the parts of a parallel algorithm
template <typename T>
struct atomic_counted_less_than
{
    T value;
    std::atomic<std::size_t>* calls;

    template <typename V>
    auto operator()(V const& v) const
    {
        calls->fetch_add(1, std::memory_order_relaxed);
        return v < V(value);
    }
};

template <typename T>
struct hpx::traits::is_simd_safe<atomic_counted_less_than<T>, T>
  : std::true_type
{
};

// the same, not copyable, counting in itself: the kernels can take it only
// in a std::reference_wrapper, which keeps referring to it
template <typename T>
struct referenced_less_than
{
    T value;
    mutable std::size_t calls = 0;

    explicit referenced_less_than(T v)
      : value(v)
    {
    }

    referenced_less_than(referenced_less_than const&) = delete;
    referenced_less_than& operator=(referenced_less_than const&) = delete;

    template <typename V>
    auto operator()(V const& v) const
    {
        ++calls;
        return v < V(value);
    }
};

template <typename T>
struct hpx::traits::is_simd_safe<referenced_less_than<T>, T> : std::true_type
{
};

#if defined(HPX_HAVE_DATAPAR_DEFAULT_STD_EXPERIMENTAL_SIMD) ||                 \
    defined(HPX_HAVE_DATAPAR_DEFAULT_EVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_SVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_RVV)
static_assert(find_if_kernel<seq_policy, int, equal_to_value<int>>);
static_assert(find_if_kernel<par_policy, double, less_than_value<double>>);
static_assert(find_if_kernel<seq_policy, int, counted_less_than<int>>);
// (is_partitioned passes the predicate and the projection by reference)
static_assert(
    find_if_kernel<seq_policy, int, std::reference_wrapper<equal_to_value<int>>,
        std::reference_wrapper<hpx::identity>>);
static_assert(find_if_kernel<seq_policy, int,
    std::reference_wrapper<referenced_less_than<int> const>>);
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
// the emulation runs each pack operation as a loop over the lanes, slower
// than the element-wise loop
static_assert(!find_if_kernel<seq_policy, int, equal_to_value<int>>);
static_assert(!find_if_kernel<par_policy, double, less_than_value<double>>);
#endif

// the vectorpack policies call the predicate with packs anyway
static_assert(!find_if_kernel<simd_policy, int, equal_to_value<int>>);
// not for predicates that aren't known to give the same results for packs,
// for projections, for ranges that aren't contiguous and for volatile
// elements
static_assert(!find_if_kernel<seq_policy, int, bool (*)(int)>);
// (a predicate marked with hpx::simd_safe is called as it is passed, so it
// must be copyable)
static_assert(!find_if_kernel<seq_policy, int, referenced_less_than<int>>);
static_assert(
    !find_if_kernel<seq_policy, int, equal_to_value<int>, int (*)(int)>);
static_assert(!find_if_kernel<seq_policy, int, equal_to_value<int>,
    hpx::identity, std::deque<int>::iterator>);
static_assert(!find_if_kernel<seq_policy, int, equal_to_value<int>,
    hpx::identity, int volatile*>);

///////////////////////////////////////////////////////////////////////////////
// sizes up to a few packs of any type, and larger ones for the parallel
// algorithms
std::vector<std::size_t> const sizes = [] {
    std::vector<std::size_t> s(140);
    std::iota(s.begin(), s.end(), std::size_t(0));
    s.insert(s.end(), {1000, 4097, 100003});
    return s;
}();

// positions of the one element that differs: none, the ends, around the
// middle and around a few pack boundaries
std::vector<std::size_t> positions(std::size_t const size)
{
    std::initializer_list<std::size_t> const candidates{0, 1, size / 2,
        size / 2 + 1, 7, 8, 15, 16, 31, 32, 63, 64, size - 2, size - 1};
    std::vector<std::size_t> p{size};
    std::copy_if(candidates.begin(), candidates.end(), std::back_inserter(p),
        [size](std::size_t const i) { return i < size; });
    return p;
}

// the algorithms with one predicate for "less than two" (below_two) and one
// for "two" (is_two): a comparison bound to the value or a predicate marked
// simd_safe, which take the kernels where they apply, or a lambda, which
// keeps the element-wise loops
template <typename T, typename ExPolicy, typename IsTwo, typename BelowTwo>
void test_algorithms(
    ExPolicy const& policy, IsTwo const& is_two, BelowTwo const& below_two)
{
    auto const std_is_two = [](T const& v) { return v == T(2); };
    auto const std_below_two = [](T const& v) { return v < T(2); };

    for (std::size_t const size : sizes)
    {
        for (std::size_t const pos : positions(size))
        {
            // all ones, a two at pos
            std::vector<T> c(size, T(1));
            if (pos != size)
                c[pos] = T(2);

            HPX_TEST(hpx::find_if(policy, c.begin(), c.end(), is_two) ==
                std::find_if(c.begin(), c.end(), std_is_two));
            HPX_TEST(hpx::find_if_not(policy, c.begin(), c.end(), below_two) ==
                std::find_if_not(c.begin(), c.end(), std_below_two));
            HPX_TEST_EQ(hpx::any_of(policy, c.begin(), c.end(), is_two),
                std::any_of(c.begin(), c.end(), std_is_two));
            HPX_TEST_EQ(hpx::none_of(policy, c.begin(), c.end(), is_two),
                std::none_of(c.begin(), c.end(), std_is_two));
            HPX_TEST_EQ(hpx::all_of(policy, c.begin(), c.end(), below_two),
                std::all_of(c.begin(), c.end(), std_below_two));

            // ones up to pos, twos after it: partitioned by below_two, and
            // not once a one follows a two
            std::vector<T> p(size, T(1));
            std::fill(
                p.begin() + static_cast<std::ptrdiff_t>(pos), p.end(), T(2));
            HPX_TEST_EQ(
                hpx::is_partitioned(policy, p.begin(), p.end(), below_two),
                std::is_partitioned(p.begin(), p.end(), std_below_two));
            if (pos + 1 < size)
            {
                p.back() = T(1);
                HPX_TEST_EQ(
                    hpx::is_partitioned(policy, p.begin(), p.end(), below_two),
                    std::is_partitioned(p.begin(), p.end(), std_below_two));
            }
        }
    }
}

template <typename T, typename ExPolicy>
void test_algorithms(ExPolicy const& policy)
{
    // bound comparisons
    test_algorithms<T>(policy, hpx::bind_back(std::equal_to<>(), T(2)),
        hpx::bind_back(std::less<>(), T(2)));

    // predicates marked simd_safe
    test_algorithms<T>(
        policy, marked_equal_to<T>{T(2)}, marked_less_than<T>{T(2)});

    // lambdas: the element-wise loops
    test_algorithms<T>(
        policy, [](T const& v) { return v == T(2); },
        [](T const& v) { return v < T(2); });
}

// with the kernel, seq calls the predicate with packs, fewer times than
// there are elements; without it once for each element
template <typename T>
void test_calls()
{
    using iterator = typename std::vector<T>::iterator;
    constexpr bool kernel = detail::datapar_find_if_applies<seq_policy,
        iterator, counted_less_than<T>, hpx::identity>();
    constexpr bool referenced_kernel =
        detail::datapar_find_if_applies<seq_policy, iterator,
            std::reference_wrapper<referenced_less_than<T> const>,
            hpx::identity>();
    static_assert(referenced_kernel == kernel);

    for (std::size_t const size : {std::size_t(256), std::size_t(1000)})
    {
        std::vector<T> c(size, T(1));
        std::size_t calls = 0;
        HPX_TEST(hpx::find_if_not(hpx::execution::seq, c.begin(), c.end(),
                     counted_less_than<T>{T(2), &calls}) == c.end());
        if constexpr (kernel)
        {
            HPX_TEST_LT(calls, size);
        }
        else
        {
            HPX_TEST_EQ(calls, size);
        }

        // the kernels call the caller's predicate, not a copy of it
        referenced_less_than<T> const pred(T(2));
        HPX_TEST(hpx::find_if_not(hpx::execution::seq, c.begin(), c.end(),
                     std::cref(pred)) == c.end());
        if constexpr (referenced_kernel)
        {
            HPX_TEST_LT(pred.calls, size);
            HPX_TEST_LT(std::size_t(0), pred.calls);
        }
        else
        {
            HPX_TEST_EQ(pred.calls, size);
        }
    }
}

// with the kernel, the parts of the parallel is_partitioned call the
// predicate with packs as well, fewer times than there are elements; without
// it once for each element
template <typename T>
void test_part_calls()
{
    using iterator = typename std::vector<T>::iterator;
    constexpr bool kernel = detail::datapar_find_if_applies<par_policy,
        iterator, atomic_counted_less_than<T>, hpx::identity>();

    auto const policy = hpx::execution::par.with(
        hpx::execution::experimental::static_chunk_size(100));
    for (std::size_t const size : {std::size_t(1000), std::size_t(4099)})
    {
        // partitioned: every part runs to its end
        std::vector<T> c(size, T(1));
        std::fill(
            c.begin() + static_cast<std::ptrdiff_t>(size / 3), c.end(), T(3));
        std::atomic<std::size_t> calls(0);
        HPX_TEST(hpx::is_partitioned(policy, c.begin(), c.end(),
            atomic_counted_less_than<T>{T(2), &calls}));
        if constexpr (kernel)
        {
            HPX_TEST_LT(calls.load(), size);
        }
        else
        {
            HPX_TEST_EQ(calls.load(), size);
        }
    }
}

// is_partitioned doesn't call it more often than there are elements either,
// wherever the first element is that it doesn't hold for: without a policy,
// with seq, and in the parts of par
template <typename T>
void test_is_partitioned_call_limit()
{
    for (std::size_t size = 1; size != 141; ++size)
    {
        for (std::size_t first_false = 0; first_false <= size; ++first_false)
        {
            std::vector<T> c(size, T(1));
            std::fill(c.begin() + static_cast<std::ptrdiff_t>(first_false),
                c.end(), T(3));

            std::size_t calls = 0;
            HPX_TEST(hpx::is_partitioned(
                c.begin(), c.end(), counted_less_than<T>{T(2), &calls}));
            HPX_TEST_LTE(calls, size);

            calls = 0;
            HPX_TEST(hpx::is_partitioned(hpx::execution::seq, c.begin(),
                c.end(), counted_less_than<T>{T(2), &calls}));
            HPX_TEST_LTE(calls, size);
        }
    }

    for (std::size_t const chunk : {std::size_t(1), std::size_t(37)})
    {
        auto const policy = hpx::execution::par.with(
            hpx::execution::experimental::static_chunk_size(chunk));
        std::size_t const size = 75;
        for (std::size_t first_false = 0; first_false <= size; ++first_false)
        {
            std::vector<T> c(size, T(1));
            std::fill(c.begin() + static_cast<std::ptrdiff_t>(first_false),
                c.end(), T(3));
            std::atomic<std::size_t> calls(0);
            HPX_TEST(hpx::is_partitioned(policy, c.begin(), c.end(),
                atomic_counted_less_than<T>{T(2), &calls}));
            HPX_TEST_LTE(calls.load(), size);
        }
    }
}

// the predicate isn't called more often than there are elements, wherever
// the match is: a pack with a find costs a call before its elements are
// looked at one by one
template <typename T>
void test_call_limit()
{
    for (std::size_t size = 1; size != 141; ++size)
    {
        for (std::size_t match = 0; match != size; ++match)
        {
            std::vector<T> c(size, T(3));
            c[match] = T(1);
            std::size_t calls = 0;
            HPX_TEST(hpx::find_if(hpx::execution::seq, c.begin(), c.end(),
                         counted_less_than<T>{T(2), &calls}) ==
                std::next(c.begin(), static_cast<std::ptrdiff_t>(match)));
            HPX_TEST_LTE(calls, size);

            std::fill(c.begin(), c.end(), T(1));
            c[match] = T(3);
            calls = 0;
            HPX_TEST(hpx::find_if_not(hpx::execution::seq, c.begin(), c.end(),
                         counted_less_than<T>{T(2), &calls}) ==
                std::next(c.begin(), static_cast<std::ptrdiff_t>(match)));
            HPX_TEST_LTE(calls, size);
        }
    }
}

template <typename T>
void test_type()
{
    using namespace hpx::execution;
    hpx::execution::parallel_executor exec;
    test_algorithms<T>(seq);
    test_algorithms<T>(par);
    test_algorithms<T>(
        par.with(hpx::execution::experimental::static_chunk_size(17)));
    test_algorithms<T>(par.on(exec));
    test_algorithms<T>(
        par.on(exec).with(hpx::execution::experimental::static_chunk_size(17)));
    test_calls<T>();
    test_part_calls<T>();
    test_is_partitioned_call_limit<T>();
    test_call_limit<T>();
}

int hpx_main()
{
    test_type<std::int8_t>();
    test_type<std::int16_t>();
    test_type<int>();
    test_type<std::int64_t>();
    test_type<float>();
    test_type<double>();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};
    hpx::local::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
