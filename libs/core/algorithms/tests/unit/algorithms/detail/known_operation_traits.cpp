//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The traits that say which comparison, binary operation or projection a
// function object is (hpx::traits::comparison_of, binary_operation_of,
// is_identity_projection): the function objects of the standard library and
// of HPX, user specializations, and wrappers.

#include <hpx/execution.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/testing.hpp>

#include <functional>
#include <type_traits>
#include <utility>

namespace traits = hpx::traits;
using traits::binary_operation;
using traits::comparison_kind;
using traits::unary_operation;

///////////////////////////////////////////////////////////////////////////////
// comparisons of the standard library
static_assert(
    traits::comparison_of_v<std::equal_to<>, int> == comparison_kind::equal_to);
static_assert(traits::comparison_of_v<std::not_equal_to<int>, int> ==
    comparison_kind::not_equal_to);
static_assert(traits::comparison_of_v<std::less<int> const&, int> ==
    comparison_kind::less);
static_assert(traits::comparison_of_v<std::ranges::greater, double> ==
    comparison_kind::greater);
static_assert(traits::comparison_of_v<std::less_equal<>, double> ==
    comparison_kind::less_equal);
static_assert(traits::comparison_of_v<std::greater_equal<int>, int> ==
    comparison_kind::greater_equal);

// converting to another type may change the result
static_assert(traits::comparison_of_v<std::less_equal<long>, int> ==
    comparison_kind::none);

// std::ranges::less_equal is !(b < a), which differs from <= for NaN
static_assert(traits::comparison_of_v<std::ranges::less_equal, int> ==
    comparison_kind::less_equal);
static_assert(traits::comparison_of_v<std::ranges::less_equal, double> ==
    comparison_kind::none);

// the comparisons of HPX
static_assert(traits::comparison_of_v<hpx::parallel::detail::equal_to, int> ==
    comparison_kind::equal_to);
static_assert(
    traits::comparison_of_v<hpx::parallel::detail::not_equal_to, int> ==
    comparison_kind::not_equal_to);
static_assert(
    traits::comparison_of_v<hpx::parallel::detail::greater_equal, float> ==
    comparison_kind::greater_equal);

///////////////////////////////////////////////////////////////////////////////
// binary operations of the standard library and of HPX
static_assert(
    traits::binary_operation_of_v<std::plus<>, int> == binary_operation::plus);
static_assert(traits::binary_operation_of_v<std::minus<int>, int> ==
    binary_operation::minus);
static_assert(traits::binary_operation_of_v<std::multiplies<long>, int> ==
    binary_operation::none);
static_assert(traits::binary_operation_of_v<std::bit_xor<unsigned>, unsigned> ==
    binary_operation::bit_xor);
static_assert(traits::binary_operation_of_v<std::logical_or<>, bool> ==
    binary_operation::logical_or);
static_assert(traits::unary_operation_of_v<std::negate<>, int> ==
    unary_operation::negate);
static_assert(traits::unary_operation_of_v<std::negate<long>, int> ==
    unary_operation::none);
static_assert(traits::unary_operation_of_v<std::bit_not<unsigned>, unsigned> ==
    unary_operation::bit_not);
static_assert(
    traits::unary_operation_of_v<std::plus<>, int> == unary_operation::none);
static_assert(
    traits::unary_operation_of_v<hpx::parallel::detail::square, double> ==
    unary_operation::square);
static_assert(
    traits::binary_operation_of_v<hpx::parallel::detail::divides, double> ==
    binary_operation::divides);
static_assert(
    traits::binary_operation_of_v<hpx::parallel::detail::min_of<int>, int> ==
    binary_operation::minimum);
static_assert(
    traits::binary_operation_of_v<hpx::parallel::detail::max_of<int>, long> ==
    binary_operation::none);

///////////////////////////////////////////////////////////////////////////////
// projections
static_assert(traits::is_identity_projection_v<hpx::identity>);
static_assert(traits::is_identity_projection_v<std::identity const&>);
static_assert(!traits::is_identity_projection_v<int (*)(int)>);

///////////////////////////////////////////////////////////////////////////////
// user specializations
struct my_not_equal
{
    template <typename T>
    constexpr bool operator()(T const& lhs, T const& rhs) const
    {
        return lhs != rhs;
    }
};

struct my_add
{
    template <typename T>
    constexpr T operator()(T const& lhs, T const& rhs) const
    {
        return lhs + rhs;
    }
};

struct my_identity
{
    template <typename T>
    constexpr T&& operator()(T&& t) const noexcept
    {
        return static_cast<T&&>(t);
    }
};

struct my_less
{
    template <typename T>
    constexpr bool operator()(T const& lhs, T const& rhs) const
    {
        return lhs < rhs;
    }
};

template <typename T>
struct hpx::traits::comparison_of<my_not_equal, T>
  : std::integral_constant<comparison_kind, comparison_kind::not_equal_to>
{
};

template <typename T>
struct hpx::traits::binary_operation_of<my_add, T>
  : std::integral_constant<binary_operation, binary_operation::plus>
{
};

template <>
struct hpx::traits::is_identity_projection<my_identity> : std::true_type
{
};

// comparison_of knows the comparators comparator_order knows
template <typename T>
struct hpx::traits::comparator_order<my_less, T>
  : std::integral_constant<traits::comparison_order,
        traits::comparison_order::ascending>
{
};

static_assert(traits::comparison_of_v<my_not_equal, int> ==
    comparison_kind::not_equal_to);
static_assert(
    traits::binary_operation_of_v<my_add, float> == binary_operation::plus);
static_assert(traits::is_identity_projection_v<my_identity>);
static_assert(traits::comparison_of_v<my_less, int> == comparison_kind::less);

///////////////////////////////////////////////////////////////////////////////
// wrappers apply the function object they wrap
template <typename F>
struct wrapper
{
    F f;

    template <typename... Ts>
    constexpr decltype(auto) operator()(Ts&&... ts) const
    {
        return f(static_cast<Ts&&>(ts)...);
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

static_assert(traits::comparison_of_v<wrapper<std::greater_equal<>>, int> ==
    comparison_kind::greater_equal);
static_assert(traits::comparison_of_v<wrapper<my_not_equal>, int> ==
    comparison_kind::not_equal_to);
static_assert(traits::binary_operation_of_v<wrapper<std::minus<>>, int> ==
    binary_operation::minus);
static_assert(traits::binary_operation_of_v<wrapper<my_add>, int> ==
    binary_operation::plus);
static_assert(traits::unary_operation_of_v<wrapper<std::negate<>>, int> ==
    unary_operation::negate);
static_assert(traits::is_identity_projection_v<wrapper<hpx::identity>>);
static_assert(traits::is_identity_projection_v<wrapper<std::identity> const&>);
static_assert(traits::is_identity_projection_v<wrapper<my_identity>>);
static_assert(traits::is_identity_projection_v<wrapper<wrapper<my_identity>>>);
static_assert(!traits::is_identity_projection_v<wrapper<std::negate<>>>);

// identity_projection_for gives hpx::identity in place of a known identity
static_assert(
    std::is_same_v<std::remove_cvref_t<decltype(traits::identity_projection_for(
                       std::declval<wrapper<my_identity>>()))>,
        hpx::identity>);
static_assert(std::is_same_v<decltype(traits::identity_projection_for(
                                 std::declval<std::negate<>&>())),
    std::negate<>&>);

int main()
{
    // all checks are done at compile time
    HPX_TEST(true);
    return hpx::util::report_errors();
}
