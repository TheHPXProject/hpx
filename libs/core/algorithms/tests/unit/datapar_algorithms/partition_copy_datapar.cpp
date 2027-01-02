//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// partition_copy gives the same results with the vector kernel as
// std::partition_copy: for all policies, for the predicates the policies take
// the kernel with and for the others, and without writing elements after the
// ones it copies. Predicates that may have side effects are called once for
// each element.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <iostream>
#include <iterator>
#include <limits>
#include <list>
#include <random>
#include <sstream>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace detail = hpx::parallel::detail;

template <typename ExPolicy, typename Pred, typename T = int,
    typename Iter = typename std::vector<T>::iterator,
    typename Proj = hpx::identity>
constexpr bool kernel =
    detail::datapar_partition_copy_applies<ExPolicy, Iter, Pred, Proj>();

using seq_policy = hpx::execution::sequenced_policy;
using par_policy = hpx::execution::parallel_policy;
using simd_policy = hpx::execution::simd_policy;
using par_simd_policy = hpx::execution::par_simd_policy;

// compares elements of type T, or packs of them, with 3
template <typename T>
struct is_small
{
    template <typename V>
    auto operator()(V const& v) const
    {
        return v < V(T(3));
    }
};

using less_than = decltype(hpx::bind_back(std::less<>(), 3));
using typed_less_than = decltype(hpx::bind_back(std::less<int>(), 3));
using marked = decltype(hpx::simd_safe(is_small<int>{}));
using scalar_only = bool (*)(int);

// the ordinary policies take it where the backend compresses packs of at least
// four lanes, and never with the emulation
template <typename T>
using native_pack = hpx::parallel::traits::vector_pack_type_t<T,
    hpx::execution::policy_traits<simd_policy>::num_lanes>;

#if defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
constexpr bool takes_kernel = false;
#else
constexpr bool takes_kernel =
    detail::datapar_partition_copy_compresses_v<native_pack<int>>;
#endif

// the vectorpack policies take the kernel with any predicate that accepts
// packs, the others with a comparison bound to a value and with marked
// predicates, a size or run time given to them doesn't change that
static_assert(kernel<seq_policy, less_than> == takes_kernel);
static_assert(kernel<par_policy, typed_less_than> == takes_kernel);
static_assert(kernel<seq_policy, marked> == takes_kernel);
static_assert(
    kernel<par_policy, decltype(hpx::nano_task(std::declval<less_than>()))> ==
    takes_kernel);
static_assert(
    kernel<par_policy, decltype(hpx::nano_task(std::declval<marked>()))> ==
    takes_kernel);
static_assert(!kernel<seq_policy, is_small<int>>);
static_assert(!kernel<seq_policy, scalar_only>);
static_assert(!kernel<par_policy, less_than, int, std::deque<int>::iterator>);
static_assert(!kernel<par_policy, less_than, int, int volatile*>);
static_assert(!kernel<par_policy, less_than, int, int*, std::negate<>>);

static_assert(kernel<simd_policy, is_small<int>>);
static_assert(kernel<par_simd_policy, typed_less_than>);
static_assert(kernel<par_simd_policy, is_small<int>, int, int*, std::negate<>>);
static_assert(!kernel<par_simd_policy, scalar_only>);
static_assert(
    !kernel<par_simd_policy, less_than, int, std::deque<int>::iterator>);

// the predicate is called twice only where it has no side effects
static_assert(
    detail::partition_copy_calls_twice_v<less_than, hpx::identity, int>);
static_assert(detail::partition_copy_calls_twice_v<marked, hpx::identity, int>);
static_assert(
    !detail::partition_copy_calls_twice_v<is_small<int>, hpx::identity, int>);
static_assert(
    !detail::partition_copy_calls_twice_v<less_than, std::negate<>, int>);

// elements that convert to int but can't be assigned
struct not_assignable
{
    explicit not_assignable(int const v) noexcept
      : value(v)
    {
    }

