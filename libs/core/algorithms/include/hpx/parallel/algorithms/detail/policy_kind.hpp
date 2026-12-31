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
    // the like) are templates on the execution policy only to select their
    // overloads and the loops below them (util::loop_n and the like). These ask
    // the policy for its kind, never for anything else. Instantiating the
    // dispatch points with this kind instead of the policy gives one
    // instantiation for all sequenced and parallel policies (seq, par, their
    // task variants, and the policies rebound to an executor or to parameters)
    // and one for all unsequenced ones (unseq, par_unseq, ...).
    //
    // The kind answers the policy traits (hpx::execution::policy_traits reads
    // is_vectorpack and is_unsequenced from the members) as the policies do,
    // but it isn't an execution policy (is_execution_policy_v is false).
    // Policies whose overloads ask for more specialize policy_kind_of, and
    // policy_kind for their Backend: one instantiation for each Lanes and
    // Backend.
    HPX_CXX_CORE_EXPORT template <bool Vectorpack, bool Unsequenced,
        std::size_t Lanes = 0, typename Backend = void>
    struct policy_kind
    {
        static constexpr bool is_vectorpack = Vectorpack;
        static constexpr bool is_unsequenced = Unsequenced;
    };

    // The kind of the execution policy (or kind) ExPolicy, taken as an
    // unsequenced one if Unsequenced is true.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, bool Unsequenced>
    struct policy_kind_of
    {
        using type =
            policy_kind<hpx::execution::policy_traits<ExPolicy>::is_vectorpack,
                Unsequenced>;
    };

    // The kind of an execution policy (or of a kind): its policy traits.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    using policy_kind_t = policy_kind_of<std::decay_t<ExPolicy>,
        hpx::execution::policy_traits<std::decay_t<ExPolicy>>::is_unsequenced>::
        type;

    // The kind of an execution policy for the dispatch points of algorithms
    // that have no unsequenced implementation (no unseq loops below them):
    // the unsequenced policies run the code of the sequenced and parallel
    // ones and share their instantiation. Use policy_kind_t wherever the
    // default implementation runs loops that have unseq overloads
    // (util::loop_n and the like), otherwise unseq and par_unseq lose them.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    using policy_kind_no_unseq_t =
        policy_kind_of<std::decay_t<ExPolicy>, false>::type;

    ///////////////////////////////////////////////////////////////////////////
    // The policy whose loops (util::loop_n and the like) call their function
    // with one element at a time and that is like ExPolicy otherwise: ExPolicy
    // itself, unless its loops hand several elements to a call.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct element_wise_policy
    {
        using type = ExPolicy;
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    using element_wise_policy_t =
        element_wise_policy<std::decay_t<ExPolicy>>::type;

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr bool is_element_wise_policy_v =
        std::is_same_v<element_wise_policy_t<ExPolicy>, std::decay_t<ExPolicy>>;
}    // namespace hpx::parallel::detail

#include <hpx/parallel/util/detail/policy_specializations.hpp>
