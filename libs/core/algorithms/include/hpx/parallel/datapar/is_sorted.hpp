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
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/is_sorted.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/datapar/iteration_factors.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/util/invoke_projected.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <concepts>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    template <typename PredProj, typename T>
    struct is_sorted_datapar_order
      : std::integral_constant<datapar_order, datapar_order::none>
    {
    };

    template <typename Pred, typename Proj, typename T>
    struct is_sorted_datapar_order<util::invoke_projected<Pred, Proj>, T>
      : std::integral_constant<datapar_order,
            datapar_identity_v<Proj> ? datapar_order_v<Pred, T> :
                                       datapar_order::none>
    {
    };

    template <typename ExPolicy, typename Iter, typename PredProj>
    constexpr bool is_sorted_datapar_compatible() noexcept
    {
        using value_type = std::iter_value_t<Iter>;
        if constexpr (!std::contiguous_iterator<Iter> ||
            !util::detail::iterator_datapar_compatible_v<Iter,
                traits::policy_datapar_backend_t<ExPolicy>> ||
            !is_vectorizable_value_type_v<value_type,
                traits::policy_datapar_backend_t<ExPolicy>> ||
            is_sorted_datapar_order<std::decay_t<PredProj>,
                value_type>::value == datapar_order::none)
        {
            return false;
        }
        else
        {
            using vector_type =
                traits::datapar_pack_t<traits::policy_datapar_packs_t<ExPolicy>,
                    value_type>;
            return traits::vector_pack_size_v<vector_type> > 1;
        }
    }

    // Whether is_sorted and is_sorted_until called with ExPolicy on a range
    // of Iter run the kernel. The vectorpack policies do where
    // is_sorted_datapar_compatible allows it. The other policies do where
    // the result can't differ from the scalar loop: a comparator known to
    // order the values with < or > and an identity projection (compared
    // lane-wise), on a range of a value type they run through the kernels
    // (datapar_kernel_value_type_v), where the policy takes the kernels
    // (datapar_policy_takes_kernel_v). Each comparison of two neighbours
    // stands on its own, so a lane gives the same answer as the scalar loop,
    // also for NaN. For these policies an admitted call must run the kernel:
    // to_non_simd leaves them unchanged, so a fallback would select the same
    // overload again.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename PredProj>
    constexpr bool is_sorted_kernel_applies() noexcept
    {
        if constexpr (hpx::is_vectorpack_execution_policy_v<
                          std::decay_t<ExPolicy>>)
        {
            return is_sorted_datapar_compatible<ExPolicy, Iter, PredProj>();
        }
        else if constexpr (requires(std::decay_t<ExPolicy> const& policy) {
                               policy.to_simd();
                           })
        {
            // (nested, datapar_kernel_policy_t is named only for policies
            // that have a vectorpack counterpart)
            if constexpr (datapar_policy_takes_kernel_v<ExPolicy> &&
                is_sorted_datapar_compatible<datapar_kernel_policy_t<ExPolicy>,
                    Iter, PredProj>())
            {
                return datapar_kernel_value_type_v<std::iter_value_t<Iter>,
                    traits::policy_datapar_backend_t<ExPolicy>>;
            }
            else
            {
                return false;
            }
        }
        else
        {
            return false;
        }
    }

    // The whole-range calls of is_sorted that the kernel takes (see the
    // overload below).
    template <typename ExPolicy, typename Iter, typename Sent,
        typename PredProj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            (std::sized_sentinel_for<Sent, Iter> &&
                is_sorted_kernel_applies<ExPolicy, Iter, PredProj>()))
    struct is_sorted_takes_kernel<ExPolicy, Iter, Sent, PredProj>
      : std::true_type
    {
    };

    // Where the parts take the kernel, an iteration has the kernel's cost
    // (iteration_factors::is_sorted_kernel) instead of that of the
    // element-wise loop (see parts_iteration_cost); for is_sorted and
    // is_sorted_until.
    template <typename ExPolicy, typename Iter, typename PredProj>
        requires(is_sorted_kernel_applies<ExPolicy, Iter, PredProj>())
    struct parts_iteration_cost<sequential_is_sorted_t<ExPolicy>, Iter,
        PredProj>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::is_sorted_kernel;
    };

    template <typename ExPolicy, typename Iter, typename PredProj>
        requires(is_sorted_kernel_applies<ExPolicy, Iter, PredProj>())
    struct parts_iteration_cost<sequential_is_sorted_until_t<ExPolicy>, Iter,
        PredProj>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::is_sorted_kernel;
    };

    struct is_sorted_no_cancellation
    {
        constexpr bool was_cancelled() const noexcept
        {
            return false;
        }
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_is_sorted
    {
        // the index of the first element that compares less than the one
        // before it, count if there is none or tok was cancelled
        template <typename Iter, typename Token, typename PredProj>
        static std::size_t first_inversion(
            Iter first, std::size_t count, Token& tok, PredProj& pred_projected)
        {
            using value_type = std::iter_value_t<Iter>;
            using vector_type =
                traits::datapar_pack_t<traits::policy_datapar_packs_t<ExPolicy>,
                    value_type>;
            constexpr std::size_t num_lanes =
                traits::vector_pack_size_v<vector_type>;
            constexpr datapar_order order =
                is_sorted_datapar_order<std::decay_t<PredProj>,
                    value_type>::value;

            if (count <= 1)
                return count;

            std::size_t offset = 0;
            std::size_t remaining = count - 1;
            while (remaining >= num_lanes)
            {
                if (tok.was_cancelled())
                    return count;

                Iter previous_iter = first + offset;
                Iter current_iter = previous_iter + 1;
                auto previous = traits::vector_pack_load<vector_type,
                    value_type>::unaligned(previous_iter);
                auto current = traits::vector_pack_load<vector_type,
                    value_type>::unaligned(current_iter);
                auto mask = [&] {
                    if constexpr (order == datapar_order::ascending)
                        return current < previous;
                    else
                        return current > previous;
                }();
                if (int const lane = traits::find_first_of(mask); lane != -1)
                    return offset + static_cast<std::size_t>(lane) + 1;

                offset += num_lanes;
                remaining -= num_lanes;
            }

            while (remaining != 0)
            {
                if (tok.was_cancelled())
                    return count;

                if (HPX_INVOKE(pred_projected, *(first + offset + 1),
                        *(first + offset)))
                    return offset + 1;
                ++offset;
                --remaining;
            }
            return count;
        }

        template <typename Iter, typename Token, typename PredProj>
        static bool has_inversion(
            Iter first, std::size_t count, Token& tok, PredProj& pred_projected)
        {
            return first_inversion(first, count, tok, pred_projected) != count;
        }
    };

    // asks the token of a part of the parallel is_sorted_until whether a
    // part before this one was cancelled
    template <typename Token>
    struct is_sorted_until_part_cancellation
    {
        Token& tok;
        std::size_t base_idx;

        bool was_cancelled() const noexcept
        {
            return tok.was_cancelled(base_idx);
        }
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename PredProj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            (std::sized_sentinel_for<Sent, Iter> &&
                is_sorted_kernel_applies<ExPolicy, Iter, PredProj>()))
    constexpr bool hpx_invoke(sequential_is_sorted_t<ExPolicy>, Iter first,
        Sent last, PredProj&& pred_projected)
    {
        if constexpr (std::sized_sentinel_for<Sent, Iter> &&
            is_sorted_kernel_applies<ExPolicy, Iter, PredProj>())
        {
            is_sorted_no_cancellation tok;
            return !datapar_is_sorted<
                datapar_kernel_policy_t<ExPolicy>>::has_inversion(first,
                static_cast<std::size_t>(detail::distance(first, last)), tok,
                pred_projected);
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            return sequential_is_sorted<base_policy_type>(
                first, last, HPX_FORWARD(PredProj, pred_projected));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Token, typename PredProj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            is_sorted_kernel_applies<ExPolicy, Iter, PredProj>())
    Iter hpx_invoke(sequential_is_sorted_t<ExPolicy>, Iter part_begin,
        std::size_t part_size, Token& tok, PredProj& pred_projected)
    {
        if constexpr (is_sorted_kernel_applies<ExPolicy, Iter, PredProj>())
        {
            if (datapar_is_sorted<datapar_kernel_policy_t<ExPolicy>>::
                    has_inversion(part_begin, part_size, tok, pred_projected))
                tok.cancel();

            if (part_size == 0)
                return part_begin;
            return part_begin + part_size - 1;
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            return sequential_is_sorted<base_policy_type>(
                part_begin, part_size, tok, pred_projected);
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename PredProj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            (std::sized_sentinel_for<Sent, Iter> &&
                is_sorted_kernel_applies<ExPolicy, Iter, PredProj>()))
    constexpr Iter hpx_invoke(sequential_is_sorted_until_t<ExPolicy>,
        Iter first, Sent last, PredProj&& pred_projected)
    {
        if constexpr (std::sized_sentinel_for<Sent, Iter> &&
            is_sorted_kernel_applies<ExPolicy, Iter, PredProj>())
        {
            is_sorted_no_cancellation tok;
            return first +
                static_cast<std::iter_difference_t<Iter>>(datapar_is_sorted<
                    datapar_kernel_policy_t<ExPolicy>>::first_inversion(first,
                    static_cast<std::size_t>(detail::distance(first, last)),
                    tok, pred_projected));
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            return sequential_is_sorted_until<base_policy_type>(
                first, last, HPX_FORWARD(PredProj, pred_projected));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Token, typename PredProj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            is_sorted_kernel_applies<ExPolicy, Iter, PredProj>())
    Iter hpx_invoke(sequential_is_sorted_until_t<ExPolicy>,
        std::size_t base_idx, Iter part_begin, std::size_t part_size,
        Token& tok, PredProj& pred_projected)
    {
        if constexpr (is_sorted_kernel_applies<ExPolicy, Iter, PredProj>())
        {
            if (part_size == 0)
                return part_begin;

            is_sorted_until_part_cancellation<Token> part_tok{tok, base_idx};
            std::size_t const pos = datapar_is_sorted<
                datapar_kernel_policy_t<ExPolicy>>::first_inversion(part_begin,
                part_size, part_tok, pred_projected);
            if (pos != part_size)
                tok.cancel(base_idx + pos);

            return part_begin + (part_size - 1);
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            return sequential_is_sorted_until<base_policy_type>(
                base_idx, part_begin, part_size, tok, pred_projected);
        }
    }
}    // namespace hpx::parallel::detail

#endif
