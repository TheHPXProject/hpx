//  Copyright (c) 2019 Jan Melech
//  Copyright (c) 2022-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <hpx/modules/type_support.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <utility>
#endif

// clang-format off
#if defined(__clang__)
#  pragma clang diagnostic push
#  pragma clang diagnostic ignored "-Wmissing-field-initializers"
#elif defined (__GNUC__)
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
// clang-format on

namespace hpx::traits {

    namespace detail {

        ///////////////////////////////////////////////////////////////////////
        HPX_CXX_CORE_EXPORT struct wildcard
        {
            // Excluded hpx::util::unused_type from wildcard conversions
            // due to ambiguity (unused_type has own conversion to every type).
            template <typename T,
                typename Enable = std::enable_if_t<
                    !std::is_lvalue_reference_v<T> &&
                    !std::is_same_v<std::decay_t<T>, hpx::util::unused_type>>>
            operator T&&() const;

            template <typename T,
                typename Enable = std::enable_if_t<
                    std::is_copy_constructible_v<T> &&
                    !std::is_same_v<std::decay_t<T>, hpx::util::unused_type>>>
            operator T&() const;
        };

        HPX_CXX_CORE_EXPORT template <std::size_t N = 0>
        inline constexpr wildcard _wildcard{};

        // Same as wildcard, but doesn't convert to S itself or to one of its
        // base classes. S(wildcard) is ambiguous, as the wildcard could be the
        // only member of S as well as another S to copy or to move from.
        // Without the base classes, a struct that has no members except those
        // of its base isn't mistaken for one with a single member.
        HPX_CXX_CORE_EXPORT template <typename S>
        struct member_wildcard
        {
            template <typename T,
                typename Enable = std::enable_if_t<
                    !std::is_lvalue_reference_v<T> &&
                    !std::is_base_of_v<std::decay_t<T>, S> &&
                    !std::is_same_v<std::decay_t<T>, hpx::util::unused_type>>>
            operator T&&() const;

            template <typename T,
                typename Enable = std::enable_if_t<
                    std::is_copy_constructible_v<T> &&
                    !std::is_base_of_v<std::decay_t<T>, S> &&
                    !std::is_same_v<std::decay_t<T>, hpx::util::unused_type>>>
            operator T&() const;
        };

        ///////////////////////////////////////////////////////////////////////
        // clang-format off
        HPX_CXX_CORE_EXPORT template <typename T, std::size_t... I>
        constexpr auto is_brace_constructible(std::index_sequence<I...>, T*)
            // older versions of clang get confused by this
            // NOLINTNEXTLINE(bugprone-throw-keyword-missing)
            noexcept -> decltype(T{_wildcard<I>...}, std::true_type{})
        {
            return {};
        }
        // clang-format on

        HPX_CXX_CORE_EXPORT template <std::size_t... I>
        constexpr std::false_type is_brace_constructible(
            std::index_sequence<I...>, ...) noexcept
        {
            return {};
        }
    }    // namespace detail

    HPX_CXX_CORE_EXPORT template <typename T, std::size_t N>
    constexpr auto is_brace_constructible() noexcept
        -> decltype(detail::is_brace_constructible(
            std::make_index_sequence<N>{}, static_cast<T*>(nullptr)))
    {
        return {};
    }

    ///////////////////////////////////////////////////////////////////////////
#if defined(HPX_MSVC) && defined(HPX_HAVE_CXX_MODULES)
    // MSVC fails to properly implement the is_paren_constructible trait below
    // if C++ modules are enabled.
    HPX_CXX_CORE_EXPORT template <typename T, std::size_t N>
    constexpr auto is_paren_constructible() noexcept
    {
        // assume the struct is paren-constructible if it is brace-initializable
        return is_brace_constructible<T, N>();
    }

    HPX_CXX_CORE_EXPORT template <typename T>
    constexpr auto has_single_member() noexcept
    {
        return std::bool_constant<std::is_aggregate_v<T> &&
            !std::is_empty_v<T> && is_brace_constructible<T, 1>() &&
            !is_brace_constructible<T, 2>()>();
    }
#else
    namespace detail {

        HPX_CXX_CORE_EXPORT template <typename T, typename U>
        struct is_paren_constructible;

        template <typename T, std::size_t... I>
        struct is_paren_constructible<T, std::index_sequence<I...>>
          : std::is_constructible<T, decltype(_wildcard<I>)...>
        {
        };
    }    // namespace detail

    HPX_CXX_CORE_EXPORT template <typename T, std::size_t N>
    constexpr auto is_paren_constructible() noexcept
        -> detail::is_paren_constructible<T, std::make_index_sequence<N>>
    {
        return {};
    }

    // Whether T is a struct with exactly one member. Other classes that can be
    // created from one argument (e.g. smart pointers) are not aggregates.
    // An empty struct may have a member as well (if that is empty and marked with
    // [[no_unique_address]]), but there is nothing to serialize: its arity is 0.
    HPX_CXX_CORE_EXPORT template <typename T>
    constexpr auto has_single_member() noexcept
    {
        return std::bool_constant<std::is_aggregate_v<T> &&
            !std::is_empty_v<T> && is_brace_constructible<T, 1>() &&
            !is_brace_constructible<T, 2>() &&
            std::is_constructible_v<T, detail::member_wildcard<T>>>();
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    namespace detail {

        HPX_CXX_CORE_EXPORT template <std::size_t N>
        using size = std::integral_constant<std::size_t, N>;

        HPX_CXX_CORE_EXPORT template <typename T,
            typename Enable = std::enable_if_t < std::is_class_v<T> &&
                std::is_empty_v<T> >> constexpr size<0> arity() noexcept
        {
            return {};
        }

        // is_paren_constructible<T, 1> is false for all structs, see
        // member_wildcard
        HPX_CXX_CORE_EXPORT template <typename T,
            typename Enable = std::enable_if_t<traits::has_single_member<T>()>>
        constexpr size<1> arity() noexcept
        {
            return {};
        }

#define MAKE_ARITY_FUNC(count)                                                 \
    HPX_CXX_CORE_EXPORT template <typename T,                                  \
        typename Enable =                                                      \
            std::enable_if_t < traits::is_brace_constructible<T, count>() &&   \
            !traits::is_brace_constructible<T, count + 1>() &&                 \
            traits::is_paren_constructible<T, count>() >>                      \
                constexpr size<count> arity() noexcept                         \
    {                                                                          \
        return {};                                                             \
    }

        MAKE_ARITY_FUNC(2)
        MAKE_ARITY_FUNC(3)
        MAKE_ARITY_FUNC(4)
        MAKE_ARITY_FUNC(5)
        MAKE_ARITY_FUNC(6)
        MAKE_ARITY_FUNC(7)
        MAKE_ARITY_FUNC(8)
        MAKE_ARITY_FUNC(9)
        MAKE_ARITY_FUNC(10)
        MAKE_ARITY_FUNC(11)
        MAKE_ARITY_FUNC(12)
        MAKE_ARITY_FUNC(13)
        MAKE_ARITY_FUNC(14)
        MAKE_ARITY_FUNC(15)

#undef MAKE_ARITY_FUNC
    }    // namespace detail
}    // namespace hpx::traits

// clang-format off
#if defined(__clang__)
#  pragma clang diagnostic pop
#elif defined (__GNUC__)
#  pragma GCC diagnostic pop
#endif
// clang-format on
