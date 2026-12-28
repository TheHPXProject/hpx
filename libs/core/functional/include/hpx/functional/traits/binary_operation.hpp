//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file binary_operation.hpp
/// Binary operations whose effect the algorithms know.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/thread_support.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <type_traits>
#endif

namespace hpx::traits {

    /// The operations binary_operation_of gives: those of operation that take
    /// two values and aren't comparisons, or none.
    HPX_CXX_CORE_EXPORT using binary_operation = operation;

    /// The operation the function object \a Op applies to two values of type
    /// \a T. The algorithms then apply the operation themselves, for instance
    /// to packs of values in the data-parallel algorithms, or pass the
    /// corresponding operation to another library, instead of calling \a Op
    /// for each pair of elements.
    ///
    /// It follows from known_operation. Specialize it for a function object
    /// that applies the operation to values of some types only, deriving from
    /// std::integral_constant<binary_operation, binary_operation::...>. A
    /// function object that converts its arguments to another type first (as
    /// std::plus<U> does) may change the result, it counts only for its own
    /// type. Wrappers of function objects (see underlying_function) apply
    /// the operation of the function object they wrap.
    ///
    /// The result is the result of the operation converted to \a T, which is
    /// how the algorithms use it (they store it as \a T, and packs of \a T
    /// compute in \a T): for unsigned char, std::minus<unsigned char> gives
    /// 0 - 1 as 255, where a - b gives the int -1; both are 255 as unsigned
    /// char. A function object whose result differs from the operation's
    /// result after that conversion must not be specialized.
    HPX_CXX_CORE_EXPORT template <typename Op, typename T,
        typename Enable = void>
    struct binary_operation_of
      : std::integral_constant<binary_operation,
            detail::known_operation_for_v<Op, T> >= operation::plus &&
                    detail::known_operation_for_v<Op, T> <= operation::maximum ?
                detail::known_operation_for_v<Op, T> :
                operation::none>
    {
    };

    /// The operation the function object \a Op applies to two values of type
    /// \a T (see binary_operation_of).
    HPX_CXX_CORE_EXPORT template <typename Op, typename T>
    inline constexpr binary_operation binary_operation_of_v =
        binary_operation_of<std::remove_cvref_t<Op>, T>::value;

    ///////////////////////////////////////////////////////////////////////////
    // wrappers apply the operation of the function object they wrap
    template <typename Op, typename T>
    struct binary_operation_of<Op, T,
        std::enable_if_t<has_underlying_function<Op>>>
      : binary_operation_of<underlying_function_t<Op>, T>
    {
    };
}    // namespace hpx::traits
