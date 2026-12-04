//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file known_operations.hpp
/// Comparators and projections whose effect on packs the datapar algorithms
/// know, and the policies that take their vector kernels.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/modules/type_support.hpp>

#include <functional>
#include <type_traits>

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // The order a comparator gives on values of type T: comparators known to
    // compare values of type T with < (ascending) or > (descending), so that
    // a kernel can compare packs of T lane-wise instead of calling them.
    // std::less<U> and std::greater<U> convert to U first, which may change
    // the order, so they count only for U = T (or void).
    enum class datapar_order
    {
        none,
        ascending,
        descending
    };

    template <typename Comp, typename T>
    struct datapar_order_of
      : std::integral_constant<datapar_order, datapar_order::none>
    {
    };

    template <typename T>
    struct datapar_order_of<std::less<T>, T>
      : std::integral_constant<datapar_order, datapar_order::ascending>
    {
    };

    template <typename T>
    struct datapar_order_of<std::less<>, T>
      : std::integral_constant<datapar_order, datapar_order::ascending>
    {
    };

    template <typename T>
    struct datapar_order_of<std::ranges::less, T>
      : std::integral_constant<datapar_order, datapar_order::ascending>
    {
    };

    template <typename T>
    struct datapar_order_of<hpx::parallel::detail::less, T>
      : std::integral_constant<datapar_order, datapar_order::ascending>
    {
    };

    template <typename T>
    struct datapar_order_of<std::greater<T>, T>
      : std::integral_constant<datapar_order, datapar_order::descending>
    {
    };

    template <typename T>
    struct datapar_order_of<std::greater<>, T>
      : std::integral_constant<datapar_order, datapar_order::descending>
    {
    };

    template <typename T>
    struct datapar_order_of<std::ranges::greater, T>
      : std::integral_constant<datapar_order, datapar_order::descending>
    {
    };

    template <typename T>
    struct datapar_order_of<hpx::parallel::detail::greater, T>
      : std::integral_constant<datapar_order, datapar_order::descending>
    {
    };

    template <typename Comp, typename T>
    inline constexpr datapar_order datapar_order_v =
        datapar_order_of<std::decay_t<Comp>, T>::value;

    ///////////////////////////////////////////////////////////////////////////
    // Projections known to leave the values unchanged.
    template <typename Proj>
    inline constexpr bool datapar_identity_v =
        std::is_same_v<std::decay_t<Proj>, hpx::identity> ||
        std::is_same_v<std::decay_t<Proj>, std::identity>;

    ///////////////////////////////////////////////////////////////////////////
    // Whether a policy takes a vector kernel whose result can't differ from
    // the scalar algorithm's. The vectorpack policies (simd, par_simd, ...)
    // always do. The other policies (seq, par, ...) do where the backend has
    // fast pack operations: the emulation runs each pack operation as a loop
    // over the lanes, which is slower than the scalar algorithm.
    template <typename ExPolicy>
    inline constexpr bool datapar_policy_takes_kernel_v =
#if defined(HPX_HAVE_DATAPAR_EMULATION)
        hpx::is_vectorpack_execution_policy_v<std::decay_t<ExPolicy>>;
#else
        true;
#endif
}    // namespace hpx::parallel::detail

#endif
