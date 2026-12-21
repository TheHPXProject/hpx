//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The algorithms use the packs of the policy's backend (see
// policy_datapar_backend_t). The backend defined here has packs of one lane
// only, the elements themselves, whatever the configured backend is: no
// function passed to an algorithm may see one of the configured backend's
// packs, and the results are those of the sequential algorithms.
//
// A second backend has no packs at all and doesn't name a type for them, for
// instance because its executor runs the vectorized code elsewhere: the
// ordinary policies run their scalar loops for it. (With the vectorpack
// policies, a backend without packs has to name the elements themselves as its
// packs, as the first one does for double.)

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
#include <utility>
#include <vector>

namespace ex = hpx::execution;
namespace traits = hpx::parallel::traits;

///////////////////////////////////////////////////////////////////////////////
struct one_lane_backend
{
};

template <>
struct hpx::parallel::traits::is_datapar_backend<one_lane_backend>
  : std::true_type
{
};

template <>
struct hpx::parallel::traits::datapar_backend_traits<one_lane_backend>
{
    static constexpr bool has_fast_pack_operations = false;
    static constexpr bool has_fast_interleave = false;
    static constexpr bool has_bitonic_network = false;
    static constexpr bool fills_with_memset = false;

    // (no packs of double)
    template <typename T>
    static constexpr bool has_packs_of = !std::is_same_v<T, double>;

    template <typename T>
    static constexpr bool loads_value_type = has_packs_of<T>;

    template <typename T>
    static constexpr bool stores_value_type = has_packs_of<T>;
};

template <typename T, std::size_t N, typename Abi>
struct hpx::parallel::traits::backend_vector_pack_type<one_lane_backend, T, N,
    Abi>
{
    using type = T;
};

///////////////////////////////////////////////////////////////////////////////
// (backend_vector_pack_type isn't specialized for it)
struct no_packs_backend
{
};

template <>
struct hpx::parallel::traits::is_datapar_backend<no_packs_backend>
  : std::true_type
{
};

template <>
struct hpx::parallel::traits::datapar_backend_traits<no_packs_backend>
{
    static constexpr bool has_fast_pack_operations = false;
    static constexpr bool has_fast_interleave = false;
    static constexpr bool has_bitonic_network = false;
    static constexpr bool fills_with_memset = false;

    template <typename T>
    static constexpr bool has_packs_of = false;

    template <typename T>
    static constexpr bool loads_value_type = false;

    template <typename T>
    static constexpr bool stores_value_type = false;
};

// an executor whose work runs on that backend
struct no_packs_executor : ex::parallel_executor
{
    using datapar_backend = no_packs_backend;
};

template <>
struct hpx::execution::experimental::is_bulk_one_way_executor<no_packs_executor>
  : std::true_type
{
};

template <>
struct hpx::execution::experimental::is_bulk_two_way_executor<no_packs_executor>
  : std::true_type
{
};

static_assert(std::is_same_v<
    traits::policy_datapar_backend_t<decltype(ex::par.on(no_packs_executor{}))>,
    no_packs_backend>);

///////////////////////////////////////////////////////////////////////////////
// the number of calls with packs
std::atomic<std::size_t> pack_calls(0);

template <typename... Vs>
void record() noexcept
{
    if constexpr ((traits::is_vector_pack_v<std::decay_t<Vs>> || ...))
    {
        ++pack_calls;
    }
}

// Calls F and records whether it was given packs. The algorithms don't know
// this function, as opposed to F itself.
template <typename F>
struct recorded
{
    F f;

    template <typename... Vs>
    constexpr auto operator()(Vs const&... vs) const -> decltype(f(vs...))
    {
        record<Vs...>();
        return f(vs...);
    }
};

struct as_is
{
    template <typename F>
    constexpr F operator()(F f) const
    {
        return f;
    }
};

struct with_record
{
    template <typename F>
    constexpr recorded<F> operator()(F f) const
    {
        return recorded<F>{f};
    }
};

// compares with a value, for elements and for packs
template <typename T, typename Op>
struct compare_to
{
    T value;

    template <typename V>
    constexpr auto operator()(V const& v) const -> decltype(Op{}(v, V(value)))
    {
        return Op{}(v, V(value));
    }
};

template <typename T, typename Op>
compare_to<T, Op> to(Op, T value)
{
    return {value};
}

// (generate names the type to return)
template <typename T>
struct generate_value
{
    T value;

    // called by the ordinary policies
    constexpr T operator()() const
    {
        return value;
    }

