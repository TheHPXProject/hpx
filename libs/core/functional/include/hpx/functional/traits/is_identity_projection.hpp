//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file is_identity_projection.hpp
/// Projections the algorithms know to leave the values unchanged.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/type_support.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <type_traits>
#endif

namespace hpx::traits {

    /// Whether the projection \a Proj gives its argument unchanged, as
    /// hpx::identity and std::identity do. The algorithms then use the
    /// elements without calling the projection: the data-parallel algorithms
    /// load packs of elements, and an algorithm may read an element more than
    /// once.
    ///
    /// Specialize it for a projection type deriving from std::true_type. The
    /// projection must have no side effects. Wrappers of function objects
    /// (see wrapped_function_traits) are identities if the projection they
    /// wrap is one.
    HPX_CXX_CORE_EXPORT template <typename Proj, typename Enable = void>
    struct is_identity_projection : std::false_type
    {
    };

    /// Whether the projection \a Proj gives its argument unchanged (see
    /// is_identity_projection).
    HPX_CXX_CORE_EXPORT template <typename Proj>
    inline constexpr bool is_identity_projection_v =
        is_identity_projection<std::remove_cvref_t<Proj>>::value;

    template <>
    struct is_identity_projection<hpx::identity> : std::true_type
    {
    };

    template <>
    struct is_identity_projection<std::identity> : std::true_type
    {
    };

    // wrappers are identities if the projection they wrap is one
    template <typename Proj>
    struct is_identity_projection<Proj,
        std::enable_if_t<wrapping_function<Proj>>>
      : is_identity_projection<wrapped_function_t<Proj>>
    {
    };
}    // namespace hpx::traits
