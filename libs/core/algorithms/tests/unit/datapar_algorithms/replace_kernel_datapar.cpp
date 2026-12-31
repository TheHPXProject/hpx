//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// replace (replace_if with compare_to) called with the policies other than
// the vectorpack ones runs the datapar kernel with to_simd(policy) where the
// result can't differ from the element-wise loop (datapar_replace_applies).
// Check which calls do, and the results against the element-wise
// replacement, also for old values of other integral types. (With the
// emulation, these policies keep the element-wise loop.)

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <limits>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace detail = hpx::parallel::detail;

template <typename ExPolicy, typename T, typename Old = T, typename New = T,
    typename Proj = hpx::identity,
    typename Iter = typename std::vector<T>::iterator>
constexpr bool kernel = detail::datapar_replace_applies<ExPolicy, Iter, Iter,
    detail::compare_to<Old>, New, Proj>();

template <typename ExPolicy, typename T, typename Out = T,
    typename OutIter = typename std::vector<Out>::iterator,
    typename Iter = typename std::vector<T>::iterator>
constexpr bool copy_kernel = detail::datapar_replace_copy_applies<ExPolicy,
    Iter, Iter, OutIter, detail::compare_to<T>, T, hpx::identity>();

using seq_policy = hpx::execution::sequenced_policy;
using par_policy = hpx::execution::parallel_policy;
using par_unseq_policy = hpx::execution::parallel_unsequenced_policy;
using simd_policy = hpx::execution::simd_policy;
using par_simd_policy = hpx::execution::par_simd_policy;

#if defined(HPX_HAVE_DATAPAR_DEFAULT_STD_EXPERIMENTAL_SIMD) ||                 \
    defined(HPX_HAVE_DATAPAR_DEFAULT_EVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_SVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_STD_SIMD) ||                              \
    defined(HPX_HAVE_DATAPAR_DEFAULT_RVV)
inline constexpr bool takes_kernel = true;

static_assert(kernel<seq_policy, int>);
static_assert(kernel<par_policy, double>);
static_assert(kernel<par_unseq_policy, std::uint8_t>);
static_assert(kernel<seq_policy, std::int64_t, int>);
static_assert(kernel<seq_policy, std::int8_t, int>);
static_assert(kernel<seq_policy, float, float, double>);
static_assert(kernel<seq_policy, int, int, int, std::identity>);
static_assert(kernel<seq_policy, int, int, int, hpx::identity, int*>);
static_assert(
    kernel<std::decay_t<decltype(hpx::execution::par(hpx::execution::task))>,
        int>);
static_assert(copy_kernel<seq_policy, int>);
static_assert(copy_kernel<par_policy, double>);
#elif defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
inline constexpr bool takes_kernel = false;

// the emulation runs each pack operation as a loop over the lanes, slower
// than the element-wise loop
static_assert(!kernel<seq_policy, int>);
static_assert(!kernel<par_policy, double>);
static_assert(!copy_kernel<seq_policy, int>);
#else
inline constexpr bool takes_kernel = false;
#endif

// the vectorpack policies always take the kernel where the iterator allows
static_assert(!kernel<simd_policy, int>);
static_assert(!kernel<par_simd_policy, int>);

// not for value types the backends don't put into packs, for old values
// compared in another type than the element type (other than integral
// ones for integral elements), for new values that aren't arithmetic or of
// the element type, for projections, for ranges that aren't contiguous and
// for volatile elements
struct to_int
{
    operator int() const
    {
        return 3;
    }
};

static_assert(!kernel<seq_policy, bool>);
static_assert(!kernel<seq_policy, long double>);
static_assert(!kernel<seq_policy, double, int>);
static_assert(!kernel<seq_policy, float, double>);
static_assert(!kernel<seq_policy, int, double>);
// a floating point new value for integral elements: the kernel would convert
// it before it knows whether an element matches
static_assert(!kernel<seq_policy, int, int, double>);
static_assert(!kernel<seq_policy, std::int64_t, std::int64_t, float>);
static_assert(!kernel<seq_policy, int, int, to_int>);
static_assert(!kernel<seq_policy, int, int, int, std::negate<>>);
static_assert(!kernel<seq_policy, int, int, int, hpx::identity,
    std::deque<int>::iterator>);
static_assert(!kernel<seq_policy, int, int, int, hpx::identity, int volatile*>);

