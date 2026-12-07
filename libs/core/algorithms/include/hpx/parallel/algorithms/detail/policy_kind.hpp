//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/execution.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // The sequential dispatch points of the algorithms (sequential_find_t and
    // the like) are templates on the execution policy only to select the
    // datapar overloads and the loops below them (util::loop_n and the like).
    // These ask the policy whether it is a vectorpack policy, for its lane
    // count and whether it is unsequenced (the unseq loops), never for
    // anything else. Instantiating the dispatch points with this kind instead
    // of the policy gives one instantiation for all sequenced and parallel
    // policies (seq, par, their task variants, and the policies rebound to an
    // executor or to parameters), one for all unsequenced ones (unseq,
    // par_unseq, ...) and one per lane count for the vectorpack ones.
    //
    // The kind answers the policy traits (hpx::execution::policy_traits reads
    // is_vectorpack, is_unsequenced and num_lanes from the members) and the
    // mappings to_simd and to_non_simd (they forward to the member functions)
    // as the policies do, but it isn't an execution policy
    // (is_execution_policy_v is false). With datapar, the kind also carries
    // the backend of the policy (policy_datapar_backend_t), which the
    // datapar overloads ask: one instantiation per backend.
#if defined(HPX_HAVE_DATAPAR)
    HPX_CXX_CORE_EXPORT template <bool Vectorpack, bool Unsequenced,
        std::size_t Lanes = 0,
        typename Backend = hpx::parallel::traits::default_datapar_backend_t>
#else
    HPX_CXX_CORE_EXPORT template <bool Vectorpack, bool Unsequenced,
        std::size_t Lanes = 0>
#endif
    struct policy_kind
    {
        static constexpr bool is_vectorpack = Vectorpack;
        static constexpr bool is_unsequenced = Unsequenced;

#if defined(HPX_HAVE_DATAPAR)
        static constexpr std::size_t num_lanes = Lanes;

        using datapar_backend = Backend;

        // the vectorpack policies aren't unsequenced policies
        static constexpr policy_kind<true, false, Lanes, Backend>
        to_simd() noexcept
        {
            return {};
        }

        // a kind of a policy that isn't a vectorpack one maps to itself
        static constexpr policy_kind<false, Unsequenced, 0, Backend>
        to_non_simd() noexcept
        {
            return {};
        }
#endif
    };

    // The kind of an execution policy (or of a kind): its policy traits.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy,
        typename Traits = hpx::execution::policy_traits<std::decay_t<ExPolicy>>>
    using policy_kind_t =
#if defined(HPX_HAVE_DATAPAR)
        policy_kind<Traits::is_vectorpack, Traits::is_unsequenced,
            Traits::num_lanes,
            hpx::parallel::traits::policy_datapar_backend_t<ExPolicy>>;
#else
        policy_kind<Traits::is_vectorpack, Traits::is_unsequenced>;
#endif

    // The kind of an execution policy for the dispatch points of algorithms
    // that have no unsequenced implementation (no unseq loops below them):
    // the unsequenced policies run the code of the sequenced and parallel
    // ones (their datapar kernels included) and share their instantiation.
    // Use policy_kind_t wherever the default implementation runs loops that
    // have unseq overloads (util::loop_n and the like), otherwise unseq and
    // par_unseq lose them.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy,
        typename Traits = hpx::execution::policy_traits<std::decay_t<ExPolicy>>>
    using policy_kind_no_unseq_t =
#if defined(HPX_HAVE_DATAPAR)
        policy_kind<Traits::is_vectorpack, false, Traits::num_lanes,
            hpx::parallel::traits::policy_datapar_backend_t<ExPolicy>>;
#else
        policy_kind<Traits::is_vectorpack, false>;
#endif
}    // namespace hpx::parallel::detail
