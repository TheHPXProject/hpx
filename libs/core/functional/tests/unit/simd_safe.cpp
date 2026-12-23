//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::simd_safe marks a function (see hpx::traits::is_simd_safe) and changes
// nothing else: the marked function is called as the function itself, and what
// HPX knows about the function holds for it.

#include <hpx/config.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/thread_support.hpp>

#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace traits = hpx::traits;

///////////////////////////////////////////////////////////////////////////////
struct square
{
    template <typename T>
    constexpr T operator()(T const& t) const
    {
        return t * t;
    }
};

// tells which call operator was used
struct const_or_not
{
    int operator()()
    {
        return 1;
    }

    int operator()() const
    {
        return 2;
    }
};

struct add_n
{
    int n;

    int operator()(int i) const
    {
        return i + n;
    }
};

// a type that is marked with the trait
struct marked_type
{
    int operator()(int i) const
    {
        return i;
    }
};

template <typename T>
struct hpx::traits::is_simd_safe<marked_type, T> : std::true_type
{
};

// wrappers of another library
template <typename F>
struct wrapper
{
    using wrapped_function_type = F;

    F f;

    constexpr F const& wrapped_function() const noexcept
    {
        return f;
    }

    template <typename... Ts>
    constexpr decltype(auto) operator()(Ts&&... ts) const
    {
        return f(std::forward<Ts>(ts)...);
    }
};

// one that is never safe, whatever it wraps
template <typename F>
struct unsafe_wrapper : wrapper<F>
{
};

template <typename F, typename T>
struct hpx::traits::is_simd_safe<unsafe_wrapper<F>, T> : std::false_type
{
};

using marked = hpx::simd_safe_function<square>;

///////////////////////////////////////////////////////////////////////////////
static_assert(std::is_same_v<decltype(hpx::simd_safe(square{})), marked>);
static_assert(sizeof(hpx::simd_safe_function<add_n>) == sizeof(add_n));

// marked are the function given to simd_safe and the types with the trait
static_assert(traits::is_simd_safe_v<marked, int>);
static_assert(traits::is_simd_safe_v<marked const&, int>);
static_assert(traits::is_simd_safe_v<marked&&, int>);
static_assert(traits::is_simd_safe_v<marked_type, int>);
static_assert(traits::is_simd_safe_v<marked_type const&, int>);
static_assert(!traits::is_simd_safe_v<square, int>);
static_assert(!traits::is_simd_safe_v<int (*)(int), int>);

// the operations HPX knows are safe without the mark, for the types it knows
// them for
static_assert(traits::is_simd_safe_v<std::plus<>, int>);
static_assert(traits::is_simd_safe_v<std::plus<> const&, unsigned char>);
static_assert(traits::is_simd_safe_v<std::plus<int>, int>);
static_assert(traits::is_simd_safe_v<std::multiplies<>, double>);
static_assert(traits::is_simd_safe_v<std::bit_xor<>, unsigned>);
static_assert(traits::is_simd_safe_v<std::negate<>, double>);
static_assert(traits::is_simd_safe_v<std::bit_not<unsigned>, unsigned>);
static_assert(traits::is_simd_safe_v<std::less<>, int>);
static_assert(traits::is_simd_safe_v<std::not_equal_to<>, long>);
static_assert(traits::is_simd_safe_v<std::ranges::greater, float>);
static_assert(traits::is_simd_safe_v<std::identity, int>);
static_assert(traits::is_simd_safe_v<hpx::identity, double>);
static_assert(traits::is_simd_safe_v<wrapper<std::plus<>>, int>);

// not where they convert to another type first, nor for a type that isn't
// arithmetic
static_assert(!traits::is_simd_safe_v<std::plus<long>, int>);
static_assert(!traits::is_simd_safe_v<std::negate<long>, int>);
static_assert(!traits::is_simd_safe_v<std::less<long>, int>);
static_assert(!traits::is_simd_safe_v<std::plus<>, std::string>);
static_assert(!traits::is_simd_safe_v<std::less<>, std::string>);

// the mark holds in any case
static_assert(
    traits::is_simd_safe_v<hpx::simd_safe_function<std::plus<long>>, int>);

// a wrapper has the mark of the function it wraps, a specialization wins
static_assert(traits::is_simd_safe_v<wrapper<marked>, int>);
static_assert(traits::is_simd_safe_v<wrapper<wrapper<marked>> const&, int>);
static_assert(traits::is_simd_safe_v<wrapper<marked_type>, int>);
static_assert(!traits::is_simd_safe_v<wrapper<square>, int>);
static_assert(traits::has_underlying_function<unsafe_wrapper<marked>>);
static_assert(!traits::is_simd_safe_v<unsafe_wrapper<marked>, int>);

