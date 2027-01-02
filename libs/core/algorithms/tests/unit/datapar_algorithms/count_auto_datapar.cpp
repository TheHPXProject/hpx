//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// count and count_if called with the policies other than the vectorpack ones
// count in packs where the result can't differ from the element-wise loop
// (datapar_count_auto_applies): for the value of count, comparisons bound to
// a value and predicates marked with hpx::simd_safe, without a projection,
// on contiguous ranges. Check which calls do, and the results against those
// of the standard library, also for values that don't fit the element type.

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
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
constexpr bool count_kernel =
    detail::datapar_count_auto_applies<ExPolicy, Iter, Pred, Proj>();

using seq_policy = hpx::execution::sequenced_policy;
using par_policy = hpx::execution::parallel_policy;
using simd_policy = hpx::execution::simd_policy;

template <typename V>
using compare_to = detail::compare_to<V>;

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

// the same, not copyable, counting in itself: the kernel can take it only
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

// marked as well, but it takes elements only as int& and int&&, not as int
// const& (as the kernel calls it after the last pack)
struct mutable_less_than
{
    bool operator()(int& v) const
    {
        return v < 2;
    }
    bool operator()(int&& v) const
    {
        return v < 2;
    }

    template <typename V>
        requires(!std::is_arithmetic_v<V>)
    auto operator()(V const& v) const
    {
        return v < V(2);
    }
};

template <>
struct hpx::traits::is_simd_safe<mutable_less_than, int> : std::true_type
{
};

#if defined(HPX_HAVE_DATAPAR_DEFAULT_STD_EXPERIMENTAL_SIMD) ||                 \
    defined(HPX_HAVE_DATAPAR_DEFAULT_EVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_SVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_RVV)
static_assert(count_kernel<seq_policy, int, compare_to<int>>);
// (an integral value is checked at run time; the packs of elements of
// fewer than four bytes aren't counted in packs, see vector_pack_counter)
static_assert(count_kernel<par_policy, int, compare_to<std::int64_t>>);
static_assert(count_kernel<par_policy, double, less_than_value<double>>);
static_assert(count_kernel<seq_policy, int, counted_less_than<int>>);
static_assert(count_kernel<seq_policy, int,
    std::reference_wrapper<referenced_less_than<int> const>>);
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
// the emulation runs each pack operation as a loop over the lanes, slower
// than the element-wise loop
static_assert(!count_kernel<seq_policy, int, compare_to<int>>);
static_assert(!count_kernel<par_policy, double, less_than_value<double>>);
#endif

// the vectorpack policies take the kernel anyway (datapar_count_applies)
static_assert(!count_kernel<simd_policy, int, compare_to<int>>);
// not for values that compare differently with the elements than their
// conversion to the element type, predicates that aren't known to give the
// same results for packs, projections, ranges that aren't contiguous and
// volatile elements
static_assert(!count_kernel<seq_policy, float, compare_to<double>>);
static_assert(!count_kernel<seq_policy, int, compare_to<double>>);
static_assert(!count_kernel<seq_policy, int, bool (*)(int)>);
// (a predicate marked with hpx::simd_safe is called as it is passed, so it
// must be copyable)
static_assert(!count_kernel<seq_policy, int, referenced_less_than<int>>);
static_assert(!count_kernel<seq_policy, int, mutable_less_than>);
static_assert(!count_kernel<seq_policy, int, compare_to<int>, int (*)(int)>);
static_assert(!count_kernel<seq_policy, int, compare_to<int>, hpx::identity,
    std::deque<int>::iterator>);
static_assert(!count_kernel<seq_policy, int, compare_to<int>, hpx::identity,
    int volatile*>);

///////////////////////////////////////////////////////////////////////////////
// sizes up to a few blocks of packs of any type, and larger ones for the
// parallel algorithms
std::vector<std::size_t> const sizes = [] {
    std::vector<std::size_t> s(300);
    std::iota(s.begin(), s.end(), std::size_t(0));
    s.insert(s.end(), {1000, 4097, 100003});
    return s;
}();