    template <typename V>
    V operator()() const
    {
        record<V>();
        return V(value);
    }
};

///////////////////////////////////////////////////////////////////////////////
template <typename ExPolicy, typename T, typename Wrap>
void test_searches(ExPolicy const& policy, std::size_t count, Wrap wrap)
{
    std::vector<T> a(count);
    std::iota(a.begin(), a.end(), T(0));
    auto b = a;
    T const last = a.back();

    auto const less = wrap(std::less<>());
    auto const equal = wrap(std::equal_to<>());
    auto const is_last = wrap(to(std::equal_to<>(), last));
    auto const below_last = wrap(to(std::less<>(), last));
    auto const last_pos = std::prev(a.end());

    HPX_TEST(!hpx::all_of(policy, a.begin(), a.end(), below_last));
    HPX_TEST(hpx::any_of(policy, a.begin(), a.end(), is_last));
    HPX_TEST(!hpx::none_of(policy, a.begin(), a.end(), is_last));
    HPX_TEST_EQ(hpx::count(policy, a.begin(), a.end(), last), 1);
    HPX_TEST_EQ(hpx::count_if(policy, a.begin(), a.end(), below_last),
        std::ptrdiff_t(count - 1));

    HPX_TEST(hpx::find(policy, a.begin(), a.end(), last) == last_pos);
    HPX_TEST(hpx::find_if(policy, a.begin(), a.end(), is_last) == last_pos);
    HPX_TEST(
        hpx::find_if_not(policy, a.begin(), a.end(), below_last) == last_pos);

    std::vector<T> const tail(std::prev(a.end(), 3), a.end());
    HPX_TEST(hpx::find_end(policy, a.begin(), a.end(), tail.begin(), tail.end(),
                 equal) == std::prev(a.end(), 3));
    HPX_TEST(hpx::search(policy, a.begin(), a.end(), tail.begin(), tail.end(),
                 equal) == std::prev(a.end(), 3));
    HPX_TEST(hpx::find_first_of(policy, a.begin(), a.end(), tail.begin(),
                 tail.end(), equal) == std::prev(a.end(), 3));

    HPX_TEST(hpx::equal(policy, a.begin(), a.end(), b.begin(), b.end(), equal));
    HPX_TEST(!hpx::lexicographical_compare(
        policy, a.begin(), a.end(), b.begin(), b.end(), less));
    HPX_TEST(hpx::is_sorted(policy, a.begin(), a.end(), less));
    HPX_TEST(hpx::is_partitioned(policy, a.begin(), a.end(), below_last));

    HPX_TEST(hpx::min_element(policy, a.begin(), a.end(), less) == a.begin());
    HPX_TEST(hpx::max_element(policy, a.begin(), a.end(), less) == last_pos);
    auto const [mn, mx] = hpx::minmax_element(policy, a.begin(), a.end(), less);
    HPX_TEST(mn == a.begin());
    HPX_TEST(mx == last_pos);

    // and with the last elements being different or the same
    b.back() = b[count - 2];
    HPX_TEST(
        !hpx::equal(policy, a.begin(), a.end(), b.begin(), b.end(), equal));
    HPX_TEST(
        hpx::mismatch(policy, a.begin(), a.end(), b.begin(), b.end(), equal)
            .first == last_pos);
    HPX_TEST(hpx::lexicographical_compare(
        policy, b.begin(), b.end(), a.begin(), a.end(), less));
    HPX_TEST(hpx::adjacent_find(policy, b.begin(), b.end(), equal) ==
        std::prev(b.end(), 2));
    HPX_TEST(hpx::search_n(policy, b.begin(), b.end(), 2, b.back(), equal) ==
        std::prev(b.end(), 2));
    b.back() = T(0);
    HPX_TEST(hpx::is_sorted_until(policy, b.begin(), b.end(), less) ==
        std::prev(b.end()));

    std::vector<T> heap(a.rbegin(), a.rend());
    HPX_TEST(hpx::is_heap(policy, heap.begin(), heap.end(), less));
    heap.back() = T(heap.front() + 1);
    HPX_TEST(hpx::is_heap_until(policy, heap.begin(), heap.end(), less) ==
        std::prev(heap.end()));
}

