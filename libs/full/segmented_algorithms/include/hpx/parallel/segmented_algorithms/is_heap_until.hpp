//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/parallel/segmented_algorithms/detail/capture_dispatch.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <exception>
#include <iterator>
#include <list>
#include <new>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {

    // Compare children on their owning locality. Only the parents need to be
    // collected; the child range remains in its partition throughout.
    template <typename SegIter>
    struct segmented_heap_check_block
      : algorithm<segmented_heap_check_block<SegIter>,
            std::pair<std::size_t, bool>>
    {
        using traits = hpx::traits::segmented_iterator_traits<SegIter>;
        using local_iterator = typename traits::local_iterator;
        using raw_iterator =
            typename hpx::traits::segmented_local_iterator_traits<
                local_iterator>::local_raw_iterator;
        using value_type = typename std::iterator_traits<SegIter>::value_type;
        using parent_ranges = std::vector<partition_range<local_iterator>>;
        using result_type = std::pair<std::size_t, bool>;

        segmented_heap_check_block()
          : algorithm<segmented_heap_check_block, result_type>(
                "segmented_heap_check_block")
        {
        }

        template <typename ExPolicy, typename Comp, typename Proj>
        static result_type sequential(ExPolicy policy, raw_iterator child,
            raw_iterator child_last, parent_ranges parents,
            std::size_t parent_first, std::size_t child_first,
            std::size_t length, Comp comp, Proj proj)
        {
            return check(HPX_MOVE(policy), std::true_type{}, child, child_last,
                HPX_MOVE(parents), parent_first, child_first, length,
                HPX_MOVE(comp), HPX_MOVE(proj));
        }

        template <typename ExPolicy, typename Comp, typename Proj>
        static result_type parallel(ExPolicy policy, raw_iterator child,
            raw_iterator child_last, parent_ranges parents,
            std::size_t parent_first, std::size_t child_first,
            std::size_t length, Comp comp, Proj proj)
        {
            return check(HPX_MOVE(policy), std::false_type{}, child, child_last,
                HPX_MOVE(parents), parent_first, child_first, length,
                HPX_MOVE(comp), HPX_MOVE(proj));
        }

    private:
        template <typename ExPolicy, typename IsSeq, typename Comp,
            typename Proj>
        static result_type check(ExPolicy policy, IsSeq, raw_iterator child,
            raw_iterator child_last, parent_ranges parent_ranges,
            std::size_t parent_first, std::size_t child_first,
            std::size_t length, Comp comp, Proj proj)
        {
            auto parents =
                range_collector<ExPolicy, IsSeq>::template collect_range<
                    value_type>(HPX_MOVE(parent_ranges));
            auto const count =
                static_cast<std::size_t>(std::distance(child, child_last));
            HPX_ASSERT(parents.size() ==
                (child_first + count - 2) / 2 + 1 - parent_first);

            hpx::util::counting_iterator<std::size_t> const begin(child_first);
            auto const end = begin + static_cast<std::ptrdiff_t>(count);
            try
            {
                auto const failed = hpx::find_if(policy, begin, end,
                    [=, &parents](std::size_t index) mutable {
                        auto const parent = (index - 1) / 2 - parent_first;
                        return HPX_INVOKE(comp,
                            HPX_INVOKE(proj, parents[parent]),
                            HPX_INVOKE(proj, child[index - child_first]));
                    });
                return {failed == end ? length : *failed, false};
            }
            catch (std::bad_alloc const&)
            {
                // A remote action cannot preserve std::bad_alloc itself.
                // Report it so the calling locality can give it priority
                // over ordinary comparator exceptions.
                return {length, true};
            }
        }
    };

    template <typename ExPolicy, typename SegIter, typename Comp, typename Proj>
    SegIter segmented_heap_until(ExPolicy const& policy, SegIter first,
        SegIter last, Comp& comp, Proj& proj)
    {
        using value_type = typename std::iterator_traits<SegIter>::value_type;
        constexpr std::size_t block_size = (std::min) (std::size_t{16384},
            max_capture_batch_elements<value_type, value_type>());
        constexpr std::size_t max_pending = 4;

        try
        {
            auto const length = static_cast<std::size_t>(last - first);
            if (length < 2)
                return last;

            auto ranges = make_partition_ranges(first + 1, last);
            std::size_t child_first = 1;
            using block_result =
                typename segmented_heap_check_block<SegIter>::result_type;
            std::vector<hpx::future<block_result>> pending;
            pending.reserve(max_pending);

            auto collect = [&]() -> std::size_t {
                wait_for_started(pending);
                std::list<std::exception_ptr> errors;
                std::size_t failed = length;
                bool allocation_failure = false;
                for (auto& operation : pending)
                {
                    if (operation.has_exception())
                    {
                        hpx::parallel::util::detail::handle_remote_exceptions<
                            ExPolicy>::call(operation.get_exception_ptr(),
                            errors);
                    }
                    else
                    {
                        auto const result = operation.get();
                        failed = (std::min) (failed, result.first);
                        allocation_failure |= result.second;
                    }
                }
                pending.clear();
                if (allocation_failure)
                    throw std::bad_alloc{};
                if (!errors.empty())
                    throw hpx::exception_list(HPX_MOVE(errors));
                return failed;
            };

            for (auto const& range : ranges)
            {
                auto child = range.first;
                auto const range_last = range.last;
                while (child != range_last)
                {
                    std::size_t failed = length;
                    hpx::detail::try_catch_exception_ptr(
                        [&] {
                            auto const count = (std::min) (block_size,
                                static_cast<std::size_t>(
                                    std::distance(child, range_last)));
                            auto const child_last = std::next(
                                child, static_cast<std::ptrdiff_t>(count));
                            auto const parent_first = (child_first - 1) / 2;
                            auto const parent_last =
                                (child_first + count - 2) / 2 + 1;
                            auto parent_ranges = make_partition_ranges(first +
                                    static_cast<std::ptrdiff_t>(parent_first),
                                first +
                                    static_cast<std::ptrdiff_t>(parent_last));

                            if constexpr (hpx::is_sequenced_execution_policy_v<
                                              ExPolicy>)
                            {
                                auto const result = dispatch(range.partition_id,
                                    segmented_heap_check_block<SegIter>{},
                                    policy, std::true_type{}, child, child_last,
                                    HPX_MOVE(parent_ranges), parent_first,
                                    child_first, length, comp, proj);
                                if (result.second)
                                    throw std::bad_alloc{};
                                failed = result.first;
                            }
                            else
                            {
                                pending.push_back(
                                    dispatch_async(range.partition_id,
                                        segmented_heap_check_block<SegIter>{},
                                        policy, std::false_type{}, child,
                                        child_last, HPX_MOVE(parent_ranges),
                                        parent_first, child_first, length, comp,
                                        proj));
                                if (pending.size() == max_pending)
                                    failed = collect();
                            }
                            child = child_last;
                            child_first += count;
                        },
                        [&](std::exception_ptr ep) {
                            wait_for_started(pending);
                            std::rethrow_exception(HPX_MOVE(ep));
                        });
                    if (failed != length)
                        return first + static_cast<std::ptrdiff_t>(failed);
                }
            }
            if (!pending.empty())
            {
                auto const failed = collect();
                if (failed != length)
                    return first + static_cast<std::ptrdiff_t>(failed);
            }
            return last;
        }
        catch (...)
        {
            return hpx::parallel::detail::handle_exception<ExPolicy,
                SegIter>::call();
        }
    }

    template <typename ExPolicy, typename SegIter, typename Comp, typename Proj>
    auto segmented_heap_until_result(
        ExPolicy&& policy, SegIter first, SegIter last, Comp comp, Proj proj)
    {
        if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
        {
            try
            {
                auto executor = policy.executor();
                return hpx::async(executor,
                    [policy = HPX_FORWARD(ExPolicy, policy), first, last,
                        comp = HPX_MOVE(comp),
                        proj = HPX_MOVE(proj)]() mutable {
                        return segmented_heap_until(
                            policy(hpx::execution::non_task), first, last, comp,
                            proj);
                    });
            }
            catch (...)
            {
                return hpx::parallel::detail::handle_exception<ExPolicy,
                    SegIter>::call();
            }
        }
        else
        {
            return segmented_heap_until(policy, first, last, comp, proj);
        }
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {

    /// Return the first element that violates the heap property across
    /// partitions. Parent values are fetched in bounded batches while child
    /// values are compared on their owning locality.
    HPX_CXX_EXPORT template <typename SegIter,
        typename Comp = hpx::parallel::detail::less>
        requires(hpx::segmented_iterator<SegIter> &&
            std::random_access_iterator<SegIter>)
    SegIter hpx_invoke(
        hpx::is_heap_until_t, SegIter first, SegIter last, Comp comp = Comp())
    {
        return hpx::parallel::detail::segmented_heap_until_result(
            hpx::execution::seq, first, last, HPX_MOVE(comp), hpx::identity_v);
    }

    /// Return the first heap violation using the given execution policy.
    HPX_CXX_EXPORT template <typename ExPolicy, typename SegIter,
        typename Comp = hpx::parallel::detail::less>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            hpx::segmented_iterator<SegIter> &&
            std::random_access_iterator<SegIter>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, SegIter>
    hpx_invoke(hpx::is_heap_until_t, ExPolicy&& policy, SegIter first,
        SegIter last, Comp comp = Comp())
    {
        return hpx::parallel::detail::segmented_heap_until_result(
            HPX_FORWARD(ExPolicy, policy), first, last, HPX_MOVE(comp),
            hpx::identity_v);
    }

    /// Return the first heap violation using a projection.
    HPX_CXX_EXPORT template <typename SegIter,
        typename Comp = hpx::parallel::detail::less,
        typename Proj = hpx::identity>
        requires(hpx::segmented_iterator<SegIter> &&
            std::random_access_iterator<SegIter>)
    SegIter hpx_invoke(hpx::ranges::is_heap_until_t, SegIter first,
        SegIter last, Comp comp = Comp(), Proj proj = Proj())
    {
        return hpx::parallel::detail::segmented_heap_until_result(
            hpx::execution::seq, first, last, HPX_MOVE(comp), HPX_MOVE(proj));
    }

    /// Return the first projected heap violation using an execution policy.
    HPX_CXX_EXPORT template <typename ExPolicy, typename SegIter,
        typename Comp = hpx::parallel::detail::less,
        typename Proj = hpx::identity>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            hpx::segmented_iterator<SegIter> &&
            std::random_access_iterator<SegIter>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, SegIter>
    hpx_invoke(hpx::ranges::is_heap_until_t, ExPolicy&& policy, SegIter first,
        SegIter last, Comp comp = Comp(), Proj proj = Proj())
    {
        return hpx::parallel::detail::segmented_heap_until_result(
            HPX_FORWARD(ExPolicy, policy), first, last, HPX_MOVE(comp),
            HPX_MOVE(proj));
    }
}    // namespace hpx::segmented
