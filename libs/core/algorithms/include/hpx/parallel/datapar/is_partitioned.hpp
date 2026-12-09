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
#include <hpx/parallel/datapar/iterator_helpers.hpp>

#include <concepts>
#include <cstddef>
#include <iterator>
#include <type_traits>
#include <utility>

namespace hpx::parallel::detail {

    template <typename Pred, typename Proj, typename Vector>
    inline constexpr bool is_partitioned_pack_invocable_v = false;

    template <typename Pred, typename Proj, typename Vector>
        requires(std::is_invocable_v<Proj&, Vector const&>)
    inline constexpr bool is_partitioned_pack_invocable_v<Pred, Proj, Vector> =
        std::is_invocable_v<Pred&, std::invoke_result_t<Proj&, Vector const&>>;

    template <typename Pred, typename Proj, typename Vector>
    inline constexpr bool is_partitioned_pack_predicate_v = false;

    template <typename Pred, typename Proj, typename Vector>
        requires(is_partitioned_pack_invocable_v<Pred, Proj, Vector>)
    inline constexpr bool is_partitioned_pack_predicate_v<Pred, Proj, Vector> =
        requires(Pred& pred, Proj& proj, Vector const& v) {
            requires(!std::is_convertible_v<
                std::decay_t<decltype(HPX_INVOKE(pred, HPX_INVOKE(proj, v)))>,
                bool>);
            traits::count_bits(HPX_INVOKE(pred, HPX_INVOKE(proj, v)));
            traits::find_first_of(!HPX_INVOKE(pred, HPX_INVOKE(proj, v)));
        };

    template <typename ExPolicy, typename Iter, typename Sent, typename Pred,
        typename Proj>
    constexpr bool is_partitioned_datapar_compatible() noexcept
    {
        if constexpr (!util::detail::iterator_datapar_compatible_v<Iter> ||
            !util::detail::iterator_datapar_loadable_v<Iter> ||
            std::is_volatile_v<
                std::remove_reference_t<std::iter_reference_t<Iter>>> ||
            !(std::same_as<Iter, Sent> || std::sized_sentinel_for<Sent, Iter>) )
        {
            return false;
        }
        else
        {
            using value_type = std::iter_value_t<Iter>;
            using vector_type = traits::vector_pack_type_t<value_type,
                hpx::execution::policy_traits<
                    std::decay_t<ExPolicy>>::num_lanes>;

            return traits::vector_pack_size_v<vector_type> > 1 &&
                is_partitioned_pack_predicate_v<Pred, Proj, vector_type>;
        }
    }

    template <typename ExPolicy, typename Iter, typename PredProjected>
    partition_status datapar_is_partitioned_scan(
        Iter first, std::size_t count, PredProjected&& pred_projected)
    {
        using value_type = std::iter_value_t<Iter>;
        using vector_type = traits::vector_pack_type_t<value_type,
            hpx::execution::policy_traits<std::decay_t<ExPolicy>>::num_lanes>;
        constexpr std::size_t lanes = traits::vector_pack_size_v<vector_type>;

        bool saw_true = false;
        bool saw_false = false;
        while (count >= lanes)
        {
            auto values =
                traits::vector_pack_load<vector_type, value_type>::unaligned(
                    first);
            auto mask = HPX_INVOKE(pred_projected, std::as_const(values));
            std::size_t const true_count = traits::count_bits(mask);

            if (saw_false)
            {
                if (true_count != 0)
                    return partition_status::cancelled;
            }
            else if (true_count == lanes)
            {
                saw_true = true;
            }
            else
            {
                int const first_false = traits::find_first_of(!mask);
                // A partitioned mask has exactly first_false true lanes.
                if (true_count != static_cast<std::size_t>(first_false))
                    return partition_status::cancelled;

                saw_true = saw_true || true_count != 0;
                saw_false = true;
            }

            std::advance(first, lanes);
            count -= lanes;
        }

        while (count != 0)
        {
            bool const value = HPX_INVOKE(pred_projected, *first);
            if (value)
            {
                if (saw_false)
                    return partition_status::cancelled;
                saw_true = true;
            }
            else
            {
                saw_false = true;
            }
            ++first;
            --count;
        }

        return saw_false ? (saw_true ? partition_status::mixed :
                                       partition_status::is_not_partitioned) :
                           partition_status::is_partitioned;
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
            std::size_t const count =
                static_cast<std::size_t>(detail::distance(first, last));
            return datapar_is_partitioned_scan<ExPolicy>(
                       first, count, projected) != partition_status::cancelled;
        }
        else
        {
            return sequential_is_partitioned_t<ExPolicy>::invoke_default(
                first, last, HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Token, typename PredProjected>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    partition_status hpx_invoke(is_partitioned_part_t<ExPolicy>,
        Iter part_begin, std::size_t part_count, Token& tok,
        PredProjected& pred_projected)
    {
        if constexpr (is_partitioned_datapar_compatible<ExPolicy, Iter, Iter,
                          typename PredProjected::pred_type,
                          typename PredProjected::proj_type>())
        {
            if (tok.was_cancelled())
                return partition_status::cancelled;

            partition_status const status =
                datapar_is_partitioned_scan<ExPolicy>(
                    part_begin, part_count, pred_projected);
            if (status == partition_status::cancelled)
                tok.cancel();

            return tok.was_cancelled() ? partition_status::cancelled : status;
        }
        else
        {
            return is_partitioned_part_t<ExPolicy>::invoke_default(
                part_begin, part_count, tok, pred_projected);
        }
    }
}    // namespace hpx::parallel::detail

#endif
