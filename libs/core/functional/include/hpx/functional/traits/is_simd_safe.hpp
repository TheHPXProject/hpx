//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file is_simd_safe.hpp
/// Functions that can be called with packs of values.

#pragma once

#include <hpx/config.hpp>
#include <hpx/functional/traits/binary_operation.hpp>
#include <hpx/functional/traits/comparator_order.hpp>
#include <hpx/functional/traits/is_identity_projection.hpp>
#include <hpx/functional/traits/unary_operation.hpp>
#include <hpx/modules/thread_support.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::traits {

    /// Whether an algorithm may apply the function object \a F to packs of
    /// values of type \a T in place of single values, whatever execution
    /// policy it was given.
    ///
    /// This holds for the functions marked with hpx::simd_safe, which says
    /// what the mark promises, and without a mark for the functions HPX knows
    /// for arithmetic types \a T: the operations binary_operation_of and
    /// unary_operation_of know, the comparisons comparison_of knows, and the
    /// identities is_identity_projection knows. An algorithm applies a known
    /// operation itself instead of calling \a F, which may accept single
    /// values only (as std::plus<int> does).
    ///
    /// It says nothing about the order of the operations: whether the values
    /// may be grouped in another way, which can change a floating point
    /// result, is for the algorithm to say.
    ///
    /// Specialize it for a function object type deriving from std::true_type
    /// to mark all objects of that type. Wrappers of function objects (see
    /// underlying_function) are safe if the function object they wrap is, so
    /// the mark is seen through a task size, a run time, a stack size or a
    /// name given to the marked function.
    HPX_CXX_CORE_EXPORT template <typename F, typename T,
        typename Enable = void>
    struct is_simd_safe
      : std::bool_constant<std::is_arithmetic_v<T> &&
            (binary_operation_of<F, T>::value != binary_operation::none ||
                unary_operation_of<F, T>::value != unary_operation::none ||
                comparison_of<F, T>::value != comparison_kind::none ||
                is_identity_projection<F>::value)>
    {
    };

    /// Whether an algorithm may apply the function object \a F to packs of
    /// values of type \a T (see is_simd_safe).
    HPX_CXX_CORE_EXPORT template <typename F, typename T>
    inline constexpr bool is_simd_safe_v =
        is_simd_safe<std::remove_cvref_t<F>, T>::value;

    // wrappers are safe if the function they wrap is (constrained, so that a
    // specialization for a wrapper wins)
    template <typename F, typename T>
        requires(has_underlying_function<F>)
    struct is_simd_safe<F, T> : is_simd_safe<underlying_function_t<F>, T>
    {
    };
}    // namespace hpx::traits