// a type erased function can't be called with other types
static_assert(!traits::is_simd_safe_v<hpx::function<int(int)>, int>);

// what HPX knows about the function holds for the marked function
static_assert(std::is_same_v<traits::wrapped_function_t<marked>, square>);
static_assert(
    traits::binary_operation_of_v<hpx::simd_safe_function<std::plus<>>, int> ==
    traits::binary_operation::plus);
static_assert(
    traits::unary_operation_of_v<hpx::simd_safe_function<std::negate<>>, int> ==
    traits::unary_operation::negate);
static_assert(
    traits::comparison_of_v<hpx::simd_safe_function<std::less<>>, int> ==
    traits::comparison_kind::less);
static_assert(
    traits::is_identity_projection_v<hpx::simd_safe_function<std::identity>>);

// it is invocable exactly as the function is
static_assert(hpx::is_invocable_v<hpx::simd_safe_function<add_n>&, int>);
static_assert(!hpx::is_invocable_v<hpx::simd_safe_function<add_n>&, int, int>);
static_assert(
    !hpx::is_invocable_v<hpx::simd_safe_function<add_n>&, std::vector<int>>);

// and can be called at compile time
static_assert(hpx::simd_safe(square{})(3) == 9);

///////////////////////////////////////////////////////////////////////////////
// a function with a size
struct large_function
{
    int operator()(int i) const
    {
        return i;
    }
};

template <hpx::threads::task_size Size>
struct hpx::traits::get_task_size<large_function, Size>
{
    static constexpr hpx::threads::task_size value =
        hpx::threads::task_size::large;

    static constexpr hpx::threads::task_size call(
        large_function const&) noexcept
    {
        return value;
    }
};

template <typename... Args, typename F>
constexpr hpx::threads::task_size size_of_call(F const& f)
{
    return traits::get_task_size_for<F, Args...>::call(f);
}

// a call of a marked function is a nano task unless it has another size
void test_task_size()
{
    using hpx::threads::task_size;

    constexpr auto f = hpx::simd_safe(square{});
    static_assert(size_of_call<int>(square{}) == task_size::unknown);
    static_assert(size_of_call<int>(f) == task_size::nano);
    static_assert(size_of_call<double const&, float>(f) == task_size::nano);
    static_assert(size_of_call<int>(wrapper<marked>{f}) == task_size::nano);
    static_assert(size_of_call<int>(hpx::simd_safe(f)) == task_size::nano);
    static_assert(size_of_call<int, int>(hpx::simd_safe(std::plus<>{})) ==
        task_size::nano);

    // a size the function has wins
    static_assert(size_of_call<int>(hpx::simd_safe(large_function{})) ==
        task_size::large);
    static_assert(size_of_call<int>(hpx::simd_safe(
                      wrapper<large_function>{})) == task_size::large);

    // a call with other types can take any time, and so can the function
    // itself, run as a task
    static_assert(size_of_call<std::string>(f) == task_size::unknown);
    static_assert(size_of_call<int, std::string>(f) == task_size::unknown);
    static_assert(traits::get_task_size<marked>::call(f) == task_size::unknown);
}

///////////////////////////////////////////////////////////////////////////////
void test_call()
{
    auto which = hpx::simd_safe(const_or_not{});
    auto const& const_which = which;
    HPX_TEST_EQ(which(), 1);
    HPX_TEST_EQ(const_which(), 2);

    // arguments are forwarded, a returned reference stays a reference
    auto const take = hpx::simd_safe([](std::unique_ptr<int> p) { return *p; });
    HPX_TEST_EQ(take(std::make_unique<int>(7)), 7);

    auto const same = hpx::simd_safe([](int& i) -> int& { return i; });
    int value = 0;
    same(value) = 5;
    HPX_TEST_EQ(value, 5);

    // an lvalue is copied
    add_n f{1};
    auto const g = hpx::simd_safe(f);
    f.n = 2;
    HPX_TEST_EQ(g(1), 2);
    HPX_TEST_EQ(&traits::unwrap_function(g), &g.f);

    // members can be called, as by std::invoke
    auto const member = hpx::simd_safe(&add_n::n);
    HPX_TEST_EQ(member(f), 2);
}

void test_serialization()
{
    auto const f = hpx::simd_safe(add_n{41});

    std::vector<char> buffer;
    {
        hpx::serialization::output_archive oarchive(buffer);
        oarchive << f;
    }

    std::decay_t<decltype(f)> loaded{add_n{0}};
    {
        hpx::serialization::input_archive iarchive(buffer);
        iarchive >> loaded;
    }
    HPX_TEST_EQ(loaded(1), 42);
}

int main()
{
    test_task_size();
    test_call();
    test_serialization();
    return hpx::util::report_errors();
}