template <typename ExPolicy, typename T, typename Wrap>
void test_numeric(ExPolicy const& policy, std::size_t count, Wrap wrap)
{
    std::vector<T> a(count);
    std::generate(a.begin(), a.end(), [i = 0]() mutable { return T(i++ % 7); });
    std::vector<T> b(count);
    std::vector<T> expected(count);

    auto const plus = wrap(std::plus<>());
    auto const minus = wrap(std::minus<>());
    auto const times = wrap(std::multiplies<>());
    auto const negate = wrap(std::negate<>());
    T const sum = std::accumulate(a.begin(), a.end(), T(0));

    HPX_TEST_EQ(hpx::reduce(policy, a.begin(), a.end(), T(0), plus), sum);
    HPX_TEST_EQ(
        hpx::transform_reduce(policy, a.begin(), a.end(), T(0), plus, negate),
        -sum);
    HPX_TEST_EQ(hpx::transform_reduce(
                    policy, a.begin(), a.end(), a.begin(), T(0), plus, times),
        std::inner_product(a.begin(), a.end(), a.begin(), T(0)));

    std::transform(a.begin(), a.end(), expected.begin(), std::negate<>());
    hpx::transform(policy, a.begin(), a.end(), b.begin(), negate);
    HPX_TEST(b == expected);

    std::transform(
        a.begin(), a.end(), a.begin(), expected.begin(), std::plus<>());
    hpx::transform(policy, a.begin(), a.end(), a.begin(), b.begin(), plus);
    HPX_TEST(b == expected);

    std::adjacent_difference(a.begin(), a.end(), expected.begin());
    hpx::adjacent_difference(policy, a.begin(), a.end(), b.begin(), minus);
    HPX_TEST(b == expected);

    std::partial_sum(a.begin(), a.end(), expected.begin());
    hpx::inclusive_scan(policy, a.begin(), a.end(), b.begin(), plus);
    HPX_TEST(b == expected);
}

template <typename ExPolicy, typename T, typename Wrap>
void test_modifying(ExPolicy const& policy, std::size_t count, Wrap wrap)
{
    // runs of three equal elements
    std::vector<T> a(count);
    std::generate(
        a.begin(), a.end(), [i = 0]() mutable { return T((i++ / 3) % 11); });
    std::vector<T> b(count);
    std::vector<T> expected(count);

    auto const less = wrap(std::less<>());
    auto const equal = wrap(std::equal_to<>());
    auto const is_five = wrap(to(std::equal_to<>(), T(5)));
    auto const five = to(std::equal_to<>(), T(5));

    hpx::fill(policy, b.begin(), b.end(), T(3));
    HPX_TEST_EQ(std::size_t(std::count(b.begin(), b.end(), T(3))), count);
    hpx::fill_n(policy, b.begin(), count, T(4));
    HPX_TEST_EQ(std::size_t(std::count(b.begin(), b.end(), T(4))), count);
    // (memset can store zeros)
    hpx::fill(policy, b.begin(), b.end(), T(0));
    HPX_TEST_EQ(std::size_t(std::count(b.begin(), b.end(), T(0))), count);
    std::fill(b.begin(), b.end(), T(1));
    hpx::fill_n(policy, b.begin(), count, T(0));
    HPX_TEST_EQ(std::size_t(std::count(b.begin(), b.end(), T(0))), count);
    hpx::generate(policy, b.begin(), b.end(), generate_value<T>{T(6)});
    HPX_TEST_EQ(std::size_t(std::count(b.begin(), b.end(), T(6))), count);

    hpx::copy(policy, a.begin(), a.end(), b.begin());
    HPX_TEST(a == b);
    std::fill(b.begin(), b.end(), T(0));
    hpx::copy_n(policy, a.begin(), count, b.begin());
    HPX_TEST(a == b);

    hpx::for_each(policy, b.begin(), b.end(), [](auto& v) {
        using V = std::decay_t<decltype(v)>;
        record<V>();
        v = v + V(T(1));
    });
    std::transform(
        a.begin(), a.end(), expected.begin(), [](T v) { return T(v + T(1)); });
    HPX_TEST(b == expected);

    auto const check_ends = [&](auto end, auto expected_end) {
        HPX_TEST(std::equal(b.begin(), end, expected.begin(), expected_end));
    };

    std::fill(b.begin(), b.end(), T(0));
    check_ends(hpx::copy_if(policy, a.begin(), a.end(), b.begin(), is_five),
        std::copy_if(a.begin(), a.end(), expected.begin(), five));
    check_ends(
        hpx::remove_copy_if(policy, a.begin(), a.end(), b.begin(), is_five),
        std::remove_copy_if(a.begin(), a.end(), expected.begin(), five));
    check_ends(hpx::unique_copy(policy, a.begin(), a.end(), b.begin(), equal),
        std::unique_copy(a.begin(), a.end(), expected.begin()));
    check_ends(
        hpx::replace_copy(policy, a.begin(), a.end(), b.begin(), T(5), T(50)),
        std::replace_copy(a.begin(), a.end(), expected.begin(), T(5), T(50)));
    check_ends(hpx::replace_copy_if(
                   policy, a.begin(), a.end(), b.begin(), is_five, T(60)),
        std::replace_copy_if(
            a.begin(), a.end(), expected.begin(), five, T(60)));

    b = expected = a;
    check_ends(hpx::unique(policy, b.begin(), b.end(), equal),
        std::unique(expected.begin(), expected.end()));
    // (the parallel remove_if can't be called with vectorpack policies)
    if constexpr (!hpx::is_parallel_execution_policy_v<ExPolicy>)
    {
        b = expected = a;
        check_ends(hpx::remove_if(policy, b.begin(), b.end(), is_five),
            std::remove_if(expected.begin(), expected.end(), five));
    }
    b = expected = a;
    hpx::replace(policy, b.begin(), b.end(), T(5), T(50));
    std::replace(expected.begin(), expected.end(), T(5), T(50));
    HPX_TEST(b == expected);
    b = expected = a;
    hpx::replace_if(policy, b.begin(), b.end(), is_five, T(60));
    std::replace_if(expected.begin(), expected.end(), five, T(60));
    HPX_TEST(b == expected);

    b = expected = a;
    hpx::sort(policy, b.begin(), b.end(), less);
    std::sort(expected.begin(), expected.end());
    HPX_TEST(b == expected);

    std::vector<T> merged(2 * count);
    std::vector<T> expected_merged(2 * count);
    hpx::merge(policy, b.begin(), b.end(), expected.begin(), expected.end(),
        merged.begin(), less);
    std::merge(b.begin(), b.end(), expected.begin(), expected.end(),
        expected_merged.begin());
    HPX_TEST(merged == expected_merged);

    // short ranges are sorted by the networks
    std::vector<T> few(a.begin(), a.begin() + 29);
    hpx::sort(policy, few.begin(), few.end(), less);
    HPX_TEST(std::is_sorted(few.begin(), few.end()));
}

