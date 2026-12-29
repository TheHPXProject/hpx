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
#include <hpx/modules/thread_support.hpp>

#include <functional>
#include <string>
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
// function objects of another library, registered with known_operation: all
// traits give for them what they give for those of the standard library
namespace library {

    // library::op<T> converts its operands to T, library::op<> does not
#define LIBRARY_FUNCTION(op)                                                   \
    template <typename T = void>                                               \
    struct op : std::op<T>                                                     \
    {                                                                          \
    } /**/

    LIBRARY_FUNCTION(plus);
    LIBRARY_FUNCTION(minus);
    LIBRARY_FUNCTION(multiplies);
    LIBRARY_FUNCTION(divides);
    LIBRARY_FUNCTION(modulus);
    LIBRARY_FUNCTION(negate);
    LIBRARY_FUNCTION(equal_to);
    LIBRARY_FUNCTION(not_equal_to);
    LIBRARY_FUNCTION(less);
    LIBRARY_FUNCTION(greater);
    LIBRARY_FUNCTION(less_equal);
    LIBRARY_FUNCTION(greater_equal);
    LIBRARY_FUNCTION(logical_and);
    LIBRARY_FUNCTION(logical_or);
    LIBRARY_FUNCTION(logical_not);
    LIBRARY_FUNCTION(bit_and);
    LIBRARY_FUNCTION(bit_or);
    LIBRARY_FUNCTION(bit_xor);
    LIBRARY_FUNCTION(bit_not);

#undef LIBRARY_FUNCTION

    // as fmin does, gives the number if the other operand is a NaN
    struct minimum
    {
        template <typename T>
        constexpr T operator()(T const& lhs, T const& rhs) const
        {
            return rhs != rhs || lhs < rhs ? lhs : rhs;
        }
    };
}    // namespace library

template <>
struct hpx::traits::known_operation<library::minimum>
  : hpx::traits::operation_on<hpx::traits::operation::minimum, void, false>
{
};

template <typename F, typename G, typename T>
constexpr bool same_operation()
{
    return traits::comparison_of_v<F, T> == traits::comparison_of_v<G, T> &&
        traits::comparator_order_v<F, T> == traits::comparator_order_v<G, T> &&
        traits::is_equality_predicate_v<F, T> ==
        traits::is_equality_predicate_v<G, T> &&
        traits::binary_operation_of_v<F, T> ==
        traits::binary_operation_of_v<G, T> &&
        traits::unary_operation_of_v<F, T> ==
        traits::unary_operation_of_v<G, T> &&
        traits::get_task_size_for<F, T>::value ==
        traits::get_task_size_for<G, T>::value &&
        traits::get_task_size_for<F, T, T>::value ==
        traits::get_task_size_for<G, T, T>::value;
}

template <typename F, typename G>
constexpr bool same_function_object()
{
    return traits::is_transparent_builtin_operation<F>::value ==
        traits::is_transparent_builtin_operation<G>::value &&
        traits::is_memory_bound_builtin_operation<F>::value ==
        traits::is_memory_bound_builtin_operation<G>::value &&
        same_operation<F, G, int>() && same_operation<F, G, long>() &&
        same_operation<F, G, double>() && same_operation<F, G, std::string>();
}

#define TEST_LIBRARY_FUNCTION(op)                                              \
    template <typename T>                                                      \
    struct hpx::traits::known_operation<library::op<T>>                        \
      : hpx::traits::operation_on<hpx::traits::operation::op, T>               \
    {                                                                          \
    };                                                                         \
                                                                               \
    static_assert(traits::known_operation<library::op<>>::value ==             \
        traits::operation::op);                                                \
    static_assert(same_function_object<library::op<>, std::op<>>());           \
    static_assert(same_function_object<library::op<int>, std::op<int>>());     \
    static_assert(                                                             \
        same_function_object<library::op<double>, std::op<double>>());         \
    static_assert(same_function_object<library::op<std::string>,               \
        std::op<std::string>>()) /**/

TEST_LIBRARY_FUNCTION(plus);
TEST_LIBRARY_FUNCTION(minus);
TEST_LIBRARY_FUNCTION(multiplies);
TEST_LIBRARY_FUNCTION(divides);
TEST_LIBRARY_FUNCTION(modulus);
TEST_LIBRARY_FUNCTION(negate);
TEST_LIBRARY_FUNCTION(equal_to);
TEST_LIBRARY_FUNCTION(not_equal_to);
TEST_LIBRARY_FUNCTION(less);
TEST_LIBRARY_FUNCTION(greater);
TEST_LIBRARY_FUNCTION(less_equal);
TEST_LIBRARY_FUNCTION(greater_equal);
TEST_LIBRARY_FUNCTION(logical_and);
TEST_LIBRARY_FUNCTION(logical_or);
TEST_LIBRARY_FUNCTION(logical_not);
TEST_LIBRARY_FUNCTION(bit_and);
TEST_LIBRARY_FUNCTION(bit_or);
TEST_LIBRARY_FUNCTION(bit_xor);
TEST_LIBRARY_FUNCTION(bit_not);

#undef TEST_LIBRARY_FUNCTION

// an operation that differs for floating point values is applied to others only
static_assert(traits::binary_operation_of_v<library::minimum, int> ==
    binary_operation::minimum);
static_assert(traits::binary_operation_of_v<library::minimum, double> ==
    binary_operation::none);
static_assert(
    traits::get_task_size_for<library::minimum, double, double>::value ==
    hpx::threads::task_size::nano);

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