// replace_if with a transparent comparison bound to a value of the element
// type
template <typename ExPolicy, typename T, typename F>
constexpr bool if_kernel =
    detail::datapar_replace_applies<ExPolicy, typename std::vector<T>::iterator,
        typename std::vector<T>::iterator, F, T, hpx::identity>();

template <typename Op, typename V>
using bound_front_t =
    decltype(hpx::bind_front(std::declval<Op>(), std::declval<V>()));
template <typename Op, typename V>
using bound_back_t =
    decltype(hpx::bind_back(std::declval<Op>(), std::declval<V>()));

#if defined(HPX_HAVE_DATAPAR_DEFAULT_STD_EXPERIMENTAL_SIMD) ||                 \
    defined(HPX_HAVE_DATAPAR_DEFAULT_EVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_SVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_STD_SIMD) ||                              \
    defined(HPX_HAVE_DATAPAR_DEFAULT_RVV)
static_assert(if_kernel<seq_policy, int, bound_front_t<std::less<>, int>>);
static_assert(
    if_kernel<par_policy, double, bound_back_t<std::equal_to<>, double>>);
static_assert(if_kernel<seq_policy, float,
    bound_front_t<hpx::parallel::detail::greater_equal, float>>);

// typed comparisons of the element type, with values that convert to it
static_assert(if_kernel<seq_policy, int, bound_front_t<std::less<int>, int>>);
static_assert(
    if_kernel<par_policy, int, bound_back_t<std::equal_to<int>, long long>>);
static_assert(if_kernel<seq_policy, double,
    bound_back_t<std::greater_equal<double>, float>>);

// std::ranges comparisons (they don't take packs, the kernel compares with
// the operation of hpx::parallel::detail that compares as they do)
static_assert(
    if_kernel<seq_policy, int, bound_back_t<std::ranges::less_equal, int>>);
#endif

// std::ranges::less_equal and greater_equal differ from <= and >= for NaN
static_assert(!if_kernel<seq_policy, double,
    bound_back_t<std::ranges::less_equal, double>>);
static_assert(!if_kernel<seq_policy, float,
    bound_front_t<std::ranges::greater_equal, float>>);

// predicates marked with hpx::simd_safe, that give the mask of a pack
struct is_less_than_one
{
    template <typename V>
    auto operator()(V const& v) const
    {
        return v < V(1);
    }
};
using marked_predicate = decltype(hpx::simd_safe(is_less_than_one{}));

// marked, but gives a bool for a pack
struct gives_bool
{
    template <typename V>
    bool operator()(V const&) const
    {
        return true;
    }
};

#if defined(HPX_HAVE_DATAPAR_DEFAULT_STD_EXPERIMENTAL_SIMD) ||                 \
    defined(HPX_HAVE_DATAPAR_DEFAULT_EVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_SVE) ||                                   \
    defined(HPX_HAVE_DATAPAR_DEFAULT_STD_SIMD) ||                              \
    defined(HPX_HAVE_DATAPAR_DEFAULT_RVV)
static_assert(if_kernel<seq_policy, int, marked_predicate>);
static_assert(if_kernel<par_policy, double, marked_predicate>);
#endif
static_assert(!if_kernel<seq_policy, int, is_less_than_one>);
static_assert(
    !if_kernel<seq_policy, int, decltype(hpx::simd_safe(gives_bool{}))>);
// the conversion of the new value stays the assignment's
static_assert(
    !detail::datapar_replace_applies<seq_policy, std::vector<int>::iterator,
        std::vector<int>::iterator, marked_predicate, double, hpx::identity>());

// not for other predicates, even ones that compare: typed comparisons of
// other types (they convert the elements), values of other types for
// transparent comparisons (the comparison converts them), several bound
// values, lambdas
using int_iterator = std::vector<int>::iterator;
static_assert(!detail::datapar_replace_applies<seq_policy, int_iterator,
    int_iterator, std::equal_to<>, int, hpx::identity>());
static_assert(
    !if_kernel<seq_policy, int, bound_front_t<std::less<long long>, int>>);
static_assert(!if_kernel<seq_policy, std::int8_t,
    bound_front_t<std::equal_to<int>, std::int8_t>>);
static_assert(!if_kernel<seq_policy, int, bound_front_t<std::less<>, long>>);
static_assert(
    !if_kernel<seq_policy, double, bound_front_t<std::less<>, float>>);
