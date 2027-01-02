//  Copyright (c) 2026 Aryan K. Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/is_partitioned.hpp>
#include <hpx/parallel/datapar/find.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <concepts>
#include <functional>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    template <typename Pred, typename Proj, typename Vector>
    concept is_partitioned_pack_predicate =
        requires(Pred& pred, Proj& proj, Vector const& v) {
            requires(!std::is_convertible_v<
                std::decay_t<decltype(HPX_INVOKE(pred, HPX_INVOKE(proj, v)))>,
                bool>);
            traits::any_of(HPX_INVOKE(pred, HPX_INVOKE(proj, v)));
            traits::find_first_of(!HPX_INVOKE(pred, HPX_INVOKE(proj, v)));
        };

    template <typename ExPolicy, typename Iter, typename Sent, typename Pred,
        typename Proj>
    constexpr bool is_partitioned_datapar_compatible() noexcept
    {
        if constexpr (!util::detail::iterator_datapar_compatible_v<Iter,
                          traits::policy_datapar_backend_t<ExPolicy>> ||
            !util::detail::iterator_datapar_loadable_v<Iter> ||
            !(std::same_as<Iter, Sent> || std::sized_sentinel_for<Sent, Iter>) )
        {
            return false;
        }
        else
        {
            using value_type = std::iter_value_t<Iter>;
            using vector_type =
                traits::datapar_pack_t<traits::policy_datapar_packs_t<ExPolicy>,
                    value_type>;

            // find_if's loops only read the elements: the projection is
            // called with the elements before and after the last full pack
            // as constant values
            return traits::vector_pack_size_v<vector_type> > 1 &&
                is_partitioned_pack_predicate<Pred, Proj, vector_type> &&
                std::is_invocable_v<Proj&, value_type const&>;
        }
    }

    // Whether [first, last) is partitioned by pred, which is called with
    // packs: find_if_not's loop finds the end of the leading elements pred
    // holds for, find_if's loop any element after them it holds for (which
    // makes the range not partitioned). Calls pred at most once for each
    // element if it gives masks for the packs.
    template <typename ExPolicy, typename Iter, typename Pred>
    partition_status datapar_is_partitioned_find(
        Iter first, Iter last, Pred& pred)
    {
        // the loops copy the function they're given: this one refers to pred
        auto const f = [&pred](auto const& v) { return HPX_INVOKE(pred, v); };

        Iter const first_false = datapar_find_position<ExPolicy>(
            first, last, util::detail::datapar_find_false_lane{f});
        if (first_false == last)
            return partition_status::is_partitioned;

        // (pred isn't called again with the element it doesn't hold for)
        if (datapar_find_position<ExPolicy>(std::next(first_false), last, f) !=
            last)
            return partition_status::cancelled;

        return first_false == first ? partition_status::is_not_partitioned :
                                      partition_status::mixed;
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename Pred, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    bool hpx_invoke(sequential_is_partitioned_t<ExPolicy>, Iter first,
        Sent last, Pred&& pred, Proj&& proj)
    {
        if constexpr (is_partitioned_datapar_compatible<ExPolicy, Iter, Sent,
                          Pred, Proj>())
        {
            auto projected = [&pred, &proj](auto&& value) {
                return HPX_INVOKE(pred,
                    HPX_INVOKE(proj, HPX_FORWARD(decltype(value), value)));
            };
            return datapar_is_partitioned_find<ExPolicy>(first,
                       std::next(first, detail::distance(first, last)),
                       projected) != partition_status::cancelled;
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            return sequential_is_partitioned_t<base_policy_type>{}(
                first, last, HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
        }
    }

    // The other policies (seq, and the overloads without a policy) run the
    // same loops for the predicates marked with hpx::simd_safe that find_if
    // takes its kernels for. Nobody can count the calls of the comparisons it
    // takes them for as well: those stay with find_if_not and find_if, which
    // are faster for short ranges.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Pred, typename Proj>
        requires(!hpx::is_vectorpack_execution_policy_v<ExPolicy> &&
            datapar_find_if_applies<ExPolicy, Iter,
                std::reference_wrapper<std::remove_reference_t<Pred>>,
                std::reference_wrapper<std::remove_reference_t<Proj>>>() &&
            !datapar_wrapped_bound_comparison<std::remove_cvref_t<Pred>,
                std::iter_value_t<Iter>>())
    bool hpx_invoke(sequential_is_partitioned_t<ExPolicy>, Iter first,
        Iter last, Pred&& pred, Proj&&)
    {
        auto kernel_pred =
            datapar_find_if_predicate<std::iter_value_t<Iter>>(std::ref(pred));
        return datapar_is_partitioned_find<datapar_kernel_policy_t<ExPolicy>>(
                   first, last, kernel_pred) != partition_status::cancelled;
    }

    // A part of the parallel is_partitioned on find_if_not's and find_if's
    // loops (see datapar_is_partitioned_find).
    template <typename ExPolicy, typename Iter, typename Token, typename Pred>
    partition_status datapar_is_partitioned_part(
        Iter part_begin, std::size_t part_count, Token& tok, Pred& pred)
    {
        if (tok.was_cancelled())
            return partition_status::cancelled;

        partition_status const status = datapar_is_partitioned_find<ExPolicy>(
            part_begin, std::next(part_begin, part_count), pred);
        if (status == partition_status::cancelled)
            tok.cancel();

        return tok.was_cancelled() ? partition_status::cancelled : status;
    }

    // Where the parts take find_if's loops on packs, an iteration has the
    // cost of find_if's kernel (iteration_factors::find_kernel) instead of
    // that of the element-wise loop (iteration_factors::is_partitioned; see
    // parts_iteration_cost).
    template <typename ExPolicy, typename Iter, typename Pred, typename Proj>
        requires(datapar_find_if_applies<ExPolicy, Iter, Pred, Proj>() ||
            (hpx::is_vectorpack_execution_policy_v<ExPolicy> &&
                is_partitioned_datapar_compatible<ExPolicy, Iter, Iter, Pred,
                    Proj>()))
    struct parts_iteration_cost<is_partitioned_part_t<ExPolicy>, Iter, Pred,
        Proj>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::find_kernel;
    };

    // The parts of the parallel is_partitioned run find_if_not's and
    // find_if's loops on packs: with the vectorpack policies for the
    // predicates that take packs, with the other policies for the predicates
    // find_if takes its kernels for (see datapar_find_if_applies), as the
    // whole range with these policies runs find_if_not and find_if.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Token, typename PredProjected>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_find_if_applies<ExPolicy, Iter,
                typename PredProjected::pred_type,
                typename PredProjected::proj_type>())
    partition_status hpx_invoke(is_partitioned_part_t<ExPolicy>,
        Iter part_begin, std::size_t part_count, Token& tok,
        PredProjected& pred_projected)
    {
        if constexpr (datapar_find_if_applies<ExPolicy, Iter,
                          typename PredProjected::pred_type,
                          typename PredProjected::proj_type>())
        {
            auto pred = datapar_find_if_predicate<std::iter_value_t<Iter>>(
                pred_projected.pred_);
            return datapar_is_partitioned_part<
                datapar_kernel_policy_t<ExPolicy>>(
                part_begin, part_count, tok, pred);
        }
        else if constexpr (is_partitioned_datapar_compatible<ExPolicy, Iter,
                               Iter, typename PredProjected::pred_type,
                               typename PredProjected::proj_type>())
        {
            return datapar_is_partitioned_part<ExPolicy>(
                part_begin, part_count, tok, pred_projected);
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            return is_partitioned_part_t<base_policy_type>{}(
                part_begin, part_count, tok, pred_projected);
        }
    }

    // (see parts_call_with_packs) For the whole range as well, which passes the
    // predicate and the projection by reference.
    template <typename ExPolicy, typename Iter, typename Pred, typename Proj>
        requires(datapar_find_if_applies<ExPolicy, Iter,
            std::reference_wrapper<Pred>, std::reference_wrapper<Proj>>())
    struct parts_call_with_packs<is_partitioned_part_t<ExPolicy>, Iter, Pred,
        Proj> : std::true_type
    {
    };
}    // namespace hpx::parallel::detail

#endif
