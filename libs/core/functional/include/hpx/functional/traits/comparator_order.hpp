//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file comparator_order.hpp
/// Comparators and predicates whose comparison the algorithms know.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/thread_support.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <type_traits>
#endif

namespace hpx::traits {

    /// The order a comparator gives on values (see comparator_order).
    HPX_CXX_CORE_EXPORT enum class comparison_order {
        none,          ///< not known
        ascending,     ///< the comparator compares with <
        descending,    ///< the comparator compares with >
    };

    /// The order the comparator \a Comp gives on values of type \a T: whether
    /// it compares them with < (ascending) or > (descending). The
    /// data-parallel algorithms then compare packs of values lane-wise
    /// instead of calling the comparator for each pair of elements.
    ///
    /// Specialize it for a comparator type deriving from
    /// std::integral_constant<comparison_order, comparison_order::ascending>
    /// or std::integral_constant<comparison_order,
    /// comparison_order::descending>. A comparator that converts its
    /// arguments to another type before comparing them (as std::less<U>
    /// does) may change their order, it counts only for its own type.
    /// Wrappers of comparators (see underlying_function) have the order
    /// of the comparator they wrap.
    HPX_CXX_CORE_EXPORT template <typename Comp, typename T,
        typename Enable = void>
    struct comparator_order
      : std::integral_constant<comparison_order, comparison_order::none>
    {
    };

    /// The order the comparator \a Comp gives on values of type \a T (see
    /// comparator_order).
    HPX_CXX_CORE_EXPORT template <typename Comp, typename T>
    inline constexpr comparison_order comparator_order_v =
        comparator_order<std::remove_cvref_t<Comp>, T>::value;

    /// Whether the predicate \a Pred compares values of type \a T with ==.
    /// The data-parallel algorithms then compare packs of values lane-wise
    /// instead of calling the predicate for each pair of elements.
    ///
    /// Specialize it for a predicate type deriving from std::true_type. A
    /// predicate that converts its arguments to another type before
    /// comparing them (as std::equal_to<U> does) may change the result, it
    /// counts only for its own type. Wrappers of predicates (see
    /// underlying_function) compare as the predicate they wrap.
    HPX_CXX_CORE_EXPORT template <typename Pred, typename T,
        typename Enable = void>
    struct is_equality_predicate : std::false_type
    {
    };

    /// Whether the predicate \a Pred compares values of type \a T with ==
    /// (see is_equality_predicate).
    HPX_CXX_CORE_EXPORT template <typename Pred, typename T>
    inline constexpr bool is_equality_predicate_v =
        is_equality_predicate<std::remove_cvref_t<Pred>, T>::value;

    /// The comparisons comparison_of knows.
    HPX_CXX_CORE_EXPORT enum class comparison_kind {
        none,             ///< not known
        equal_to,         ///< a == b
        not_equal_to,     ///< a != b
        less,             ///< a < b
        greater,          ///< a > b
        less_equal,       ///< a <= b
        greater_equal,    ///< a >= b
    };

    /// The comparison the predicate \a Comp applies to two values of type
    /// \a T. The algorithms then compare the values themselves, for instance
    /// packs of values lane-wise in the data-parallel algorithms, or pass the
    /// corresponding comparison to another library, instead of calling
    /// \a Comp for each pair of elements.
    ///
    /// It knows the predicates is_equality_predicate and comparator_order
    /// know (as equal_to, less and greater), and the other comparisons of
    /// the standard library. Specialize it for a predicate type deriving from
    /// std::integral_constant<comparison_kind, comparison_kind::...>; for ==,
    /// < and >, specializing is_equality_predicate or comparator_order is
    /// enough. A predicate that converts its arguments to another type before
    /// comparing them (as std::less_equal<U> does) may change the result, it
    /// counts only for its own type. Wrappers of predicates (see
    /// underlying_function) compare as the predicate they wrap.
    HPX_CXX_CORE_EXPORT template <typename Comp, typename T,
        typename Enable = void>
    struct comparison_of
      : std::integral_constant<comparison_kind,
            is_equality_predicate<Comp, T>::value ? comparison_kind::equal_to :
                comparator_order<Comp, T>::value ==
                    comparison_order::ascending ?
                                                    comparison_kind::less :
                comparator_order<Comp, T>::value ==
                    comparison_order::descending ?
                                                    comparison_kind::greater :
                                                    comparison_kind::none>
    {
    };