    not_assignable(not_assignable const&) = default;
    not_assignable& operator=(not_assignable const&) = delete;

    int value;

    // NOLINTNEXTLINE(google-explicit-constructor)
    operator int() const noexcept
    {
        return value;
    }
};

// the elements are copied through buffers only where they can be assigned and
// the outputs take their values
static_assert(detail::partition_copy_in_blocks<int*, int*, long*>());
static_assert(detail::partition_copy_in_blocks<int*,
    std::back_insert_iterator<std::vector<int>>, int*>());
static_assert(!detail::partition_copy_in_blocks<int*,
    std::reference_wrapper<int const>*, int*>());
static_assert(!detail::partition_copy_in_blocks<int*, int*,
    std::back_insert_iterator<std::vector<std::reference_wrapper<int>>>>());
static_assert(!detail::partition_copy_in_blocks<not_assignable*, int*, int*>());
static_assert(!detail::datapar_partition_copy_writes<simd_policy, int*,
    std::reference_wrapper<int const>*, int*, less_than, hpx::identity>());

///////////////////////////////////////////////////////////////////////////////
unsigned int seed = std::random_device{}();

template <typename T>
bool same_bytes(std::vector<T> const& a, std::vector<T> const& b)
{
    return a.size() == b.size() &&
        (a.empty() ||
            std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
}

// Small random values; for floating point, NaN, -0.0 and +0.0 among them.
template <typename T>
std::vector<T> make_values(std::size_t const size)
{
    static std::mt19937 gen(seed);
    std::uniform_int_distribution<int> dist(0, 6);
    std::vector<T> v(size);
    std::generate(v.begin(), v.end(), [&]() {
        int const value = dist(gen);
        if constexpr (std::is_floating_point_v<T>)
        {
            if (value == 5)
                return std::numeric_limits<T>::quiet_NaN();
            if (value == 6)
                return T(-0.0);
        }
        return static_cast<T>(value);
    });
    return v;
}

// the elements of the outputs that must not be written
template <typename T>
constexpr T untouched = T(77);

// Out is the element type of the outputs
template <typename Out, typename Container, typename ExPolicy, typename Pred,
    typename Proj = hpx::identity>
void test_call(
    ExPolicy&& policy, Container const& values, Pred pred, Proj proj = Proj())
{
    std::size_t const size = values.size();
    std::vector<Out> expected_true(size, untouched<Out>);
    std::vector<Out> expected_false(size, untouched<Out>);
    auto const expected =
        std::partition_copy(values.begin(), values.end(), expected_true.begin(),
            expected_false.begin(), [&](auto const& value) -> bool {
                return static_cast<bool>(
                    std::invoke(pred, std::invoke(proj, value)));
            });

    std::vector<Out> dest_true(size, untouched<Out>);
    std::vector<Out> dest_false(size, untouched<Out>);
    auto const compare_results = [&](auto const& result) {
        HPX_TEST(result.in == values.end());
        HPX_TEST(result.out1 - dest_true.begin() ==
            expected.first - expected_true.begin());
        HPX_TEST(result.out2 - dest_false.begin() ==
            expected.second - expected_false.begin());
        HPX_TEST(same_bytes(dest_true, expected_true));
        HPX_TEST(same_bytes(dest_false, expected_false));
    };

    if constexpr (hpx::is_async_execution_policy_v<std::decay_t<ExPolicy>>)
    {
        compare_results(hpx::ranges::partition_copy(policy, values.begin(),
            values.end(), dest_true.begin(), dest_false.begin(), pred, proj)
                .get());
    }
    else
    {
        compare_results(hpx::ranges::partition_copy(policy, values.begin(),
            values.end(), dest_true.begin(), dest_false.begin(), pred, proj));
    }
}

template <typename Test>
void with_policies(Test&& test)
{
    using namespace hpx::execution;
    // chunks of a size that is no multiple of the packs
    hpx::execution::experimental::static_chunk_size const chunks(97);

    test(seq);
    test(par);
    test(par.with(chunks));
    test(par_unseq.with(chunks));
    test(par(task).with(chunks));
    test(simd);
    test(simd(task));
    test(par_simd);
    test(par_simd.with(chunks));
    test(par_simd(task).with(chunks));
}

template <typename T>
void test_type(std::size_t const size)
{
    std::vector<T> const values = make_values<T>(size);
    std::list<T> const list(values.begin(), values.end());
    with_policies([&](auto const& policy) {
        test_call<T>(policy, values, hpx::bind_back(std::less<>(), T(3)));
        test_call<T>(policy, values, hpx::bind_back(std::less<T>(), T(3)));
        test_call<T>(policy, values, hpx::bind_front(std::equal_to<>(), T(0)));
        test_call<T>(policy, values, hpx::simd_safe(is_small<T>{}));
        test_call<T>(policy, values,
            hpx::nano_task(hpx::bind_back(std::less<T>(), T(3))));
        test_call<T>(policy, values, is_small<T>{});
        // all elements, none
        test_call<T>(policy, values, hpx::bind_back(std::less<>(), T(100)));
        test_call<T>(
            policy, values, hpx::bind_back(std::not_equal_to<>(), T(100)));
        test_call<T>(policy, values, hpx::bind_back(std::greater<>(), T(100)));

        // a predicate that takes no packs
        test_call<T>(
            policy, values, [](T const value) -> bool { return value > T(1); });

        // other outputs, other ranges
        // (not from float: the implicit conversion to double is a warning)
        if constexpr (!std::is_same_v<T, float>)
        {
            test_call<double>(
                policy, values, hpx::bind_back(std::less<>(), T(3)));
        }
        test_call<T>(policy, list, hpx::bind_back(std::less<>(), T(3)));
    });
}

// a projection that is called with packs by the vectorpack policies only
void test_projection()
{
    std::vector<int> const values = make_values<int>(1007);
    with_policies([&](auto const& policy) {
        test_call<int>(
            policy, values, hpx::bind_back(std::less<>(), -2), std::negate<>());
        test_call<int>(policy, values, hpx::bind_back(std::less<>(), -2),
            [](int const value) { return -value; });
    });
}

// elements that don't go into packs, projected to a data member
struct element
{
    int key;
    std::size_t index;

    friend bool operator==(element const&, element const&) = default;
};

void test_member_projection()
{
    std::vector<int> const keys = make_values<int>(1007);
    std::vector<element> values;
    std::transform(keys.begin(), keys.end(), std::back_inserter(values),
        [index = std::size_t(0)](
            int const key) mutable { return element{key, index++}; });

    auto const pred = hpx::bind_back(std::less<>(), 3);
    std::vector<element> expected_true, expected_false;
    std::partition_copy(values.begin(), values.end(),
        std::back_inserter(expected_true), std::back_inserter(expected_false),
        [&](element const& e) { return pred(e.key); });

    with_policies([&](auto const& policy) {
        std::vector<element> dest_true(values.size());
        std::vector<element> dest_false(values.size());
        auto result =
            hpx::ranges::partition_copy(policy, values.begin(), values.end(),
                dest_true.begin(), dest_false.begin(), pred, &element::key);
        if constexpr (hpx::is_async_execution_policy_v<
                          std::decay_t<decltype(policy)>>)
        {
            result.get();
        }
        dest_true.resize(expected_true.size());
        dest_false.resize(expected_false.size());
        HPX_TEST(dest_true == expected_true);
        HPX_TEST(dest_false == expected_false);
    });
}

// runs of equal results longer than the blocks and the parts
void test_runs()
{
    std::vector<int> values(5003);
    std::generate(values.begin(), values.end(), [i = std::size_t(0)]() mutable {
        std::size_t const index = i++;
        return (index / 300) % 2 == 0 ? 1 : static_cast<int>(index % 7);
    });
    with_policies([&](auto const& policy) {
        test_call<int>(policy, values, hpx::bind_back(std::less<>(), 3));
        test_call<int>(policy, values, is_small<int>{});
        test_call<int>(
            policy, values, [](int const value) -> bool { return value < 3; });
    });
}

// a few elements among others with equal results: the runs between them
template <typename T>
void test_rare()
{
    static std::mt19937 gen(seed);
    for (int const permille : {1, 10, 30, 60, 200})
    {
        for (bool const rare_is_true : {true, false})
        {
            std::uniform_int_distribution<int> dist(0, 999);
            std::vector<T> values(4099);
            std::generate(values.begin(), values.end(), [&]() {
                return (dist(gen) < permille) == rare_is_true ? T(1) : T(5);
            });
            with_policies([&](auto const& policy) {
                test_call<T>(
                    policy, values, hpx::bind_back(std::less<>(), T(3)));
                test_call<T>(policy, values, is_small<T>{});
                test_call<T>(policy, values,
                    [](T const value) -> bool { return value < T(3); });
            });
        }
    }
}

// outputs that bind to the elements refer to the elements of the input
void test_reference_outputs()
{
    std::vector<int> const values = make_values<int>(1007);
    std::vector<int const*> addresses;
    std::transform(values.begin(), values.end(), std::back_inserter(addresses),
        [](int const& value) { return &value; });
    std::vector<int const*> expected_true, expected_false;
    std::partition_copy(addresses.begin(), addresses.end(),
        std::back_inserter(expected_true), std::back_inserter(expected_false),
        [](int const* p) { return *p < 3; });

    with_policies([&](auto const& policy) {
        using ref = std::reference_wrapper<int const>;
        std::vector<ref> dest_true(values.size(), std::cref(values.front()));
        std::vector<ref> dest_false(values.size(), std::cref(values.front()));
        auto result = hpx::partition_copy(policy, values.begin(), values.end(),
            dest_true.begin(), dest_false.begin(),
            hpx::bind_back(std::less<>(), 3));
        if constexpr (hpx::is_async_execution_policy_v<
                          std::decay_t<decltype(policy)>>)
        {
            result.get();
        }
        auto const same = [](ref const& r, int const* p) {
            return &r.get() == p;
        };
        HPX_TEST(std::equal(expected_true.begin(), expected_true.end(),
            dest_true.begin(),
            [&](int const* p, ref const& r) { return same(r, p); }));
        HPX_TEST(std::equal(expected_false.begin(), expected_false.end(),
            dest_false.begin(),
            [&](int const* p, ref const& r) { return same(r, p); }));
    });
}

// an output whose elements are proxies that keep the address of what is
// assigned to them (its value type is int)
struct address_proxy
{
    int const** slot;

    address_proxy& operator=(int const& value)
    {
        *slot = &value;
        return *this;
    }

    // (readable, the parallel versions take forward iterators)
    operator int() const
    {
        return *slot != nullptr ? **slot : 0;
    }
};

namespace std {

    template <template <typename> class TQual, template <typename> class UQual>
    struct basic_common_reference<address_proxy, int, TQual, UQual>
    {
        using type = int;
    };

    template <template <typename> class TQual, template <typename> class UQual>
    struct basic_common_reference<int, address_proxy, TQual, UQual>
    {
        using type = int;
    };
}    // namespace std

// (with a base that declares a container_type, as insert iterators do, or
// not)
struct no_container
{
};

struct declares_container
{
    using container_type = std::vector<int>;
};

template <typename Base>
struct address_iterator : Base
{
    using iterator_category = std::forward_iterator_tag;
    using value_type = int;
    using difference_type = std::ptrdiff_t;
    using pointer = void;
    using reference = address_proxy;

    int const** p = nullptr;

    address_proxy operator*() const
    {
        return address_proxy{p};
    }
    address_iterator& operator++()
    {
        ++p;
        return *this;
    }
    address_iterator operator++(int)
    {
        address_iterator const it = *this;
        ++p;
        return it;
    }
    friend bool operator==(
        address_iterator const& lhs, address_iterator const& rhs)
    {
        return lhs.p == rhs.p;
    }
    friend bool operator!=(
        address_iterator const& lhs, address_iterator const& rhs)
    {
        return lhs.p != rhs.p;
    }
};

// proxy outputs are given the elements of the input
template <typename Base>
void test_proxy_outputs()
{
    static_assert(std::forward_iterator<address_iterator<Base>>);

    std::vector<int> const values = make_values<int>(1007);
    std::vector<int const*> addresses;
    std::transform(values.begin(), values.end(), std::back_inserter(addresses),
        [](int const& value) { return &value; });
    std::vector<int const*> expected_true, expected_false;
    std::partition_copy(addresses.begin(), addresses.end(),
        std::back_inserter(expected_true), std::back_inserter(expected_false),
        [](int const* p) { return *p < 3; });

    with_policies([&](auto const& policy) {
        std::vector<int const*> dest_true(values.size());
        std::vector<int const*> dest_false(values.size());
        auto result = hpx::partition_copy(policy, values.begin(), values.end(),
            address_iterator<Base>{{}, dest_true.data()},
            address_iterator<Base>{{}, dest_false.data()},
            hpx::bind_back(std::less<>(), 3));
        if constexpr (hpx::is_async_execution_policy_v<
                          std::decay_t<decltype(policy)>>)
        {
            result.get();
        }
        HPX_TEST(std::equal(
            expected_true.begin(), expected_true.end(), dest_true.begin()));
        HPX_TEST(std::equal(
            expected_false.begin(), expected_false.end(), dest_false.begin()));
    });
}

// outputs whose value type is void, as std::ostream_iterator's
void test_stream_output()
{
    std::vector<int> const values = make_values<int>(1007);
    std::ostringstream expected_true, expected_false;
    std::partition_copy(values.begin(), values.end(),
        std::ostream_iterator<int>(expected_true, " "),
        std::ostream_iterator<int>(expected_false, " "),
        [](int const value) { return value < 3; });

    std::ostringstream dest_true, dest_false;
    hpx::ranges::partition_copy(values.begin(), values.end(),
        std::ostream_iterator<int>(dest_true, " "),
        std::ostream_iterator<int>(dest_false, " "),
        hpx::bind_back(std::less<>(), 3));
    HPX_TEST_EQ(dest_true.str(), expected_true.str());
    HPX_TEST_EQ(dest_false.str(), expected_false.str());
}

// elements whose assignment from a mutable reference is a template: it is
// called for each element, as in the scalar loop
struct template_assigned
{
    int value;

    static inline std::atomic<std::size_t> assignments{0};

    template <typename T>
    template_assigned& operator=(T& other)
    {
        value = other.value;
        ++assignments;
        return *this;
    }
};

void test_assignment_template()
{
    static_assert(std::is_trivially_copyable_v<template_assigned>);

    std::vector<int> const keys = make_values<int>(1007);
    std::vector<template_assigned> values;
    std::transform(keys.begin(), keys.end(), std::back_inserter(values),
        [](int const key) { return template_assigned{key}; });

    with_policies([&](auto const& policy) {
        std::vector<template_assigned> dest_true(values.size());
        std::vector<template_assigned> dest_false(values.size());
        template_assigned::assignments = 0;
        auto result = hpx::ranges::partition_copy(policy, values.begin(),
            values.end(), dest_true.begin(), dest_false.begin(),
            hpx::bind_back(std::less<>(), 3), &template_assigned::value);
        if constexpr (hpx::is_async_execution_policy_v<
                          std::decay_t<decltype(policy)>>)
        {
            result.get();
        }
        HPX_TEST_EQ(template_assigned::assignments.load(), values.size());
    });
}

// inputs that aren't random access, with a predicate that is called once
// (the parts carry their flags along) and one that is called twice
void test_list()
{
    std::vector<int> const keys = make_values<int>(10007);
    std::list<int> const values(keys.begin(), keys.end());
    with_policies([&](auto const& policy) {
        test_call<int>(
            policy, values, [](int const value) { return value < 3; });
        test_call<int>(policy, values, hpx::bind_back(std::less<>(), 3));
    });
}

// a predicate result that converts to bool only explicitly
struct explicit_bool
{
    bool value;

    explicit operator bool() const noexcept
    {
        return value;
    }
};

void test_explicit_bool()
{
    std::vector<int> const values = make_values<int>(1007);
    with_policies([&](auto const& policy) {
        test_call<int>(policy, values,
            [](int const value) { return explicit_bool{value < 3}; });
    });
}

// elements that can't be assigned are copied one by one
void test_not_assignable()
{
    std::vector<int> const keys = make_values<int>(1007);
    std::vector<not_assignable> values;
    std::transform(keys.begin(), keys.end(), std::back_inserter(values),
        [](int const key) { return not_assignable{key}; });
    with_policies([&](auto const& policy) {
        test_call<int>(
            policy, values, [](int const value) { return value < 3; });
    });
}

// a predicate marked for the elements, but called with the projected values,
// is called once for each element
struct counted_less
{
    std::atomic<std::size_t>* calls;

    bool operator()(int const value) const
    {
        ++*calls;
        return value < 3;
    }
};

template <>
struct hpx::traits::is_simd_safe<counted_less, element> : std::true_type
{
};

void test_marked_for_elements()
{
    std::vector<int> const keys = make_values<int>(10007);
    std::vector<element> values;
    std::transform(keys.begin(), keys.end(), std::back_inserter(values),
        [](int const key) { return element{key, 0}; });
    std::vector<element> dest_true(values.size()), dest_false(values.size());
    std::atomic<std::size_t> calls(0);
    hpx::execution::experimental::static_chunk_size const chunks(97);
    hpx::ranges::partition_copy(hpx::execution::par.with(chunks), values,
        dest_true.begin(), dest_false.begin(), counted_less{&calls},
        &element::key);
    HPX_TEST_EQ(calls.load(), values.size());
}

// a predicate that may have side effects is called once for each element
void test_calls()
{
    using namespace hpx::execution;
    std::vector<int> const values = make_values<int>(10007);
    std::vector<int> dest_true(values.size()), dest_false(values.size());
    std::atomic<std::size_t> calls(0);
    auto const pred = [&calls](int const value) {
        ++calls;
        return value < 3;
    };
    auto const test = [&](auto const& policy) {
        calls = 0;
        hpx::partition_copy(policy, values.begin(), values.end(),
            dest_true.begin(), dest_false.begin(), pred);
        HPX_TEST_EQ(calls.load(), values.size());
    };
    hpx::execution::experimental::static_chunk_size const chunks(97);
    test(seq);
    test(par);
    test(par.with(chunks));
    test(simd);
    test(par_simd);
    test(par_simd.with(chunks));
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();
    std::cout << "using seed: " << seed << std::endl;

    for (std::size_t const size : {0, 1, 2, 7, 8, 9, 63, 64, 65, 127, 1007})
    {
        test_type<std::int8_t>(size);
        test_type<std::uint16_t>(size);
        test_type<int>(size);
        test_type<std::int64_t>(size);
        test_type<float>(size);
        test_type<double>(size);
    }
    test_type<int>(100003);

    test_projection();
    test_member_projection();
    test_runs();
    test_rare<std::int8_t>();
    test_rare<int>();
    test_rare<double>();
    test_calls();
    test_reference_outputs();
    test_proxy_outputs<no_container>();
    test_proxy_outputs<declares_container>();
    test_stream_output();
    test_assignment_template();
    test_list();
    test_explicit_bool();
    test_not_assignable();
    test_marked_for_elements();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    desc_commandline.add_options()("seed,s", value<unsigned int>(),
        "the random number generator seed to use for this run");

    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
