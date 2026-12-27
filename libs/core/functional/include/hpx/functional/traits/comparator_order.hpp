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
    /// It follows from known_operation. Specialize it for a comparator that
    /// has an order on values of some types only, deriving from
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
      : std::integral_constant<comparison_order,
            detail::known_operation_for_v<Comp, T> == operation::less ?
                comparison_order::ascending :
                detail::known_operation_for_v<Comp, T> == operation::greater ?
                comparison_order::descending :
                comparison_order::none>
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
    /// It follows from known_operation. Specialize it for a predicate that
    /// compares values of some types only, deriving from std::true_type. A
    /// predicate that converts its arguments to another type before
    /// comparing them (as std::equal_to<U> does) may change the result, it
    /// counts only for its own type. Wrappers of predicates (see
    /// underlying_function) compare as the predicate they wrap.
    HPX_CXX_CORE_EXPORT template <typename Pred, typename T,
        typename Enable = void>
    struct is_equality_predicate
      : std::bool_constant<detail::known_operation_for_v<Pred, T> ==
            operation::equal_to>
    {
    };

    /// Whether the predicate \a Pred compares values of type \a T with ==
    /// (see is_equality_predicate).
    HPX_CXX_CORE_EXPORT template <typename Pred, typename T>
    inline constexpr bool is_equality_predicate_v =
        is_equality_predicate<std::remove_cvref_t<Pred>, T>::value;

    namespace detail {

        HPX_CXX_CORE_EXPORT template <typename Comp, typename T>
        [[nodiscard]] constexpr operation comparison_with() noexcept
        {
            // ==, < and > come from the traits above, which may be specialized
            if constexpr (is_equality_predicate<Comp, T>::value)
            {
                return operation::equal_to;
            }
            else if constexpr (comparator_order<Comp, T>::value ==
                comparison_order::ascending)
            {
                return operation::less;
            }
            else if constexpr (comparator_order<Comp, T>::value ==
                comparison_order::descending)
            {
                return operation::greater;
            }
            else
            {
                constexpr operation op = known_operation_for_v<Comp, T>;
                return op == operation::not_equal_to ||
                        op == operation::less_equal ||
                        op == operation::greater_equal ?
                    op :
                    operation::none;
            }
        }
    }    // namespace detail

    /// The comparisons comparison_of gives: operation::equal_to,
    /// not_equal_to, less, greater, less_equal, greater_equal, or none.
    HPX_CXX_CORE_EXPORT using comparison_kind = operation;

    /// The comparison the predicate \a Comp applies to two values of type
    /// \a T. The algorithms then compare the values themselves, for instance
    /// packs of values lane-wise in the data-parallel algorithms, or pass the
    /// corresponding comparison to another library, instead of calling
    /// \a Comp for each pair of elements.
    ///
    /// It knows the predicates is_equality_predicate and comparator_order
    /// know (as equal_to, less and greater), the other comparisons follow
    /// from known_operation. Specialize it for a predicate that compares
    /// values of some types only, deriving from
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
            detail::comparison_with<Comp, T>()>
    {
    };

    /// The comparison the predicate \a Comp applies to two values of type
    /// \a T (see comparison_of).
    HPX_CXX_CORE_EXPORT template <typename Comp, typename T>
    inline constexpr comparison_kind comparison_of_v =
        comparison_of<std::remove_cvref_t<Comp>, T>::value;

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