template <typename T, typename ExPolicy>
void test_algorithms(ExPolicy const& policy)
{
    auto const below_two = hpx::bind_back(std::less<>(), T(2));
    auto const std_below_two = [](T const& v) { return v < T(2); };

    for (std::size_t const size : sizes)
    {
        // the values -1 to 3 in turn
        std::vector<T> c(size);
        std::generate(c.begin(), c.end(),
            [i = 0]() mutable { return static_cast<T>(i++ % 5 - 1); });

        HPX_TEST_EQ(hpx::count(policy, c.begin(), c.end(), T(2)),
            std::count(c.begin(), c.end(), T(2)));
        HPX_TEST_EQ(hpx::count(policy, c.begin(), c.end(), T(-1)),
            std::count(c.begin(), c.end(), T(-1)));
        HPX_TEST_EQ(hpx::count_if(policy, c.begin(), c.end(), below_two),
            std::count_if(c.begin(), c.end(), std_below_two));
        if constexpr (std::is_same_v<T, int>)
        {
            // (the element-wise loop, see mutable_less_than)
            HPX_TEST_EQ(
                hpx::count_if(policy, c.begin(), c.end(), mutable_less_than{}),
                std::count_if(c.begin(), c.end(), std_below_two));
        }

        // values of another type, for integral elements: -1 is equal to the
        // elements of -1 of a signed type, not to any unsigned element (255
        // for std::uint8_t), 255, 257 and 2^32 + 2 aren't equal to any
        // element of a narrower type, whatever their conversion to it gives
        // (-1 and 1 for std::int8_t, 2 for int)
        if constexpr (std::is_integral_v<T>)
        {
            for (std::int64_t const v : {std::int64_t(-1), std::int64_t(2),
                     std::int64_t(255), std::int64_t(257), std::int64_t(65537),
                     (std::int64_t(1) << 32) + 2})
            {
                HPX_TEST_EQ(hpx::count(policy, c.begin(), c.end(), v),
                    std::count(c.begin(), c.end(), v));
                // (unsigned elements as wide as int compare with an int
                // value as unsigned, which compilers warn about)
                if constexpr (std::is_signed_v<T> || sizeof(T) < sizeof(int))
                {
                    HPX_TEST_EQ(hpx::count(policy, c.begin(), c.end(), int(v)),
                        std::count(c.begin(), c.end(), int(v)));
                }
            }
        }
    }
}

// with the kernel, seq calls the predicate with packs, fewer times than
// there are elements; without it once for each element
template <typename T>
void test_calls()
{
    using iterator = typename std::vector<T>::iterator;
    constexpr bool kernel = detail::datapar_count_auto_applies<seq_policy,
        iterator, counted_less_than<T>, hpx::identity>();
    constexpr bool referenced_kernel =
        detail::datapar_count_auto_applies<seq_policy, iterator,
            std::reference_wrapper<referenced_less_than<T> const>,
            hpx::identity>();
    static_assert(referenced_kernel == kernel);

    for (std::size_t const size : {std::size_t(256), std::size_t(1000)})
    {
        std::vector<T> c(size, T(1));
        std::size_t calls = 0;
        HPX_TEST_EQ(hpx::count_if(hpx::execution::seq, c.begin(), c.end(),
                        counted_less_than<T>{T(2), &calls}),
            static_cast<std::ptrdiff_t>(size));
        if constexpr (kernel)
        {
            HPX_TEST_LT(calls, size);
        }
        else
        {
            HPX_TEST_EQ(calls, size);
        }

        // the kernel calls the caller's predicate, not a copy of it
        referenced_less_than<T> const pred(T(2));
        HPX_TEST_EQ(hpx::count_if(hpx::execution::seq, c.begin(), c.end(),
                        std::cref(pred)),
            static_cast<std::ptrdiff_t>(size));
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

template <typename T>
void test_type()
{
    using namespace hpx::execution;
    test_algorithms<T>(seq);
    test_algorithms<T>(par);
    test_algorithms<T>(
        par.with(hpx::execution::experimental::static_chunk_size(17)));
    test_calls<T>();
}

int hpx_main()
{
    test_type<std::int8_t>();
    test_type<std::int16_t>();
    test_type<int>();
    test_type<std::uint8_t>();
    test_type<std::uint16_t>();
    test_type<std::uint32_t>();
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
