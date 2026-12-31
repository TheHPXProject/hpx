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
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>
#endif

// The probes below initialize each member with a single brace-enclosed
// wildcard on purpose. That intentionally leaves subobjects (for instance
// array members) initialized without their own braces and the remaining
// members default-initialized, so both warnings are expected here.
// clang-format off
#if defined(__clang__)
#  pragma clang diagnostic push
#  pragma clang diagnostic ignored "-Wmissing-field-initializers"
#  pragma clang diagnostic ignored "-Wmissing-braces"
#elif defined (__GNUC__)
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#  pragma GCC diagnostic ignored "-Wmissing-braces"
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

        // Whether T is a std::optional (hpx::optional is an alias for it).
        template <typename T>
        struct is_optional : std::false_type
        {
        };

        template <typename U>
        struct is_optional<std::optional<U>> : std::true_type
        {
        };

        // Whether T is a std::variant.
        template <typename T>
        struct is_variant : std::false_type
        {
        };

        template <typename... Ts>
        struct is_variant<std::variant<Ts...>> : std::true_type
        {
        };

        // A wildcard for a member-level braced probe: T{{_arity_wildcard},
        // ...}. It converts directly to std::variant (never to one of its
        // alternatives, which would make the choice ambiguous), and to
        // every other type except std::optional and std::variant. Without
        // a direct conversion to std::optional, list-initializing an
        // optional member falls back to the in_place / nullopt path
        // instead of being ambiguous between the direct conversion and
        // std::optional's converting constructor, which is what makes the
        // unbraced probe miscount such members (#8867). One braced
        // initializer per member binds to exactly one top-level member,
        // so array elements are never counted separately.
        HPX_CXX_CORE_EXPORT struct arity_wildcard
        {
            template <typename... Ts>
            operator std::variant<Ts...>() const;

            template <typename T,
                typename Enable =
                    std::enable_if_t<!std::is_lvalue_reference_v<T> &&
                        !is_optional<std::decay_t<T>>::value &&
                        !is_variant<std::decay_t<T>>::value>>
            operator T&&() const;

            template <typename T,
                typename Enable =
                    std::enable_if_t<std::is_copy_constructible_v<T> &&
                        !is_optional<std::decay_t<T>>::value &&
                        !is_variant<std::decay_t<T>>::value>>
            operator T&() const;
        };

        HPX_CXX_CORE_EXPORT template <std::size_t N = 0>
        inline constexpr arity_wildcard _arity_wildcard{};

        HPX_CXX_CORE_EXPORT template <typename T, std::size_t... I>
        constexpr auto is_unified_constructible(
            std::index_sequence<I...>, T*) noexcept
            -> decltype(T{{_arity_wildcard<I>}...}, std::true_type{})
        {
            return {};
        }

        HPX_CXX_CORE_EXPORT template <std::size_t... I>
        constexpr std::false_type is_unified_constructible(
            std::index_sequence<I...>, ...) noexcept
        {
            return {};
        }

        // Whether a wildcard initializes a member beyond the braced ones:
        // T{{wildcard}, ..., {wildcard}, wildcard}. The braced probe above
        // stops at the first member it cannot initialize from a single braced
        // wildcard (an empty member, for instance), which would report a count
        // that is too small for the struct; this tells such a member apart from
        // the end of the members. No single wildcard initializes every possible
        // member, so two of them are tried: one that converts to any type by
        // value, and one that converts to any lvalue reference, which is what
        // a reference to a non-copyable type needs.
        HPX_CXX_CORE_EXPORT struct value_wildcard
        {
            template <typename T>
            operator T() const;
        };

        HPX_CXX_CORE_EXPORT struct lvalue_wildcard
        {
            template <typename T>
            operator T&() const;
        };

        HPX_CXX_CORE_EXPORT template <typename T, std::size_t... I>
        constexpr auto has_value_member_beyond(
            std::index_sequence<I...>, T*) noexcept
            -> decltype(T{{_arity_wildcard<I>}..., value_wildcard{}},
                std::true_type{})
        {
            return {};
        }

        HPX_CXX_CORE_EXPORT template <std::size_t... I>
        constexpr std::false_type has_value_member_beyond(
            std::index_sequence<I...>, ...) noexcept
        {
            return {};
        }

        HPX_CXX_CORE_EXPORT template <typename T, std::size_t... I>
        constexpr auto has_reference_member_beyond(
            std::index_sequence<I...>, T*) noexcept
            -> decltype(T{{_arity_wildcard<I>}..., lvalue_wildcard{}},
                std::true_type{})
        {
            return {};
        }

        HPX_CXX_CORE_EXPORT template <std::size_t... I>
        constexpr std::false_type has_reference_member_beyond(
            std::index_sequence<I...>, ...) noexcept
        {
            return {};
        }

        // Whether the struct has a member beyond the first sizeof...(I) ones,
        // that is, whether either wildcard initializes a further member.
        HPX_CXX_CORE_EXPORT template <typename T, std::size_t... I>
        constexpr bool has_member_beyond(std::index_sequence<I...>) noexcept
        {
            constexpr bool value = decltype(has_value_member_beyond(
                std::index_sequence<I...>{}, static_cast<T*>(nullptr)))::value;
            constexpr bool reference = decltype(has_reference_member_beyond(
                std::index_sequence<I...>{}, static_cast<T*>(nullptr)))::value;
            return value || reference;
        }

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
#if defined(HPX_MSVC) && !defined(HPX_CLANG_VERSION)
    // MSVC doesn't initialize an aggregate from a parenthesized list of
    // wildcards if one of its members is an aggregate itself. The traits below
    // use braces instead to find out the same.
    namespace detail {

        // Same as wildcard, but converts to the base classes of S only.
        template <typename S>
        struct base_wildcard
        {
            template <typename T,
                typename Enable = std::enable_if_t<std::is_base_of_v<T, S> &&
                    !std::is_same_v<T, S>>>
            operator T() const;
        };

        // Same as base_wildcard, but using the conversion is an error.
        template <typename S>
        struct deleted_base_wildcard
        {
            template <typename T,
                typename Enable = std::enable_if_t<std::is_base_of_v<T, S> &&
                    !std::is_same_v<T, S>>>
            operator T() const = delete;
        };

        // Whether an initializer with braces of its own can replace the one
        // that follows the first sizeof...(I) ones. Empty braces don't
        // initialize a member that has an explicit default constructor, braces
        // with a wildcard do.
        template <typename T, std::size_t... I, std::size_t... J>
        constexpr bool accepts_braces(
            std::index_sequence<I...>, std::index_sequence<J...>) noexcept
        {
            return requires { T{_wildcard<I>..., {}, _wildcard<J>...}; } ||
                requires {
                    T{_wildcard<I>..., {_wildcard<>}, _wildcard<J>...};
                };
        }

        // Whether each of the sizeof...(I) initializers belongs to a member of
        // its own. Without braces, the elements of an array are initialized
        // separately. An initializer with braces stands for the whole array,
        // there are too many initializers then.
        template <typename T, std::size_t... I>
        constexpr bool has_one_initializer_per_member(
            std::index_sequence<I...>) noexcept
        {
            return (accepts_braces<T>(std::make_index_sequence<I>{},
                        std::make_index_sequence<sizeof...(I) - 1 - I>{}) &&
                ...);
        }

        template <typename T, std::size_t... I>
        constexpr bool is_paren_constructible(
            std::index_sequence<I...>) noexcept
        {
            if constexpr (std::is_constructible_v<T, decltype(_wildcard<I>)...>)
            {
                return true;
            }
            else if constexpr (std::is_aggregate_v<T> &&
                traits::is_brace_constructible<T, sizeof...(I)>())
            {
                return has_one_initializer_per_member<T>(
                    std::index_sequence<I...>{});
            }
            else
            {
                return false;
            }
        }

        // Whether the first initializer of T is used for a base class. A member
        // that can be created from any type accepts base_wildcard as well, but
        // it doesn't use the conversion, so it accepts deleted_base_wildcard,
        // too.
        template <typename T>
        constexpr bool has_base_initializer() noexcept
        {
            return requires { T{base_wildcard<T>{}}; } &&
                !requires { T{deleted_base_wildcard<T>{}}; };
        }
    }    // namespace detail

    HPX_CXX_CORE_EXPORT template <typename T, std::size_t N>
    constexpr auto is_paren_constructible() noexcept
    {
        return std::bool_constant<detail::is_paren_constructible<T>(
            std::make_index_sequence<N>{})>();
    }

    // See below.
    HPX_CXX_CORE_EXPORT template <typename T>
    constexpr auto has_single_member() noexcept
    {
        return std::bool_constant<std::is_aggregate_v<T> &&
            !std::is_empty_v<T> && is_brace_constructible<T, 1>() &&
            !is_brace_constructible<T, 2>() &&
            !detail::has_base_initializer<T>()>();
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

        // The probes look ahead by one member, so this is the largest
        // count of members that can be recognized.
        inline constexpr std::size_t max_member_count = 15;

        // Whether the braced-initializer probe accepts more members than can
        // be counted. Such a type must not be reported with the largest
        // supported count.
        template <typename T>
        constexpr bool has_too_many_members() noexcept
        {
            return is_unified_constructible(
                std::make_index_sequence<max_member_count + 1>{},
                static_cast<T*>(nullptr))
                .value;
        }

        // The largest count of members in [1, 15] accepted by the
        // braced-initializer probe (one braced initializer per member), or 0
        // if there is none.
        template <typename T, std::size_t N = max_member_count>
        constexpr std::size_t braced_member_arity_impl() noexcept
        {
            if constexpr (N == 1)
            {
                // A single member found by this probe still has to be a
                // member: the probe also accepts a derived class through its
                // base subobject.
                constexpr bool accepted =
                    is_unified_constructible(
                        std::make_index_sequence<1>{}, static_cast<T*>(nullptr))
                        .value &&
                    !is_unified_constructible(
                        std::make_index_sequence<2>{}, static_cast<T*>(nullptr))
                         .value &&
                    std::is_constructible_v<T, member_wildcard<T>>;
                return accepted ? 1 : 0;
            }
            else if constexpr (is_unified_constructible(
                                   std::make_index_sequence<N>{},
                                   static_cast<T*>(nullptr))
                                   .value &&
                !is_unified_constructible(
                    std::make_index_sequence<N + 1>{}, static_cast<T*>(nullptr))
                    .value)
            {
                return N;
            }
            else
            {
                return braced_member_arity_impl<T, N - 1>();
            }
        }

        template <typename T>
        constexpr std::size_t braced_member_arity_value() noexcept
        {
            return braced_member_arity_impl<T>();
        }

        // Whether the braced count N is a prefix only, that is, whether the
        // struct has a member beyond the first N members.
        template <typename T, std::size_t N>
        constexpr bool braced_count_is_prefix() noexcept
        {
            return has_member_beyond<T>(std::make_index_sequence<N>{});
        }

        // Whether the brace/paren condition (one initializer per member
        // without braces of their own, look-ahead by one member, and
        // parenthesized initialization) accepts N members.
        template <typename T, std::size_t N>
        constexpr bool brace_paren_accepts() noexcept
        {
            if constexpr (N == 1)
            {
                return traits::has_single_member<T>();
            }
            else
            {
                return traits::is_brace_constructible<T, N>() &&
                    !traits::is_brace_constructible<T, N + 1>() &&
                    traits::is_paren_constructible<T, N>();
            }
        }

        template <typename T, std::size_t N = max_member_count>
        constexpr std::size_t brace_paren_highest_count() noexcept
        {
            if constexpr (N == 0)
            {
                return 0;
            }
            else if constexpr (brace_paren_accepts<T, N>())
            {
                return N;
            }
            else
            {
                return brace_paren_highest_count<T, N - 1>();
            }
        }

        template <typename T, std::size_t N = 1>
        constexpr std::size_t brace_paren_lowest_count() noexcept
        {
            if constexpr (N > max_member_count)
            {
                return 0;
            }
            else if constexpr (brace_paren_accepts<T, N>())
            {
                return N;
            }
            else
            {
                return brace_paren_lowest_count<T, N + 1>();
            }
        }

        // The count of members in [1, 15] selected by the brace/paren
        // condition, or 0 if there is none. More than one count can be
        // accepted at once (a class with constructors taking different numbers
        // of arguments, for instance). Such a type has no count, as it had
        // none when there was one function per count and the call was
        // ambiguous.
        template <typename T>
        constexpr std::size_t brace_paren_count() noexcept
        {
            constexpr std::size_t highest = brace_paren_highest_count<T>();
            constexpr std::size_t lowest = brace_paren_lowest_count<T>();
            return highest == lowest ? highest : 0;
        }

        // The count of members to report for T, or 0 if they cannot be
        // counted. The brace/paren condition above is used as it is. The
        // braced-initializer probe is consulted for aggregates only, and only
        // if the brace/paren condition finds no count, or one that is too
        // small because of a member of type std::optional (#8867).
        //
        // Not every struct has to be supported: for unusual ones (empty
        // members next to a std::optional, references with default member
        // initializers) no count may be found, and users can provide a
        // serialize function for such a type instead.
        //
        // Two unusual shapes do get a count: a base class subobject and an
        // anonymous union member next to a std::optional are each counted as
        // one member by the braced probe, which struct_members cannot bind.
        // This is harmless, because the count is only used for the structured
        // binding in struct_members, and that compiles only if the number is
        // exactly the number of members. Such a type therefore fails to
        // compile as it did before this change, only with a different message.
        // Neither shape can be detected without reflection, while a single
        // std::optional member, or an array member next to another member, is
        // common enough to be worth supporting.
        template <typename T>
        constexpr std::size_t arity_value() noexcept
        {
            constexpr std::size_t brace_paren = brace_paren_count<T>();

            if constexpr (!std::is_aggregate_v<T>)
            {
                return brace_paren;
            }
            else if constexpr (has_too_many_members<T>())
            {
                return 0;
            }
            else
            {
                constexpr std::size_t braced = braced_member_arity_value<T>();

                // The braced probe stops at the first member it cannot
                // initialize from a single braced wildcard (an empty member,
                // for instance). If there is a member beyond that count, the
                // count is a prefix only, and the brace/paren count is smaller
                // still, so there is no count to report.
                if constexpr (braced > brace_paren)
                {
                    if constexpr (braced_count_is_prefix<T, braced>())
                    {
                        return 0;
                    }
                    else
                    {
                        return braced;
                    }
                }
                else
                {
                    return brace_paren;
                }
            }
        }

        // An empty struct has no members to serialize. This has to be kept
        // apart from a type whose members cannot be counted.
        HPX_CXX_CORE_EXPORT template <typename T,
            typename Enable = std::enable_if_t < std::is_class_v<T> &&
                std::is_empty_v<T> >> constexpr size<0> arity() noexcept
        {
            return {};
        }

        // The count of members of T, if it can be determined.
        HPX_CXX_CORE_EXPORT template <typename T,
            typename Enable = std::enable_if_t<(arity_value<T>() > 0)>>
        constexpr size<arity_value<T>()> arity() noexcept
        {
            return {};
        }
    }    // namespace detail
}    // namespace hpx::traits

// clang-format off
#if defined(__clang__)
#  pragma clang diagnostic pop
#elif defined (__GNUC__)
#  pragma GCC diagnostic pop
#endif
// clang-format on