///////////////////////////////////////////////////////////////////////////////
template <typename T, typename ExPolicy>
void test_algorithms(ExPolicy const& policy)
{
    using backend = traits::policy_datapar_backend_t<ExPolicy>;
    constexpr bool expect_packs =
        std::is_same_v<backend, traits::default_datapar_backend_t> &&
        traits::datapar_backend_traits<backend>::template has_packs_of<T>;

    auto const run = [&](auto wrap) {
        for (std::size_t const count : {31, 1007})
        {
            test_searches<ExPolicy, T>(policy, count, wrap);
            test_numeric<ExPolicy, T>(policy, count, wrap);
            test_modifying<ExPolicy, T>(policy, count, wrap);
        }
    };

    pack_calls = 0;
    run(as_is{});
    run(with_record{});

    if constexpr (expect_packs)
    {
        HPX_TEST_LT(std::size_t(0), pack_calls.load());
    }
    else
    {
        HPX_TEST_EQ(pack_calls.load(), std::size_t(0));
    }
}

int hpx_main()
{
    test_algorithms<int>(ex::simd);
    test_algorithms<float>(ex::par_simd);

#if !defined(HPX_HAVE_DATAPAR_DEFAULT_STD_SIMD)
    // not std::int64_t everywhere: some backends have no packs of it or can't
    // store them (std::simd: GCC 16 warns about uninitialized packs in the
    // sort networks of this type)
    test_algorithms<long long>(ex::simd);
    test_algorithms<long long>(ex::par_simd);
#endif

    test_algorithms<int>(ex::simd.with(one_lane_backend{}));
    test_algorithms<float>(ex::simd.with(one_lane_backend{}));
    test_algorithms<int>(ex::par_simd.with(one_lane_backend{}));
    test_algorithms<float>(ex::par_simd.with(one_lane_backend{}));

    // the backend has no packs of double
    test_algorithms<double>(ex::simd.with(one_lane_backend{}));
    test_algorithms<double>(ex::par_simd.with(one_lane_backend{}));

    // the backend has no packs at all
    test_algorithms<float>(ex::seq.with(no_packs_backend{}));
    test_algorithms<float>(ex::par.with(no_packs_backend{}));
    test_algorithms<int>(ex::par.on(no_packs_executor{}));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
