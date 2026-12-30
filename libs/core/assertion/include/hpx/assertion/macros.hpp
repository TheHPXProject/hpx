//  Copyright (c) 2019 Thomas Heller
//  Copyright (c) 2022-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

//  Make HPX inspect tool happy:
//                               hpxinspect:noinclude:HPX_ASSERT
//                               hpxinspect:noinclude:HPX_ASSERT_MSG
//                               hpxinspect:noassert_macro

/// \page HPX_ASSERT, HPX_ASSERT_MSG
/// \headerfile hpx/assert.hpp

#pragma once

#include <hpx/config/export_definitions.hpp>

#include <hpx/modules/format.hpp>
#include <hpx/modules/preprocessor.hpp>

#if !defined(HPX_HAVE_CXX_MODULES) || defined(HPX_CORE_EXPORTS) ||             \
    (defined(HPX_COMPILE_BMI) && defined(HPX_COMPILE_CORE_WITH_MODULES))
#include <hpx/config.hpp>
#include <hpx/assertion/api.hpp>
#include <hpx/assertion/evaluate_assert.hpp>
#include <hpx/assertion/source_location.hpp>
#endif

#if defined(HPX_COMPUTE_DEVICE_CODE)
#include <assert.h>
#endif
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <string>
#include <type_traits>
#include <utility>
#endif

#if defined(DOXYGEN)
/// \def HPX_ASSERT(expr)
/// \brief This macro asserts that \a expr evaluates to true.
///
/// \param expr The expression to assert on. This can either be an expression
///             that's convertible to bool or a callable which returns bool
///
/// On the host, if \p expr evaluates to false, the default handler prints the
/// source location and expression and aborts the program. A custom handler,
/// installed using hpx::assertion::set_assertion_handler(), controls the
/// outcome instead. Device code uses \c assert(expr) and bypasses the handler.
///
/// Asserts are enabled if \a HPX_DEBUG is set. This is the default for
/// `CMAKE_BUILD_TYPE=Debug`
#define HPX_ASSERT(expr)

/// Asserts \a expr, passing \a msg to the host assertion handler on failure.
/// Device code discards the message.
/// \see HPX_ASSERT
#define HPX_ASSERT_MSG(expr, msg)

/// \def HPX_ASSERT_EQ(lhs, rhs)
/// \brief Asserts that \a lhs equals \a rhs.
///
/// Each operand is evaluated only once. On the host, if the comparison fails,
/// the default handler also prints both values. Device code uses
/// \c assert(lhs == rhs) and doesn't print the values.
///
/// The operands have to be printable with \c hpx::util::format and comparable
/// as const objects. Because they are compared through references, a literal
/// of a different signedness such as \c HPX_ASSERT_EQ(v.size(), 3) can also
/// produce a warning that \c HPX_ASSERT does not.
/// \see HPX_ASSERT
#define HPX_ASSERT_EQ(lhs, rhs)

/// \def HPX_ASSERT_NEQ(lhs, rhs)
/// \brief Asserts that \a lhs doesn't equal \a rhs.
/// \see HPX_ASSERT_EQ
#define HPX_ASSERT_NEQ(lhs, rhs)

/// \def HPX_ASSERT_LT(lhs, rhs)
/// \brief Asserts that \a lhs is less than \a rhs.
/// \see HPX_ASSERT_EQ
#define HPX_ASSERT_LT(lhs, rhs)

/// \def HPX_ASSERT_LTE(lhs, rhs)
/// \brief Asserts that \a lhs is less than or equal to \a rhs.
/// \see HPX_ASSERT_EQ
#define HPX_ASSERT_LTE(lhs, rhs)

/// \def HPX_ASSERT_GT(lhs, rhs)
/// \brief Asserts that \a lhs is greater than \a rhs.
/// \see HPX_ASSERT_EQ
#define HPX_ASSERT_GT(lhs, rhs)

/// \def HPX_ASSERT_GTE(lhs, rhs)
/// \brief Asserts that \a lhs is greater than or equal to \a rhs.
/// \see HPX_ASSERT_EQ
#define HPX_ASSERT_GTE(lhs, rhs)
#else
/// \cond NOINTERNAL
#define HPX_ASSERT_(expr, ...)                                                 \
    (!!(expr) ? void() :                                                       \
                ::hpx::assertion::detail::handle_assert(                       \
                    HPX_CURRENT_SOURCE_LOCATION(), HPX_PP_STRINGIZE(expr),     \
                    ::hpx::util::format(__VA_ARGS__))) /**/