// a value of a class type, even one that converts to the element type: its
// implicit conversion (the comparison's) and its static_cast may differ
struct converts_differently
{
    // NOLINTNEXTLINE(google-explicit-constructor)
    operator short() const
    {
        return 1;
    }
    explicit operator int() const
    {
        return 2;
    }
};
static_assert(!if_kernel<seq_policy, int,
    bound_back_t<std::equal_to<int>, converts_differently>>);
// a floating point value for integral elements: the kernel would convert it
// before it knows whether it compares any element
static_assert(
    !if_kernel<seq_policy, int, bound_back_t<std::equal_to<int>, double>>);
inline constexpr auto less_than_one = [](int x) { return x < 1; };
static_assert(
    !if_kernel<seq_policy, int, std::decay_t<decltype(less_than_one)>>);

// replace_copy: not into ranges of another value type, that aren't
// contiguous or of volatile elements
static_assert(!copy_kernel<seq_policy, int, std::int64_t>);
static_assert(!copy_kernel<seq_policy, int, int, std::deque<int>::iterator>);
static_assert(!copy_kernel<seq_policy, int, int, int volatile*>);

///////////////////////////////////////////////////////////////////////////////
template <typename T>
constexpr std::size_t lanes_of = hpx::parallel::traits::vector_pack_size_v<
    hpx::parallel::traits::vector_pack_type_t<T, 0>>;

