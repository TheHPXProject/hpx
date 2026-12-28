//  Copyright (c) 2019 Jan Melech
//  Copyright (c) 2022-2025 Hartmut Kaiser
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if !defined(HPX_HAVE_CXX26_REFLECTION)

#include <hpx/serialization/traits/brace_initializable_traits.hpp>

// We use std::tuple instead of hpx::tuple to avoid circular dependencies
// between the serialization and datastructure modules.
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <tuple>
#endif

namespace hpx::serialization::detail {

    // Calls f with the members of a struct serialized as a whole (see
    // serialize_struct), as a tuple of references, for the struct's arity.
    // serialize_struct saves and loads them, hpx::traits::needs_preprocessing
    // looks at their types. f runs inside the scope of the structured
    // binding: for a tuple-like type whose get<I>() returns by value, the
    // references refer to values that live only as long as that scope.
    template <typename T, typename F>
    constexpr decltype(auto) struct_members(
        T& t, hpx::traits::detail::size<1>, F&& f)
    {
        auto& [p1] = t;
        return HPX_FORWARD(F, f)(std::forward_as_tuple(p1));
    }

    template <typename T, typename F>
    constexpr decltype(auto) struct_members(
        T& t, hpx::traits::detail::size<2>, F&& f)
    {
        auto& [p1, p2] = t;
        return HPX_FORWARD(F, f)(std::forward_as_tuple(p1, p2));
    }

    template <typename T, typename F>
    constexpr decltype(auto) struct_members(
        T& t, hpx::traits::detail::size<3>, F&& f)
    {
        auto& [p1, p2, p3] = t;
        return HPX_FORWARD(F, f)(std::forward_as_tuple(p1, p2, p3));
    }

    template <typename T, typename F>
    constexpr decltype(auto) struct_members(
        T& t, hpx::traits::detail::size<4>, F&& f)
    {
        auto& [p1, p2, p3, p4] = t;
        return HPX_FORWARD(F, f)(std::forward_as_tuple(p1, p2, p3, p4));
    }

    template <typename T, typename F>
    constexpr decltype(auto) struct_members(
        T& t, hpx::traits::detail::size<5>, F&& f)
    {
        auto& [p1, p2, p3, p4, p5] = t;
        return HPX_FORWARD(F, f)(std::forward_as_tuple(p1, p2, p3, p4, p5));
    }

    template <typename T, typename F>
    constexpr decltype(auto) struct_members(
        T& t, hpx::traits::detail::size<6>, F&& f)
    {
        auto& [p1, p2, p3, p4, p5, p6] = t;
        return HPX_FORWARD(F, f)(std::forward_as_tuple(p1, p2, p3, p4, p5, p6));
    }

    template <typename T, typename F>
    constexpr decltype(auto) struct_members(
        T& t, hpx::traits::detail::size<7>, F&& f)
    {
        auto& [p1, p2, p3, p4, p5, p6, p7] = t;
        return HPX_FORWARD(F, f)(
            std::forward_as_tuple(p1, p2, p3, p4, p5, p6, p7));
    }

    template <typename T, typename F>
    constexpr decltype(auto) struct_members(
        T& t, hpx::traits::detail::size<8>, F&& f)
    {
        auto& [p1, p2, p3, p4, p5, p6, p7, p8] = t;
        return HPX_FORWARD(F, f)(
            std::forward_as_tuple(p1, p2, p3, p4, p5, p6, p7, p8));
    }

    template <typename T, typename F>
    constexpr decltype(auto) struct_members(
        T& t, hpx::traits::detail::size<9>, F&& f)
    {
        auto& [p1, p2, p3, p4, p5, p6, p7, p8, p9] = t;
        return HPX_FORWARD(F, f)(
            std::forward_as_tuple(p1, p2, p3, p4, p5, p6, p7, p8, p9));
    }

    template <typename T, typename F>
    constexpr decltype(auto) struct_members(
        T& t, hpx::traits::detail::size<10>, F&& f)
    {
        auto& [p1, p2, p3, p4, p5, p6, p7, p8, p9, p10] = t;
        return HPX_FORWARD(F, f)(
            std::forward_as_tuple(p1, p2, p3, p4, p5, p6, p7, p8, p9, p10));
    }

    template <typename T, typename F>
    constexpr decltype(auto) struct_members(
        T& t, hpx::traits::detail::size<11>, F&& f)
    {
        auto& [p1, p2, p3, p4, p5, p6, p7, p8, p9, p10, p11] = t;
        return HPX_FORWARD(F, f)(std::forward_as_tuple(
            p1, p2, p3, p4, p5, p6, p7, p8, p9, p10, p11));
    }

    template <typename T, typename F>
    constexpr decltype(auto) struct_members(
        T& t, hpx::traits::detail::size<12>, F&& f)
    {
        auto& [p1, p2, p3, p4, p5, p6, p7, p8, p9, p10, p11, p12] = t;
        return HPX_FORWARD(F, f)(std::forward_as_tuple(
            p1, p2, p3, p4, p5, p6, p7, p8, p9, p10, p11, p12));
    }

    template <typename T, typename F>
    constexpr decltype(auto) struct_members(
        T& t, hpx::traits::detail::size<13>, F&& f)
    {
        auto& [p1, p2, p3, p4, p5, p6, p7, p8, p9, p10, p11, p12, p13] = t;
        return HPX_FORWARD(F, f)(std::forward_as_tuple(
            p1, p2, p3, p4, p5, p6, p7, p8, p9, p10, p11, p12, p13));
    }

    template <typename T, typename F>
    constexpr decltype(auto) struct_members(
        T& t, hpx::traits::detail::size<14>, F&& f)
    {
        auto& [p1, p2, p3, p4, p5, p6, p7, p8, p9, p10, p11, p12, p13, p14] = t;
        return HPX_FORWARD(F, f)(std::forward_as_tuple(
            p1, p2, p3, p4, p5, p6, p7, p8, p9, p10, p11, p12, p13, p14));
    }

    template <typename T, typename F>
    constexpr decltype(auto) struct_members(
        T& t, hpx::traits::detail::size<15>, F&& f)
    {
        auto& [p1, p2, p3, p4, p5, p6, p7, p8, p9, p10, p11, p12, p13, p14,
            p15] = t;
        return HPX_FORWARD(F, f)(std::forward_as_tuple(
            p1, p2, p3, p4, p5, p6, p7, p8, p9, p10, p11, p12, p13, p14, p15));
    }
}    // namespace hpx::serialization::detail

#endif
