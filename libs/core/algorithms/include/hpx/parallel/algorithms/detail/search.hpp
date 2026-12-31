//  Copyright (c) 2020 ETH Zurich
//  Copyright (c) 2014 Grant Mercer
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//
//  This file is based on the following cppreference possible implementation:
//  https://en.cppreference.com/w/cpp/algorithm/ranges/search
#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/coroutines.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/parallel/algorithms/detail/advance_to_sentinel.hpp>
#include <hpx/parallel/algorithms/detail/dispatch.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/util/adapt_placement_mode.hpp>
#include <hpx/parallel/util/cancellation_token.hpp>
#include <hpx/parallel/util/compare_projected.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/detail/clear_container.hpp>
#include <hpx/parallel/util/loop.hpp>
#include <hpx/parallel/util/partitioner.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <optional>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {
    /// \cond NOINTERNAL

    ///////////////////////////////////////////////////////////////////////////
    // sequential_search dispatch tag
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_search_t final
      : hpx::detail::tag_dispatch<sequential_search_t<ExPolicy>,
            hpx::detail::no_base>
    {
        // Whole range: the first position where [s_first, s_last) matches,
        // or the end of the range.
        template <typename FwdIter, typename Sent, typename FwdIter2,
            typename Sent2, typename Pred, typename Proj1, typename Proj2>
        static constexpr FwdIter invoke_default(FwdIter first, Sent last,
            FwdIter2 s_first, Sent2 s_last, Pred&& op, Proj1&& proj1,
            Proj2&& proj2)
        {
            for (;; ++first)
            {
                FwdIter it1 = first;
                for (FwdIter2 it2 = s_first;; (void) ++it1, ++it2)
                {
                    if (it2 == s_last)
                        return first;
                    if (it1 == last)
                        return it1;
                    if (!HPX_INVOKE(op, HPX_INVOKE(proj1, *it1),
                            HPX_INVOKE(proj2, *it2)))
                        break;
                }
            }
        }

        // Partitioned path: called from search::parallel() f1 for each chunk.
        // Checks each starting position in [base_idx, base_idx+part_size) for a
        // needle match; cancels tok at the first match position found.
        template <typename Iter1, typename Iter2, typename Token, typename Pred,
            typename Proj1, typename Proj2>
        static inline constexpr void invoke_default(Iter1 it, Iter2 s_first,
            std::size_t base_idx, std::size_t part_size, std::size_t diff,
            std::size_t count, Token& tok, Pred&& op, Proj1&& proj1,
            Proj2&& proj2)
        {
            using reference = typename std::iterator_traits<Iter1>::reference;
            Iter1 curr = it;
            util::const_loop_idx_n<ExPolicy>(base_idx, it, part_size, tok,
                [diff, count, s_first, &tok, &curr, op = HPX_FORWARD(Pred, op),
                    proj1 = HPX_FORWARD(Proj1, proj1),
                    proj2 = HPX_FORWARD(Proj2, proj2)](reference v,
                    std::size_t i) mutable HPX_LAMBDA_FORCEINLINE -> void {
                    ++curr;
                    if (HPX_INVOKE(op, HPX_INVOKE(proj1, v),
                            HPX_INVOKE(proj2, *s_first)))
                    {
                        std::size_t local_count = 1;
                        Iter2 needle = s_first;
                        Iter1 mid = curr;
                        // clang-format off
                        for (std::size_t len = 0;
                            local_count != diff && len != count;
                            ++local_count, ++len, ++mid)
                        // clang-format on
                        {
                            if (!HPX_INVOKE(op, HPX_INVOKE(proj1, *mid),
                                    HPX_INVOKE(proj2, *++needle)))
                                break;
                        }
                        if (local_count == diff)
                            tok.cancel(i);
                    }
                });
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // sequential_search_n dispatch tag
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_search_n_t final
      : hpx::detail::tag_dispatch<sequential_search_n_t<ExPolicy>,
            hpx::detail::no_base>
    {
        // Whole range of n >= count > 0 elements: the first position where
        // count elements match value_proj, or the end of the range.
        template <typename FwdIter, typename Sent, typename Size, typename V,
            typename Pred, typename Proj>
        static constexpr FwdIter invoke_default(FwdIter first, Sent last,
            typename std::iterator_traits<FwdIter>::difference_type n,
            Size count, V const& value_proj, Pred&& pred, Proj&& proj)
        {
            using difference_type =
                typename std::iterator_traits<FwdIter>::difference_type;

            FwdIter it = first;
            FwdIter end = first;
            std::advance(end, n - static_cast<difference_type>(count) + 1);

            for (; it != end; ++it)
            {
                FwdIter curr = it;
                Size matched = 0;

                while (matched < count &&
                    HPX_INVOKE(pred, HPX_INVOKE(proj, *curr), value_proj))
                {
                    ++curr;
                    ++matched;
                }

                if (matched == count)
                    return it;
            }

            return hpx::parallel::detail::advance_to_sentinel(first, last);
        }

        // Partitioned path: called from search_n::parallel() f1 for each chunk.
        // Checks each starting position in [base_idx, base_idx+part_size) for
        // count consecutive elements equal to value_proj.
        template <typename Iter, typename Size, typename V, typename Token,
            typename Pred, typename Proj>
        static inline constexpr void invoke_default(Iter it,
            std::size_t base_idx, std::size_t part_size,
            std::ptrdiff_t max_start, Size count, V const& value_proj,
            Token& tok, Pred&& pred, Proj&& proj)
        {
            using difference_type =
                typename std::iterator_traits<Iter>::difference_type;
            using reference = typename std::iterator_traits<Iter>::reference;
            std::size_t idx = 0;
            util::const_loop_idx_n<ExPolicy>(base_idx, it, part_size, tok,
                [max_start, count, it, &value_proj, &tok, &idx, &pred, &proj](
                    reference,
                    std::size_t abs_idx) mutable HPX_LAMBDA_FORCEINLINE
                -> void {
                    if (static_cast<difference_type>(abs_idx) >= max_start)
                        return;
                    Iter start = it;
                    std::advance(start, static_cast<difference_type>(idx));
                    ++idx;
                    Iter curr = start;
                    Size matched = 0;
                    while (matched < count &&
                        HPX_INVOKE(pred, HPX_INVOKE(proj, *curr), value_proj))
                    {
                        ++curr;
                        ++matched;
                    }
                    if (matched == count)
                        tok.cancel(abs_idx);
                });
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // search

    // The chunk function of hpx::search: checks each position of a part for
    // a match of the sequence and records the first match in the token. A
    // named type, so that executors can recognize the chunks.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter2,
        typename DifferenceType, typename SDifferenceType, typename Pred,
        typename Proj1, typename Proj2>
    struct search_iteration
    {
        using execution_policy_type = ExPolicy;

        SDifferenceType diff_;
        DifferenceType count_;
        hpx::parallel::util::cancellation_token<DifferenceType> tok_;
        FwdIter2 s_first_;
        Pred op_;
        Proj1 proj1_;
        Proj2 proj2_;

        template <typename FwdIter>
        void operator()(FwdIter it, std::size_t part_size, std::size_t base_idx)
        {
            sequential_search_t<policy_kind_t<ExPolicy>>{}(it, s_first_,
                base_idx, part_size, static_cast<std::size_t>(diff_),
                static_cast<std::size_t>(count_), tok_, op_, proj1_, proj2_);
        }
    };

    HPX_CXX_CORE_EXPORT template <typename FwdIter, typename Sent>
    struct search final : public algorithm<search<FwdIter, Sent>, FwdIter>
    {
        template <typename ExPolicy, typename Iter, typename Sent_,
            typename Iter2, typename Sent2, typename Pred, typename Proj1,
            typename Proj2>
        static constexpr bool calls_with_packs = parts_call_with_packs_v<
            sequential_search_t<policy_kind_t<ExPolicy>>, Iter, Iter2, Pred,
            Proj1, Proj2>;

        constexpr search() noexcept
          : algorithm<search, FwdIter>("search")
        {
        }

        template <typename ExPolicy, typename FwdIter2, typename Sent2,
            typename Pred, typename Proj1, typename Proj2>
        static constexpr FwdIter sequential(ExPolicy, FwdIter first, Sent last,
            FwdIter2 s_first, Sent2 s_last, Pred&& op, Proj1&& proj1,
            Proj2&& proj2)
        {
            return sequential_search_t<policy_kind_t<ExPolicy>>{}(first, last,
                s_first, s_last, HPX_FORWARD(Pred, op),
                HPX_FORWARD(Proj1, proj1), HPX_FORWARD(Proj2, proj2));
        }

        template <typename ExPolicy, typename FwdIter2, typename Sent2,
            typename Pred, typename Proj1, typename Proj2>
        static decltype(auto) parallel(ExPolicy&& orgpolicy, FwdIter first,
            Sent last, FwdIter2 s_first, Sent2 s_last, Pred&& op, Proj1&& proj1,
            Proj2&& proj2)
        {
            using difference_type =
                typename std::iterator_traits<FwdIter>::difference_type;
            using s_difference_type =
                typename std::iterator_traits<FwdIter2>::difference_type;
            using result =
                hpx::parallel::util::detail::algorithm_result<ExPolicy,
                    FwdIter>;
            constexpr bool has_scheduler_executor =
                hpx::execution_policy_has_scheduler_executor_v<ExPolicy>;

            // Use of hpx::distance instead of std::distance to support
            // sentinels
            s_difference_type diff =
                hpx::parallel::detail::distance(s_first, s_last);

            if constexpr (!has_scheduler_executor)
            {
                if (diff <= 0)
                    return result::get(HPX_MOVE(first));
            }

            difference_type count =
                hpx::parallel::detail::distance(first, last);

            if constexpr (!has_scheduler_executor)
            {
                if (diff > count)
                {
                    std::advance(
                        first, hpx::parallel::detail::distance(first, last));
                    return result::get(HPX_MOVE(first));
                }
            }

            hpx::parallel::util::cancellation_token<difference_type> tok(count);
            auto partitioner_count = count - (diff - 1);

            if constexpr (has_scheduler_executor)
            {
                if (diff <= 0 || diff > count)
                    partitioner_count = 0;

                if (diff <= 0)
                    tok.cancel(0);
            }

            decltype(auto) policy =
                hpx::execution::experimental::adapt_placement_mode(
                    HPX_FORWARD(ExPolicy, orgpolicy),
                    hpx::threads::thread_placement_hint::breadth_first);
            using policy_type = std::decay_t<decltype(policy)>;
            using handler = util::detail::handle_part_exceptions_t<policy_type,
                calls_with_packs<ExPolicy, FwdIter, Sent, FwdIter2, Sent2, Pred,
                    Proj1, Proj2>>;
            using partitioner =
                hpx::parallel::util::partitioner<decltype(policy), FwdIter,
                    void, handler>;

            // an iteration has the size of the comparison of two elements:
            // most positions don't match the first element of the sequence
            auto const size = task_size_of_iteration<ExPolicy,
                task_size_argument_t<FwdIter, Proj1>,
                task_size_argument_t<FwdIter2, Proj2>>(
                parts_iteration_cost_v<
                    sequential_search_t<policy_kind_t<ExPolicy>>, FwdIter,
                    FwdIter2, Pred, Proj1, Proj2>,
                op, first, s_first);
            auto f1 = search_iteration<policy_type, FwdIter2, difference_type,
                s_difference_type, std::decay_t<Pred>, std::decay_t<Proj1>,
                std::decay_t<Proj2>>{diff, count, tok, s_first,
                HPX_FORWARD(Pred, op), HPX_FORWARD(Proj1, proj1),
                HPX_FORWARD(Proj2, proj2)};

            auto f2 = [=](auto&&... data) mutable -> FwdIter {
                static_assert(sizeof...(data) < 2);

                // make sure iterators embedded in function object that is
                // attached to futures are invalidated
                util::detail::clear_container(data...);

                difference_type search_res = tok.get_data();
                std::advance(first, search_res);

                return HPX_MOVE(first);
            };

            return partitioner::call_with_index(
                HPX_FORWARD(decltype(policy), policy), first, partitioner_count,
                1, hpx::threads::detail::with_task_size(HPX_MOVE(f1), size),
                HPX_MOVE(f2));
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // search_n

    // The chunk function of hpx::search_n: checks each starting position of a
    // part for count elements matching the value and records the first match
    // in the token. ValueProj is std::optional of the projected value with a
    // scheduler executor (HasSchedulerExecutor).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, bool HasSchedulerExecutor,
        typename DifferenceType, typename Size, typename ValueProj,
        typename Pred, typename Proj>
    struct search_n_iteration
    {
        using execution_policy_type = ExPolicy;

        DifferenceType max_start_;
        Size count_;
        ValueProj value_proj_;
        Pred pred_;
        Proj proj_;
        hpx::parallel::util::cancellation_token<DifferenceType> tok_;

        template <typename FwdIter>
        void operator()(FwdIter it, std::size_t part_size, std::size_t base_idx)
        {
            if constexpr (HasSchedulerExecutor)
            {
                sequential_search_n_t<policy_kind_t<ExPolicy>>{}(it, base_idx,
                    part_size, static_cast<std::ptrdiff_t>(max_start_), count_,
                    *value_proj_, tok_, pred_, proj_);
            }
            else
            {
                sequential_search_n_t<policy_kind_t<ExPolicy>>{}(it, base_idx,
                    part_size, static_cast<std::ptrdiff_t>(max_start_), count_,
                    value_proj_, tok_, pred_, proj_);
            }
        }
    };

    HPX_CXX_CORE_EXPORT template <typename FwdIter, typename Sent>
    struct search_n final : public algorithm<search_n<FwdIter, Sent>, FwdIter>
    {
        constexpr search_n() noexcept
          : algorithm<search_n, FwdIter>("search_n")
        {
        }

        template <typename ExPolicy, typename Size, typename T, typename Pred,
            typename Proj>
        static FwdIter sequential(ExPolicy, FwdIter first, Sent last,
            Size count, T const& value, Pred&& pred, Proj&& proj)
        {
            using difference_type =
                typename std::iterator_traits<FwdIter>::difference_type;

            if (count <= 0)
                return first;
            if (first == last)
                return first;
            difference_type n = hpx::parallel::detail::distance(first, last);
            if (static_cast<difference_type>(count) > n)
            {
                return hpx::parallel::detail::advance_to_sentinel(first, last);
            }

            auto value_proj = proj(value);

            return sequential_search_n_t<policy_kind_t<ExPolicy>>{}(first, last,
                n, count, value_proj, HPX_FORWARD(Pred, pred),
                HPX_FORWARD(Proj, proj));
        }
        template <typename ExPolicy, typename Size, typename T, typename Pred,
            typename Proj>
        static decltype(auto) parallel(ExPolicy&& orgpolicy, FwdIter first,
            Sent last, Size count, T const& value, Pred&& pred, Proj&& proj)
        {
            if constexpr (hpx::execution_policy_has_scheduler_executor_v<
                              ExPolicy>)
            {
                namespace ex = hpx::execution::experimental;
                using base_type = algorithm<search_n<FwdIter, Sent>, FwdIter>;
                auto sched = orgpolicy.executor().sched();
                using exception_policy_type = decltype(ex::to_task(
                    orgpolicy.on(ex::scheduler_executor(sched))));
                auto deferred = ex::let_value(ex::schedule(sched),
                    [policy = HPX_FORWARD(ExPolicy, orgpolicy), first, last,
                        count, value = value, pred = HPX_FORWARD(Pred, pred),
                        proj = HPX_FORWARD(Proj, proj)]() mutable {
                        return parallel_impl(HPX_MOVE(policy), first, last,
                            count, value, HPX_MOVE(pred), HPX_MOVE(proj));
                    });
                auto handled = ex::let_error(HPX_MOVE(deferred),
                    typename base_type::template sender_algorithm_error_handler<
                        exception_policy_type>{});
                return ex::continues_on(HPX_MOVE(handled), HPX_MOVE(sched));
            }
            else
            {
                return parallel_impl(HPX_FORWARD(ExPolicy, orgpolicy), first,
                    last, count, value, HPX_FORWARD(Pred, pred),
                    HPX_FORWARD(Proj, proj));
            }
        }

        template <typename ExPolicy, typename Size, typename T, typename Pred,
            typename Proj>
        static decltype(auto) parallel_impl(ExPolicy&& orgpolicy, FwdIter first,
            Sent last, Size count, T const& value, Pred&& pred, Proj&& proj)
        {
            using result_type =
                util::detail::algorithm_result<ExPolicy, FwdIter>;
            using difference_type =
                typename std::iterator_traits<FwdIter>::difference_type;
            constexpr bool has_scheduler_executor =
                hpx::execution_policy_has_scheduler_executor_v<ExPolicy>;

            if constexpr (!has_scheduler_executor)
            {
                if (count <= 0)
                    return result_type::get(HPX_MOVE(first));

                if (first == last)
                    return result_type::get(HPX_MOVE(first));
            }

            difference_type n = 0;
            if (count > 0 && first != last)
                n = hpx::parallel::detail::distance(first, last);

            if constexpr (!has_scheduler_executor)
            {
                if (static_cast<difference_type>(count) > n)
                {
                    return result_type::get(
                        hpx::parallel::detail::advance_to_sentinel(
                            first, last));
                }
            }

            // Number of valid starting positions
            difference_type max_start = count <= 0 || first == last ||
                    static_cast<difference_type>(count) > n ?
                0 :
                n - static_cast<difference_type>(count) + 1;

            using projected_type = std::decay_t<decltype(proj(value))>;
            auto value_proj = [&] {
                if constexpr (has_scheduler_executor)
                {
                    std::optional<projected_type> projected;
                    if (max_start != 0)
                        projected.emplace(proj(value));
                    return projected;
                }
                else
                {
                    return proj(value);
                }
            }();

            decltype(auto) policy =
                hpx::execution::experimental::adapt_placement_mode(
                    HPX_FORWARD(ExPolicy, orgpolicy),
                    hpx::threads::thread_placement_hint::breadth_first);

            using policy_type = std::decay_t<decltype(policy)>;
            using partitioner = util::partitioner<policy_type, FwdIter, void>;

            hpx::parallel::util::cancellation_token<difference_type> tok(
                max_start);

            // an iteration compares up to count elements with the value, unless
            // the cost of the loop gives its time
            constexpr auto cost = parts_iteration_cost_v<
                sequential_search_n_t<policy_kind_t<ExPolicy>>, FwdIter, Pred,
                Proj>;
            auto const size = task_size_of_calls(cost,
                task_size_of_iteration<ExPolicy,
                    task_size_argument_t<FwdIter, Proj>, projected_type const&>(
                    cost, pred, first),
                [&] {
                    return max_start == 0 ? 0 : static_cast<std::size_t>(count);
                });
            auto f1 = search_n_iteration<policy_type, has_scheduler_executor,
                difference_type, Size, decltype(value_proj), std::decay_t<Pred>,
                std::decay_t<Proj>>{max_start, count, value_proj,
                HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj), tok};

            auto f2 = [first, last, count, max_start, tok](
                          auto&&... data) mutable -> FwdIter {
                util::detail::clear_container(data...);

                if (count <= 0)
                    return HPX_MOVE(first);

                difference_type idx = tok.get_data();
                if (idx == max_start)
                {
                    return HPX_MOVE(hpx::parallel::detail::advance_to_sentinel(
                        first, last));
                }

                std::advance(first, idx);
                return HPX_MOVE(first);
            };

            return partitioner::call_with_index(
                HPX_FORWARD(decltype(policy), policy), first, max_start, 1,
                hpx::threads::detail::with_task_size(HPX_MOVE(f1), size),
                HPX_MOVE(f2));
        }
    };
    /// \endcond
}    // namespace hpx::parallel::detail