#define HPX_ASSERT_LOCKED_(l, expr, ...)                                       \
    (!!(expr) ? void() :                                                       \
                ((l).unlock(),                                                 \
                    ::hpx::assertion::detail::handle_assert(                   \
                        HPX_CURRENT_SOURCE_LOCATION(), HPX_PP_STRINGIZE(expr), \
                        ::hpx::util::format(__VA_ARGS__)))) /**/

#if defined(HPX_DEBUG)
#if defined(HPX_COMPUTE_DEVICE_CODE)
#define HPX_ASSERT(expr) assert(expr)
#define HPX_ASSERT_MSG(expr, ...) HPX_ASSERT(expr)
#define HPX_ASSERT_LOCKED(l, expr) assert(expr)
#define HPX_ASSERT_LOCKED_MSG(l, expr, ...) HPX_ASSERT(expr)
#define HPX_ASSERT_EQ(lhs, rhs) HPX_ASSERT((lhs) == (rhs))
#define HPX_ASSERT_NEQ(lhs, rhs) HPX_ASSERT((lhs) != (rhs))
#define HPX_ASSERT_LT(lhs, rhs) HPX_ASSERT((lhs) < (rhs))
#define HPX_ASSERT_LTE(lhs, rhs) HPX_ASSERT((lhs) <= (rhs))
#define HPX_ASSERT_GT(lhs, rhs) HPX_ASSERT((lhs) > (rhs))
#define HPX_ASSERT_GTE(lhs, rhs) HPX_ASSERT((lhs) >= (rhs))
#else
#define HPX_ASSERT(expr) HPX_ASSERT_(expr, "")
#define HPX_ASSERT_MSG(expr, ...) HPX_ASSERT_(expr, __VA_ARGS__)
#define HPX_ASSERT_LOCKED(l, expr) HPX_ASSERT_LOCKED_(l, expr, "")
#define HPX_ASSERT_LOCKED_MSG(l, expr, ...)                                    \
    HPX_ASSERT_LOCKED_(l, expr, __VA_ARGS__)

#define HPX_ASSERT_BINARY_(lhs, rhs, op, op_str)                               \
    ([](auto const& hpx_assert_lhs, auto const& hpx_assert_rhs,                \
         ::hpx::source_location const& hpx_assert_loc) {                       \
        if (hpx_assert_lhs op hpx_assert_rhs)                                  \
        {                                                                      \
            return;                                                            \
        }                                                                      \
        ::hpx::assertion::detail::handle_assert(hpx_assert_loc,                \
            HPX_PP_STRINGIZE(lhs) op_str HPX_PP_STRINGIZE(rhs),                \
            ::hpx::util::format("'{}' vs. '{}'",                               \
                ::hpx::assertion::detail::format_assert_operand(               \
                    hpx_assert_lhs),                                           \
                ::hpx::assertion::detail::format_assert_operand(               \
                    hpx_assert_rhs)));                                         \
    }((lhs), (rhs), HPX_CURRENT_SOURCE_LOCATION())) /**/

#define HPX_ASSERT_EQ(lhs, rhs) HPX_ASSERT_BINARY_(lhs, rhs, ==, " == ")
#define HPX_ASSERT_NEQ(lhs, rhs) HPX_ASSERT_BINARY_(lhs, rhs, !=, " != ")
#define HPX_ASSERT_LT(lhs, rhs) HPX_ASSERT_BINARY_(lhs, rhs, <, " < ")
#define HPX_ASSERT_LTE(lhs, rhs) HPX_ASSERT_BINARY_(lhs, rhs, <=, " <= ")
#define HPX_ASSERT_GT(lhs, rhs) HPX_ASSERT_BINARY_(lhs, rhs, >, " > ")
#define HPX_ASSERT_GTE(lhs, rhs) HPX_ASSERT_BINARY_(lhs, rhs, >=, " >= ")
#endif
#else
#define HPX_ASSERT(expr)
#define HPX_ASSERT_MSG(expr, ...)
#define HPX_ASSERT_LOCKED(l, expr)
#define HPX_ASSERT_LOCKED_MSG(l, expr, ...)
#define HPX_ASSERT_EQ(lhs, rhs)
#define HPX_ASSERT_NEQ(lhs, rhs)
#define HPX_ASSERT_LT(lhs, rhs)
#define HPX_ASSERT_LTE(lhs, rhs)
#define HPX_ASSERT_GT(lhs, rhs)
#define HPX_ASSERT_GTE(lhs, rhs)
#endif

#define HPX_UNREACHABLE                                                        \
    HPX_ASSERT_(false,                                                         \
        "This code is meant to be unreachable. If you are seeing this error "  \
        "message it means that you have found a bug in HPX. Please report it " \
        "on the issue tracker: https://github.com/TheHPXProject/hpx/issues."); \
    std::terminate()

#define HPX_CURRENT_SOURCE_LOCATION() std::source_location::current()
#endif
