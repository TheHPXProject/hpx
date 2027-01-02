//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::traits {

    ///////////////////////////////////////////////////////////////////////////
    // Whether std::ranges::iter_swap and std::ranges::iter_move use an
    // iter_swap or iter_move the iterators provide, which code that
    // exchanges or moves the elements of contiguous ranges through pointers
    // (or with memmove) would bypass: contiguity makes access through a
    // pointer equivalent to dereferencing the iterator, but leaves these two
    // free to be customized.
    //
    // The rules are those of the customization points ([iterator.cust.swap],
    // [iterator.cust.move]): an iter_swap or iter_move found by
    // argument-dependent lookup with a declaration of the name in scope that
    // blocks the ordinary lookup (two arguments of any types for iter_swap,
    // none for iter_move),
    // for operands of which at least one has class (unions included) or
    // enumeration type. The generic std::iter_swap, which the lookup finds
    // for the iterators of the standard library, is ambiguous with the
    // deleted one and doesn't count; pointers to arithmetic types have no
    // associated namespaces. A customization may take only lvalues or only
    // rvalues, the traits are true if one is found for any of them. Callers
    // should pass lvalues to std::ranges::iter_swap, as the algorithms of the
    // standard library do: iter_swap(first++, --last) doesn't find a
    // customization that takes references to its operands.
    namespace detail::iterator_customization {

        template <typename Iter1, typename Iter2>
        void iter_swap(Iter1, Iter2) = delete;

        // (declared, not deleted: MSVC finds no iter_move by
        // argument-dependent lookup beside a deleted one, VSO-3077350; with
        // no parameters it never takes part in overload resolution either)
        void iter_move();

        template <typename T>
        inline constexpr bool class_or_enum_v =
            std::is_class_v<std::remove_cvref_t<T>> ||
            std::is_union_v<std::remove_cvref_t<T>> ||
            std::is_enum_v<std::remove_cvref_t<T>>;

        // (Iter1 and Iter2 are references for lvalues, else rvalues)
        template <typename Iter1, typename Iter2>
        concept finds_iter_swap = requires(Iter1&& it1, Iter2&& it2) {
            iter_swap(static_cast<Iter1 &&>(it1), static_cast<Iter2 &&>(it2));
        };

        template <typename Iter>
        concept finds_iter_move =
            requires(Iter&& it) { iter_move(static_cast<Iter &&>(it)); };

        template <typename Iter1, typename Iter2>
        concept has_custom_iter_swap =
            (class_or_enum_v<Iter1> || class_or_enum_v<Iter2>) &&
            (finds_iter_swap<Iter1&, Iter2&> ||
                finds_iter_swap<Iter1&, Iter2> ||
                finds_iter_swap<Iter1, Iter2&> ||
                finds_iter_swap<Iter1, Iter2>);

        template <typename Iter>
        concept has_custom_iter_move = class_or_enum_v<Iter> &&
            (finds_iter_move<Iter&> || finds_iter_move<Iter>);
    }    // namespace detail::iterator_customization

    HPX_CXX_CORE_EXPORT template <typename Iter1, typename Iter2>
    inline constexpr bool has_custom_iter_swap_v =
        detail::iterator_customization::has_custom_iter_swap<Iter1, Iter2>;

    HPX_CXX_CORE_EXPORT template <typename Iter>
    inline constexpr bool has_custom_iter_move_v =
        detail::iterator_customization::has_custom_iter_move<Iter>;
}    // namespace hpx::traits