    /// The comparison the predicate \a Comp applies to two values of type
    /// \a T (see comparison_of).
    HPX_CXX_CORE_EXPORT template <typename Comp, typename T>
    inline constexpr comparison_kind comparison_of_v =
        comparison_of<std::remove_cvref_t<Comp>, T>::value;

    ///////////////////////////////////////////////////////////////////////////
    // the comparators of the standard library
    template <typename T>
    struct comparator_order<std::less<T>, T>
      : std::integral_constant<comparison_order, comparison_order::ascending>
    {
    };

    template <typename T>
    struct comparator_order<std::less<>, T>
      : std::integral_constant<comparison_order, comparison_order::ascending>
    {
    };

    template <typename T>
    struct comparator_order<std::ranges::less, T>
      : std::integral_constant<comparison_order, comparison_order::ascending>
    {
    };

    template <typename T>
    struct comparator_order<std::greater<T>, T>
      : std::integral_constant<comparison_order, comparison_order::descending>
    {
    };

    template <typename T>
    struct comparator_order<std::greater<>, T>
      : std::integral_constant<comparison_order, comparison_order::descending>
    {
    };

    template <typename T>
    struct comparator_order<std::ranges::greater, T>
      : std::integral_constant<comparison_order, comparison_order::descending>
    {
    };

    template <typename T>
    struct is_equality_predicate<std::equal_to<T>, T> : std::true_type
    {
    };

    template <typename T>
    struct is_equality_predicate<std::equal_to<>, T> : std::true_type
    {
    };

    template <typename T>
    struct is_equality_predicate<std::ranges::equal_to, T> : std::true_type
    {
    };

    // !=, <= and >= of the standard library. std::ranges::less_equal and
    // greater_equal are !(b < a) and !(a < b), which differ from <= and >=
    // where a value is NaN: they count only for types other than floating
    // point. (==, < and > come from is_equality_predicate and
    // comparator_order.)
#define HPX_TRAITS_COMPARISON(op, ranges_exact)                                \
    template <typename T>                                                      \
    struct comparison_of<std::op<T>, T>                                        \
      : std::integral_constant<comparison_kind, comparison_kind::op>           \
    {                                                                          \
    };                                                                         \
                                                                               \
    template <typename T>                                                      \
    struct comparison_of<std::op<>, T>                                         \
      : std::integral_constant<comparison_kind, comparison_kind::op>           \
    {                                                                          \
    };                                                                         \
                                                                               \
    template <typename T>                                                      \
    struct comparison_of<std::ranges::op, T>                                   \
      : std::integral_constant<comparison_kind,                                \
            (ranges_exact) ? comparison_kind::op : comparison_kind::none>      \
    {                                                                          \
    } /**/

    HPX_TRAITS_COMPARISON(not_equal_to, true);
    HPX_TRAITS_COMPARISON(less_equal, !std::is_floating_point_v<T>);
    HPX_TRAITS_COMPARISON(greater_equal, !std::is_floating_point_v<T>);

#undef HPX_TRAITS_COMPARISON

    ///////////////////////////////////////////////////////////////////////////
    // wrappers compare as the function they wrap
    template <typename Comp, typename T>
    struct comparator_order<Comp, T,
        std::enable_if_t<has_underlying_function<Comp>>>
      : comparator_order<underlying_function_t<Comp>, T>
    {
    };

    template <typename Pred, typename T>
    struct is_equality_predicate<Pred, T,
        std::enable_if_t<has_underlying_function<Pred>>>
      : is_equality_predicate<underlying_function_t<Pred>, T>
    {
    };

    template <typename Comp, typename T>
    struct comparison_of<Comp, T,
        std::enable_if_t<has_underlying_function<Comp>>>
      : comparison_of<underlying_function_t<Comp>, T>
    {
    };
}    // namespace hpx::traits
