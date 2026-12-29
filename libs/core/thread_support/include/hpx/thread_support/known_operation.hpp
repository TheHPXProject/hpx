//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file known_operation.hpp
/// The builtin operations function objects are known to apply.

#pragma once

#include <hpx/config.hpp>
#include <hpx/thread_support/wrapped_function_traits.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <type_traits>
#endif

namespace hpx::traits {

    /// The builtin operations HPX knows (see known_operation).
    HPX_CXX_CORE_EXPORT enum class operation {
        none,    ///< not known

        // on one value
        negate,         ///< -a
        bit_not,        ///< ~a
        square,         ///< a * a
        logical_not,    ///< !a

        // on two values
        plus,           ///< a + b
        minus,          ///< a - b
        multiplies,     ///< a * b
        divides,        ///< a / b
        modulus,        ///< a % b
        bit_and,        ///< a & b
        bit_or,         ///< a | b
        bit_xor,        ///< a ^ b
        logical_and,    ///< a && b
        logical_or,     ///< a || b
        minimum,        ///< the smaller of a and b
        maximum,        ///< the larger of a and b

        // comparisons of two values
        equal_to,         ///< a == b
        not_equal_to,     ///< a != b
        less,             ///< a < b
        greater,          ///< a > b
        less_equal,       ///< a <= b
        greater_equal,    ///< a >= b
    };

    /// The base of the specializations of known_operation: the function
    /// object applies the operation \a Op to operands of the type \a T, it
    /// converts others to \a T first. \a T is void for a transparent function
    /// object, which takes the operands as they are.
    ///
    /// \a FloatingPoint is false if the function object gives another result
    /// than the operation for some floating point values. The algorithms then
    /// call it for those, and apply the operation themselves for the values
    /// of all other types only.
    HPX_CXX_CORE_EXPORT template <operation Op, typename T,
        bool FloatingPoint = true>
    struct operation_on
    {
        static constexpr operation value = Op;
        using operand_type = T;
        static constexpr bool applies_to_floating_point = FloatingPoint;
    };

    /// The builtin operation the function objects of the type \a F apply.
    ///
    /// Specialize it for a function object type deriving from operation_on:
    ///
    ///     template <typename T>
    ///     struct hpx::traits::known_operation<my::plus<T>>
    ///       : hpx::traits::operation_on<hpx::traits::operation::plus, T>
    ///     {
    ///     };
    ///
    /// This is all HPX has to be told about the function object. From it
    /// follow the size of a call (see get_task_size_for and
    /// is_memory_bound_builtin_operation), and that the algorithms may apply
    /// the operation themselves, for instance to packs of values, instead of
    /// calling the function object for each element (see comparison_of,
    /// comparator_order, is_equality_predicate, binary_operation_of and
    /// unary_operation_of). A function object that names the type of its
    /// operands counts there only for values of that type, as converting them
    /// may change the result. Specialize one of those traits instead for a
    /// function object that applies an operation to some types only.
    ///
    /// Wrappers of function objects (see wrapped_function_traits) apply the
    /// operation of the function object they wrap.
    HPX_CXX_CORE_EXPORT template <typename F>
    struct known_operation : operation_on<operation::none, void>
    {
    };

    template <typename F>
        requires(wrapping_function<F>)
    struct known_operation<F> : known_operation<wrapped_function_t<F>>
    {
    };

    namespace detail {

        // The operation F applies to values of type T without converting
        // them, none if there is no such operation.
        HPX_CXX_CORE_EXPORT template <typename F, typename T>
        inline constexpr operation known_operation_for_v =
            (std::is_void_v<typename known_operation<F>::operand_type> ||
                std::is_same_v<typename known_operation<F>::operand_type, T>) &&
                (known_operation<F>::applies_to_floating_point ||
                    !std::is_floating_point_v<T>) ?
            known_operation<F>::value :
            operation::none;
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    // The function objects of the standard library. std::op<> is std::op<void>,
    // the transparent one.
#define HPX_TRAITS_KNOWN_OPERATION(op)                                         \
    template <typename T>                                                      \
    struct known_operation<std::op<T>> : operation_on<operation::op, T>        \
    {                                                                          \
    } /**/

    HPX_TRAITS_KNOWN_OPERATION(plus);
    HPX_TRAITS_KNOWN_OPERATION(minus);
    HPX_TRAITS_KNOWN_OPERATION(multiplies);
    HPX_TRAITS_KNOWN_OPERATION(divides);
    HPX_TRAITS_KNOWN_OPERATION(modulus);
    HPX_TRAITS_KNOWN_OPERATION(negate);
    HPX_TRAITS_KNOWN_OPERATION(equal_to);
    HPX_TRAITS_KNOWN_OPERATION(not_equal_to);
    HPX_TRAITS_KNOWN_OPERATION(less);
    HPX_TRAITS_KNOWN_OPERATION(greater);
    HPX_TRAITS_KNOWN_OPERATION(less_equal);
    HPX_TRAITS_KNOWN_OPERATION(greater_equal);
    HPX_TRAITS_KNOWN_OPERATION(logical_and);
    HPX_TRAITS_KNOWN_OPERATION(logical_or);
    HPX_TRAITS_KNOWN_OPERATION(logical_not);
    HPX_TRAITS_KNOWN_OPERATION(bit_and);
    HPX_TRAITS_KNOWN_OPERATION(bit_or);
    HPX_TRAITS_KNOWN_OPERATION(bit_xor);
    HPX_TRAITS_KNOWN_OPERATION(bit_not);

#undef HPX_TRAITS_KNOWN_OPERATION

    // std::ranges has transparent comparisons only. less_equal and
    // greater_equal are !(b < a) and !(a < b) there, which differ from <= and
    // >= where a value is NaN.
#define HPX_TRAITS_KNOWN_RANGES_OPERATION(op, floating_point)                  \
    template <>                                                                \
    struct known_operation<std::ranges::op>                                    \
      : operation_on<operation::op, void, floating_point>                      \
    {                                                                          \
    } /**/

    HPX_TRAITS_KNOWN_RANGES_OPERATION(equal_to, true);
    HPX_TRAITS_KNOWN_RANGES_OPERATION(not_equal_to, true);
    HPX_TRAITS_KNOWN_RANGES_OPERATION(less, true);
    HPX_TRAITS_KNOWN_RANGES_OPERATION(greater, true);
    HPX_TRAITS_KNOWN_RANGES_OPERATION(less_equal, false);
    HPX_TRAITS_KNOWN_RANGES_OPERATION(greater_equal, false);

#undef HPX_TRAITS_KNOWN_RANGES_OPERATION
}    // namespace hpx::traits