// The same bytes (-0.0 and 0.0 compare equal).
template <typename T>
bool same_bytes(std::vector<T> const& a, std::vector<T> const& b)
{
    return a.size() == b.size() &&
        (a.empty() ||
            std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
}

// elements 0, 1, 2, 0, 1, 2, ...
template <typename T>
std::vector<T> make_values(std::size_t size)
{
    std::vector<T> v(size);
    for (std::size_t i = 0; i != size; ++i)
    {
        v[i] = static_cast<T>(i % 3);
    }
    return v;
}

template <typename T, typename Old, typename New>
void replace_elementwise(std::vector<T>& v, std::size_t first, std::size_t last,
    Old const old_value, New const new_value)
{
    for (std::size_t i = first; i != last; ++i)
    {
        if (v[i] == old_value)
        {
            v[i] = static_cast<T>(new_value);
        }
    }
}

// all counts up to a few packs, at every offset into a pack, the elements
// around the range unchanged
template <typename ExPolicy, typename T, typename Old, typename New>
void test_positions(
    ExPolicy&& policy, std::vector<T> const& init, Old old_value, New new_value)
{
    constexpr std::size_t lanes = lanes_of<T>;
    std::size_t const max_count = 4 * lanes + 3;
    HPX_TEST(init.size() >= max_count + 2 * lanes);

    for (std::size_t offset = 0; offset != lanes; ++offset)
    {
        for (std::size_t count = 0; count <= max_count; ++count)
        {
            std::vector<T> expected = init;
            replace_elementwise(
                expected, offset, offset + count, old_value, new_value);

            // (hpx::replace takes values of one type)
            if constexpr (std::is_same_v<Old, New>)
            {
                std::vector<T> v = init;
                auto const first =
                    v.begin() + static_cast<std::ptrdiff_t>(offset);
                auto const last = first + static_cast<std::ptrdiff_t>(count);
                hpx::replace(policy, first, last, old_value, new_value);
                HPX_TEST(same_bytes(v, expected));
            }

            std::vector<T> r = init;
            auto const first_r =
                r.begin() + static_cast<std::ptrdiff_t>(offset);
            auto const last_r = first_r + static_cast<std::ptrdiff_t>(count);
            HPX_TEST(hpx::ranges::replace(policy, first_r, last_r, old_value,
                         new_value) == last_r);
            HPX_TEST(same_bytes(r, expected));

            // replace_copy writes the replaced range at the same offset of
            // an output range, the elements around it unchanged
            std::vector<T> expected_copy(init.size(), T(7));
            std::copy(expected.begin() + static_cast<std::ptrdiff_t>(offset),
                expected.begin() + static_cast<std::ptrdiff_t>(offset + count),
                expected_copy.begin() + static_cast<std::ptrdiff_t>(offset));

            auto const in_first =
                init.begin() + static_cast<std::ptrdiff_t>(offset);
            auto const in_last = in_first + static_cast<std::ptrdiff_t>(count);

            if constexpr (std::is_same_v<Old, New>)
            {
                std::vector<T> c(init.size(), T(7));
                auto const dest =
                    c.begin() + static_cast<std::ptrdiff_t>(offset);
                HPX_TEST(hpx::replace_copy(policy, in_first, in_last, dest,
                             old_value, new_value) ==
                    dest + static_cast<std::ptrdiff_t>(count));
                HPX_TEST(same_bytes(c, expected_copy));
            }

            std::vector<T> cr(init.size(), T(7));
            auto const dest_r =
                cr.begin() + static_cast<std::ptrdiff_t>(offset);
            auto const result = hpx::ranges::replace_copy(
                policy, in_first, in_last, dest_r, old_value, new_value);
            HPX_TEST(result.in == in_last);
            HPX_TEST(result.out == dest_r + static_cast<std::ptrdiff_t>(count));
            HPX_TEST(same_bytes(cr, expected_copy));
        }
    }
}

// large ranges, with partitioning
template <typename ExPolicy, typename T, typename Old, typename New>
void test_large(ExPolicy&& policy, Old old_value, New new_value)
{
    for (std::size_t size : {std::size_t(1000), std::size_t(100003)})
    {
        std::vector<T> const init = make_values<T>(size);
        std::vector<T> expected = init;
        replace_elementwise(expected, 0, size, old_value, new_value);

        if constexpr (std::is_same_v<Old, New>)
        {
            std::vector<T> v = init;
            hpx::replace(policy, v.begin(), v.end(), old_value, new_value);
            HPX_TEST(same_bytes(v, expected));
        }

        std::vector<T> r = init;
        HPX_TEST(
            hpx::ranges::replace(policy, r, old_value, new_value) == r.end());
        HPX_TEST(same_bytes(r, expected));

        std::vector<T> c(size);
        HPX_TEST(hpx::ranges::replace_copy(
                     policy, init, c.begin(), old_value, new_value)
                     .out == c.end());
        HPX_TEST(same_bytes(c, expected));
    }
}

template <typename T, typename Old, typename New>
void test_values(std::vector<T> const& init, Old old_value, New new_value)
{
    using namespace hpx::execution;

    test_positions<sequenced_policy const&>(seq, init, old_value, new_value);
    test_positions<parallel_policy const&>(par, init, old_value, new_value);
    test_positions<parallel_unsequenced_policy const&>(
        par_unseq, init, old_value, new_value);
    test_positions<simd_policy const&>(simd, init, old_value, new_value);

    test_large<sequenced_policy const&, T>(seq, old_value, new_value);
    test_large<parallel_policy const&, T>(par, old_value, new_value);
    test_large<parallel_unsequenced_policy const&, T>(
        par_unseq, old_value, new_value);
    test_large<par_simd_policy const&, T>(par_simd, old_value, new_value);
}

// replace_if and replace_copy_if with a predicate, against the element-wise
// replacement
template <typename ExPolicy, typename T, typename F>
void test_if(ExPolicy&& policy, std::vector<T> const& init, F const& pred,
    T const new_value)
{
    std::vector<T> expected = init;
    for (auto& e : expected)
    {
        if (pred(e))
        {
            e = new_value;
        }
    }

    std::vector<T> v = init;
    hpx::replace_if(policy, v.begin(), v.end(), pred, new_value);
    HPX_TEST(same_bytes(v, expected));

    std::vector<T> c(init.size());
    HPX_TEST(hpx::replace_copy_if(policy, init.begin(), init.end(), c.begin(),
                 pred, new_value) == c.end());
    HPX_TEST(same_bytes(c, expected));

    // into an output aligned differently from the input
    std::vector<T> d(init.size() + 1, T(7));
    HPX_TEST(hpx::replace_copy_if(policy, init.begin(), init.end(),
                 d.begin() + 1, pred, new_value) == d.end());
    HPX_TEST(d.front() == T(7));
    HPX_TEST(same_bytes(std::vector<T>(d.begin() + 1, d.end()), expected));

    // at every offset into a pack
    for (std::size_t offset = 1; offset < lanes_of<T> && offset < init.size();
        ++offset)
    {
        std::vector<T> w = init;
        std::vector<T> expected_w = init;
        auto const first = static_cast<std::ptrdiff_t>(offset);
        for (std::size_t i = offset; i != init.size(); ++i)
        {
            expected_w[i] = expected[i];
        }
        hpx::replace_if(policy, w.begin() + first, w.end(), pred, new_value);
        HPX_TEST(same_bytes(w, expected_w));
    }
}

template <typename T, typename F>
void test_if_values(std::vector<T> const& init, F const& pred, T new_value)
{
    using namespace hpx::execution;

    test_if(seq, init, pred, new_value);
    test_if(par, init, pred, new_value);
    test_if(par_unseq, init, pred, new_value);
    test_if(simd, init, pred, new_value);
    test_if(par_simd, init, pred, new_value);
}

template <typename T>
void test_bound(T value, T new_value)
{
    for (std::size_t size : {6 * lanes_of<T> + 3, std::size_t(100003)})
    {
        std::vector<T> const init = make_values<T>(size);
        test_if_values(init, hpx::bind_front(std::less<>(), value), new_value);
        test_if_values(init, hpx::bind_back(std::less<>(), value), new_value);
        test_if_values(
            init, hpx::bind_front(std::equal_to<>(), value), new_value);
        test_if_values(
            init, hpx::bind_back(std::not_equal_to<>(), value), new_value);
        test_if_values(init,
            hpx::bind_front(hpx::parallel::detail::greater_equal(), value),
            new_value);

        // typed comparisons of the element type, also with a value of a
        // narrower integral type, which they convert (floating point
        // values keep their type: -Wdouble-promotion rejects float to
        // double)
        using narrower_type =
            std::conditional_t<std::is_floating_point_v<T> || sizeof(T) == 1, T,
                std::uint8_t>;
        test_if_values(init, hpx::bind_front(std::less<T>(), value), new_value);
        test_if_values(
            init, hpx::bind_back(std::equal_to<T>(), value), new_value);
        test_if_values(init,
            hpx::bind_back(
                std::greater_equal<T>(), static_cast<narrower_type>(value)),
            new_value);

        // std::ranges::less_equal is !(b < a): the same as <= for integers
        // only (see datapar_comparison_of); for floating point it keeps the
        // element-wise loop, and it doesn't take packs
        auto const less_equal =
            hpx::bind_back(std::ranges::less_equal(), value);
        if constexpr (std::is_floating_point_v<T>)
        {
            static_assert(!if_kernel<hpx::execution::sequenced_policy, T,
                decltype(less_equal)>);
            test_if(hpx::execution::seq, init, less_equal, new_value);
            test_if(hpx::execution::par, init, less_equal, new_value);
            test_if(hpx::execution::par_unseq, init, less_equal, new_value);
        }
        else
        {
            test_if_values(init, less_equal, new_value);
        }
    }
}

// a predicate marked with hpx::simd_safe, that counts its calls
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

template <typename T>
void test_marked(T value, T new_value)
{
    for (std::size_t size : {std::size_t(0), std::size_t(1), lanes_of<T>,
             6 * lanes_of<T> + 3, std::size_t(100003)})
    {
        auto const pred = [value](auto const& v) {
            return v < std::decay_t<decltype(v)>(value);
        };
        test_if_values(make_values<T>(size), hpx::simd_safe(pred), new_value);
    }

    // the kernel calls it with packs, copying as well
    constexpr std::size_t size = 100 * lanes_of<T>;
    std::vector<T> v = make_values<T>(size);
    std::vector<T> c(size);
    std::size_t calls = 0;
    counted_less_than<T> const counted{value, &calls};
    bool const kernel =
        if_kernel<hpx::execution::sequenced_policy, T, counted_less_than<T>>;

    hpx::replace_copy_if(
        hpx::execution::seq, v.begin(), v.end(), c.begin(), counted, new_value);
    HPX_TEST_EQ(calls < size, kernel && lanes_of<T> != 1);

    calls = 0;
    hpx::replace_if(
        hpx::execution::seq, v.begin(), v.end(), counted, new_value);
    HPX_TEST_EQ(calls < size, kernel && lanes_of<T> != 1);
    HPX_TEST(same_bytes(v, c));
}

// a predicate that gives the mask of packs of another element type
template <typename T>
struct other_mask
{
    T value;

    template <typename V>
    auto operator()(V const& v) const
    {
        if constexpr (hpx::parallel::traits::is_vector_pack_v<V>)
        {
            using other = std::conditional_t<std::is_integral_v<T>, float, int>;
            using pack = hpx::parallel::traits::vector_pack_type_t<other,
                hpx::parallel::traits::vector_pack_size_v<V>>;
            return pack(other(0)) < pack(other(1));
        }
        else
        {
            return v < value;
        }
    }
};

// a result that converts to bool only explicitly
struct explicit_bool
{
    bool value;

    explicit operator bool() const
    {
        return value;
    }
};

// a predicate that gives such a result for an element, and a mask for a pack
template <typename T>
struct explicit_result
{
    T value;

    template <typename V>
    auto operator()(V const& v) const
    {
        if constexpr (hpx::parallel::traits::is_vector_pack_v<V>)
        {
            return v < V(value);
        }
        else
        {
            return explicit_bool{v < value};
        }
    }
};

// The kernel can't use the results of such predicates, the elements are tested
// one by one.
template <typename T, template <typename> typename Pred>
void test_other_result()
{
    auto const test = [](auto const& policy) {
        std::vector<T> v = make_values<T>(6 * lanes_of<T> + 3);
        std::vector<T> expected = v;
        std::vector<T> c(v.size());
        auto const marked = hpx::simd_safe(Pred<T>{T(3)});

        std::replace_if(
            expected.begin(), expected.end(),
            [](T const x) { return x < T(3); }, T(7));
        hpx::replace_copy_if(
            policy, v.begin(), v.end(), c.begin(), marked, T(7));
        hpx::replace_if(policy, v.begin(), v.end(), marked, T(7));
        HPX_TEST(c == expected);
        HPX_TEST(v == expected);
    };
    test(hpx::execution::seq);
    test(hpx::execution::par);
}

template <typename T, typename Old, typename New>
void test_value(Old old_value, New new_value)
{
    constexpr std::size_t size = 6 * lanes_of<T> + 3;
    test_values(make_values<T>(size), old_value, new_value);
}

///////////////////////////////////////////////////////////////////////////////
// a new value that is an array (a string literal for std::string elements):
// the parallel algorithms keep a copy of it
void test_string_literal()
{
    std::vector<std::string> const init = {"a", "b", "a", "c", "a"};
    std::vector<std::string> const expected = {"new", "b", "new", "c", "new"};
    auto const is_a = [](std::string const& s) { return s == "a"; };

    std::vector<std::string> v = init;
    hpx::replace_if(hpx::execution::par, v.begin(), v.end(), is_a, "new");
    HPX_TEST(v == expected);

    std::vector<std::string> c(init.size());
    hpx::replace_copy_if(
        hpx::execution::par, init.begin(), init.end(), c.begin(), is_a, "new");
    HPX_TEST(c == expected);

    std::vector<std::string> t = init;
    hpx::replace_if(hpx::execution::par(hpx::execution::task), t.begin(),
        t.end(), is_a, "new")
        .get();
    HPX_TEST(t == expected);

    std::vector<std::string> tc(init.size());
    hpx::replace_copy_if(hpx::execution::par(hpx::execution::task),
        init.begin(), init.end(), tc.begin(), is_a, "new")
        .get();
    HPX_TEST(tc == expected);

    // an old value that is an array
    std::vector<std::string> r = init;
    hpx::ranges::replace(r, "a", std::string("new"));
    HPX_TEST(r == expected);

    std::vector<std::string> rp = init;
    hpx::ranges::replace(hpx::execution::par, rp, "a", std::string("new"));
    HPX_TEST(rp == expected);

    std::vector<std::string> rc(init.size());
    hpx::ranges::replace_copy(
        hpx::execution::par, init, rc.begin(), "a", std::string("new"));
    HPX_TEST(rc == expected);
}

// a predicate that takes its argument as a non-const lvalue only: the
// vector kernel of replace_copy_if calls it with the loaded packs
struct is_zero_mutable
{
    template <typename T>
        requires(!std::is_const_v<T>)
    auto operator()(T& x) const
    {
        return x == T(0);
    }
};

void test_mutable_predicate()
{
    std::vector<int> init = make_values<int>(6 * lanes_of<int> + 3);
    std::vector<int> expected = init;
    replace_elementwise(expected, 0, expected.size(), 0, 9);

    std::vector<int> c(init.size());
    hpx::ranges::replace_copy_if(
        hpx::execution::simd, init, c.begin(), is_zero_mutable(), 9);
    HPX_TEST(c == expected);
}

// an output range that isn't contiguous: the elements are stored one by one
void test_deque_output()
{
    std::vector<int> const init = make_values<int>(6 * lanes_of<int> + 3);
    std::vector<int> expected = init;
    replace_elementwise(expected, 0, expected.size(), 1, 7);

    for (std::size_t offset = 0; offset != 2 * lanes_of<int>; ++offset)
    {
        std::deque<int> d(init.size() + offset, -1);
        auto const dest = d.begin() + static_cast<std::ptrdiff_t>(offset);
        auto const result = hpx::ranges::replace_copy_if(hpx::execution::simd,
            init, dest, hpx::bind_back(std::equal_to<>(), 1), 7);
        HPX_TEST(result.out == d.end());
        HPX_TEST(std::equal(dest, d.end(), expected.begin(), expected.end()));
    }
}

// an empty range copied to the end of the output
void test_empty_copy()
{
    std::vector<int> const init;
    std::vector<int> c(4, -1);
    auto const result = hpx::ranges::replace_copy_if(hpx::execution::simd, init,
        c.end(), hpx::bind_back(std::equal_to<>(), 1), 7);
    HPX_TEST(result.out == c.end());
    HPX_TEST((c == std::vector<int>(4, -1)));
}

int hpx_main()
{
    // old values of the element type
    test_value<int>(1, 7);
    test_value<std::uint8_t>(
        static_cast<std::uint8_t>(2), static_cast<std::uint8_t>(0xab));
    test_value<std::int64_t>(std::int64_t(0), std::int64_t(-5));
    test_value<float>(1.0f, 2.5f);
    test_value<double>(2.0, -1.5);

    // old values of other integral types: compared in the common type
    test_value<std::int64_t>(1, 9);
    test_value<std::int8_t>(2, static_cast<std::int8_t>(100));
    test_value<std::int16_t>(std::int64_t(1), static_cast<std::int16_t>(3));

    // old values no element can be equal to: nothing is replaced
    test_value<std::int8_t>(258, static_cast<std::int8_t>(9));
    test_value<std::uint8_t>(-1, static_cast<std::uint8_t>(9));
    test_value<std::int16_t>(std::int64_t(65537), static_cast<std::int16_t>(3));

    // old values whose conversion to the element type is equal to elements
    // that aren't equal to the old value: nothing is replaced (an element
    // -1 isn't equal to 255 or 65535, they are compared in int; 255 as an int
    // rather than an unsigned char, which clang-tidy doesn't let us compare
    // with a signed char)
    {
        std::vector<std::int8_t> init =
            make_values<std::int8_t>(6 * lanes_of<std::int8_t> + 3);
        for (std::size_t i = 0; i < init.size(); i += 4)
        {
            init[i] = -1;
        }
        test_values(init, 255, static_cast<std::int8_t>(9));
        test_values(init, static_cast<std::uint16_t>(65535),
            static_cast<std::int8_t>(9));
    }

    // a new value of another arithmetic type, converted as by the assignment
    test_value<int>(2, static_cast<std::int16_t>(-3));

    // -0.0 and 0.0 are equal, NaN is equal to nothing
    {
        std::vector<double> init =
            make_values<double>(6 * lanes_of<double> + 3);
        for (std::size_t i = 0; i < init.size(); i += 4)
        {
            init[i] = -0.0;
        }
        test_values(init, 0.0, 5.0);
        test_values(init, -0.0, 5.0);

        init[1] = std::numeric_limits<double>::quiet_NaN();
        test_values(init, std::numeric_limits<double>::quiet_NaN(), 5.0);
    }

    // replace_if with comparisons bound to a value
    test_bound<int>(1, 7);
    test_bound<std::uint8_t>(
        static_cast<std::uint8_t>(1), static_cast<std::uint8_t>(9));
    test_bound<double>(1.0, -2.5);
    test_bound<float>(std::numeric_limits<float>::quiet_NaN(), 4.0f);

    // replace_if with predicates marked with hpx::simd_safe
    test_marked<int>(1, 7);
    test_marked<std::uint8_t>(
        static_cast<std::uint8_t>(1), static_cast<std::uint8_t>(9));
    test_marked<double>(1.0, -2.5);
    test_other_result<int, other_mask>();
    test_other_result<float, other_mask>();
    test_other_result<int, explicit_result>();
    test_other_result<float, explicit_result>();

    test_string_literal();
    test_mutable_predicate();
    test_deque_output();
    test_empty_copy();

    HPX_TEST((takes_kernel == kernel<seq_policy, int>) );

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
