//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/execution.hpp>

#include <cstddef>
#include <type_traits>

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // The sequential dispatch points of the algorithms (sequential_find_t and
    // the like) are templates on the execution policy only to select the
    // datapar overloads. These ask the policy whether it is a vectorpack
    // policy and for its lane count, never for anything else. Instantiating
    // the dispatch points with this kind instead of the policy gives one
    // instantiation for all policies that aren't vectorpack policies
    // (seq, par, unseq, their task variants, and the policies rebound to an
    // executor or to parameters) and one per lane count otherwise.
    //
    // The kind answers the policy traits (hpx::execution::policy_traits reads
    // is_vectorpack and num_lanes from the members) and the mappings to_simd
    // and to_non_simd (they forward to the member functions), but it isn't
    // an execution policy (is_execution_policy_v is false).
    HPX_CXX_CORE_EXPORT template <bool Vectorpack, std::size_t Lanes = 0>
    struct policy_kind
    {
        static constexpr bool is_vectorpack = Vectorpack;

#if defined(HPX_HAVE_DATAPAR)
        static constexpr std::size_t num_lanes = Lanes;

        static constexpr policy_kind<true, Lanes> to_simd() noexcept
        {
            return {};
        }

        static constexpr policy_kind<false> to_non_simd() noexcept
        {
            return {};
        }
#endif
    };

    // The kind of an execution policy (or of a kind). Only the vectorpack
    // policies declare a lane count, policy_traits gives 0 for the others.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    using policy_kind_t =
#if defined(HPX_HAVE_DATAPAR)
        policy_kind<hpx::is_vectorpack_execution_policy_v<ExPolicy>,
            hpx::execution::policy_traits<std::decay_t<ExPolicy>>::num_lanes>;
#else
        policy_kind<false>;
#endif
}    // namespace hpx::parallel::detail
