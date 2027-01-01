//  Copyright (c) 2017 Ajai V George
//  Copyright (c) 2024-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/runtime_distributed.hpp>

#include <hpx/parallel/segmented_algorithms/detail/capture_dispatch.hpp>
#include <hpx/parallel/segmented_algorithms/detail/dispatch.hpp>
#include <hpx/parallel/segmented_algorithms/detail/segmented_policy.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <exception>
#include <iterator>
#include <list>
#include <numeric>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // segmented_find
    template <typename Algo, typename ExPolicy, typename FwdIter, typename U>
    util::detail::algorithm_result_t<ExPolicy, FwdIter> segmented_find(
        Algo&& algo, ExPolicy&& policy, FwdIter first, FwdIter last,
        U&& f_or_val, std::true_type)
    {
        typedef hpx::traits::segmented_iterator_traits<FwdIter> traits;
        typedef typename traits::segment_iterator segment_iterator;
        typedef typename traits::local_iterator local_iterator_type;
        typedef util::detail::algorithm_result<ExPolicy, FwdIter> result;

        segment_iterator sit = traits::segment(first);
        segment_iterator send = traits::segment(last);
        FwdIter output = last;
        if (sit == send)
        {
            // all elements are on the same partition
            local_iterator_type beg = traits::local(first);
            local_iterator_type end = traits::local(last);
            if (beg != end)
            {
                local_iterator_type out = dispatch(traits::get_id(sit), algo,
                    policy, std::true_type(), beg, end, f_or_val);
                output = traits::compose(send, out);
            }
        }
        else
        {
            // handle the remaining part of the first partition
            local_iterator_type beg = traits::local(first);
            local_iterator_type end = traits::end(sit);
            local_iterator_type out = traits::local(last);
            bool found = false;
            if (beg != end)
            {
                out = dispatch(traits::get_id(sit), algo, policy,
                    std::true_type(), beg, end, f_or_val);
                if (out != end)
                    found = true;
            }
            if (!found)
            {
                // handle all of the full partitions
                for (++sit; sit != send; ++sit)
                {
                    beg = traits::begin(sit);
                    end = traits::end(sit);
                    out = traits::begin(send);
                    if (beg != end)
                    {
                        out = dispatch(traits::get_id(sit), algo, policy,
                            std::true_type(), beg, end, f_or_val);
                        if (out != end)
                        {
                            found = true;
                            break;
                        }
                    }
                }
            }
            if (!found)
            {
                // handle the beginning of the last partition
                beg = traits::begin(sit);
                end = traits::local(last);
                if (beg != end)
                {
                    out = dispatch(traits::get_id(sit), algo, policy,
                        std::true_type(), beg, end, f_or_val);
                    if (out != end)
                        found = true;
                }
            }
            if (found)
                output = traits::compose(sit, out);
        }
        return result::get(HPX_MOVE(output));
    }

    template <typename Algo, typename ExPolicy, typename FwdIter, typename U>
    util::detail::algorithm_result_t<ExPolicy, FwdIter> segmented_find(
        Algo&& algo, ExPolicy&& policy, FwdIter first, FwdIter last,
        U&& f_or_val, std::false_type)
    {
        typedef hpx::traits::segmented_iterator_traits<FwdIter> traits;
        typedef typename traits::segment_iterator segment_iterator;
        typedef typename traits::local_iterator local_iterator_type;
        typedef util::detail::algorithm_result<ExPolicy, FwdIter> result;

        typedef std::integral_constant<bool, !std::forward_iterator<FwdIter>>
            forced_seq;

        segment_iterator sit = traits::segment(first);
        segment_iterator send = traits::segment(last);

        std::vector<future<FwdIter>> segments;
        segments.reserve(std::distance(sit, send));

        if (sit == send)
        {
            // all elements are on the same partition
            local_iterator_type beg = traits::local(first);
            local_iterator_type end = traits::local(last);
            if (beg != end)
            {
                segments.push_back(hpx::make_future<FwdIter>(
                    dispatch_async(traits::get_id(sit), algo, policy,
                        forced_seq(), beg, end, f_or_val),
                    [send, end, last](
                        local_iterator_type const& out) -> FwdIter {
                        if (out != end)
                            return traits::compose(send, out);
                        else
                            return last;
                    }));
            }
        }
        else
        {
            // handle the remaining part of the first partition
            local_iterator_type beg = traits::local(first);
            local_iterator_type end = traits::end(sit);
            if (beg != end)
            {
                segments.push_back(hpx::make_future<FwdIter>(
                    dispatch_async(traits::get_id(sit), algo, policy,
                        forced_seq(), beg, end, f_or_val),
                    [sit, end, last](
                        local_iterator_type const& out) -> FwdIter {
                        if (out != end)
                            return traits::compose(sit, out);
                        else
                            return last;
                    }));
            }

            // handle all of the full partitions
            for (++sit; sit != send; ++sit)
            {
                beg = traits::begin(sit);
                end = traits::end(sit);
                if (beg != end)
                {
                    segments.push_back(hpx::make_future<FwdIter>(
                        dispatch_async(traits::get_id(sit), algo, policy,
                            forced_seq(), beg, end, f_or_val),
                        [sit, end, last](
                            local_iterator_type const& out) -> FwdIter {
                            if (out != end)
                                return traits::compose(sit, out);
                            else
                                return last;
                        }));
                }
            }

            // handle the beginning of the last partition
            beg = traits::begin(sit);
            end = traits::local(last);
            if (beg != end)
            {
                segments.push_back(hpx::make_future<FwdIter>(
                    dispatch_async(traits::get_id(sit), algo, policy,
                        forced_seq(), beg, end, f_or_val),
                    [sit, end, last](
                        local_iterator_type const& out) -> FwdIter {
                        if (out != end)
                            return traits::compose(sit, out);
                        else
                            return last;
                    }));
            }
        }
        return result::get(dataflow(
            [=](std::vector<hpx::future<FwdIter>>&& r) -> FwdIter {
                // handle any remote exceptions, will throw on error
                std::list<std::exception_ptr> errors;
                parallel::util::detail::handle_remote_exceptions<
                    ExPolicy>::call(r, errors);

                std::vector<FwdIter> res = hpx::unwrap(HPX_MOVE(r));
                auto it = res.begin();
                while (it != res.end())
                {
                    if (*it != last)
                        return *it;
                    it++;
                }
                return res.back();
            },
            HPX_MOVE(segments)));
    }

    // Compare on the haystack owner. A match shortens the prefix that the
    // remaining needle partitions must search. Each haystack partition
    // currently fetches its own batches of remote needles. Sharing them
    // across partitions on one owner needs a per-invocation cache that also
    // bounds the total retained needle data.
    template <typename LocalIter>
    struct find_first_of_part
      : algorithm<find_first_of_part<LocalIter>, LocalIter>
    {
        constexpr find_first_of_part() noexcept
          : algorithm<find_first_of_part, LocalIter>("find_first_of_part")
        {
        }

        template <typename Policy, typename Iter, typename Needles>
        static Iter sequential(
            Policy policy, Iter first, Iter last, Needles const& needles)
        {
            auto const& [ranges, pred] = needles;
            auto const here = hpx::find_here();
            for (auto const& range : ranges)
            {
                using needle_iterator = std::decay_t<decltype(range.first)>;
                using traits = hpx::traits::segmented_local_iterator_traits<
                    needle_iterator>;
                using value_type = std::iter_value_t<needle_iterator>;
                if (get_partition_locality(range.partition_id) == here)
                {
                    last = hpx::find_first_of(policy, first, last,
                        traits::local(range.first), traits::local(range.last),
                        pred);
                }
                else
                {
                    using difference = std::iter_difference_t<needle_iterator>;
                    constexpr auto limit = static_cast<difference>(
                        max_capture_batch_elements<value_type, value_type>());
                    for (auto begin = range.first;
                        begin != range.last && first != last;)
                    {
                        auto end = std::next(begin,
                            (std::min) (std::distance(begin, range.last),
                                limit));
                        auto captured = get_capture_result<Policy>(
                            capture_async<value_type, needle_iterator>(
                                range.partition_id,
                                {{0, {range.partition_id, begin, end}}}));
                        using reference = std::iter_reference_t<
                            typename traits::local_raw_iterator>;
                        using values_type = decltype(captured.values);
                        std::conditional_t<
                            std::is_const_v<std::remove_reference_t<reference>>,
                            values_type const, values_type>& values =
                            captured.values;
                        last = hpx::find_first_of(policy, first, last,
                            values.begin(), values.end(), pred);
                        begin = end;
                    }
                }
                if (last == first)
                    break;
            }
            return last;
        }

        template <typename Policy, typename Iter, typename Needles>
        static Iter parallel(
            Policy policy, Iter first, Iter last, Needles const& needles)
        {
            return sequential(HPX_MOVE(policy), first, last, needles);
        }
    };
}    // namespace hpx::parallel::detail

// The segmented iterators we support all live in namespace hpx::segmented
namespace hpx::segmented {

    HPX_CXX_EXPORT template <
        parallel::detail::segmented_execution_policy Policy,
        hpx::segmented_iterator Iter, hpx::segmented_iterator Needle,
        typename Pred = hpx::parallel::detail::equal_to>
    auto hpx_invoke(hpx::find_first_of_t, Policy input_policy, Iter first,
        Iter last, Needle s_first, Needle s_last, Pred pred = {})
    {
        auto policy = parallel::detail::normalize_segmented_policy(
            HPX_MOVE(input_policy));
        using policy_type = decltype(policy);
        using result =
            parallel::util::detail::algorithm_result<policy_type, Iter>;
        if (first == last || s_first == s_last)
            return result::get(HPX_MOVE(last));

        auto run = [=, pred = HPX_MOVE(pred)]() mutable {
            using local_iterator =
                typename hpx::traits::segmented_iterator_traits<
                    Iter>::local_iterator;
            return parallel::detail::segmented_find(
                parallel::detail::find_first_of_part<local_iterator>{},
                hpx::execution::experimental::to_non_task(policy), first, last,
                std::make_pair(
                    parallel::detail::make_partition_ranges(s_first, s_last),
                    HPX_MOVE(pred)),
                hpx::is_sequenced_execution_policy<policy_type>{});
        };

        if constexpr (hpx::is_async_execution_policy_v<policy_type>)
            return result::get(hpx::parallel::execution::async_execute(
                policy.executor(), HPX_MOVE(run)));
        else
            return result::get(run());
    }

    HPX_CXX_EXPORT template <hpx::segmented_iterator Iter,
        hpx::segmented_iterator Needle,
        typename Pred = hpx::parallel::detail::equal_to>
    Iter hpx_invoke(hpx::find_first_of_t tag, Iter first, Iter last,
        Needle s_first, Needle s_last, Pred pred = {})
    {
        return hpx_invoke(tag, hpx::execution::seq, first, last, s_first,
            s_last, HPX_MOVE(pred));
    }

    HPX_CXX_EXPORT template <typename SegIter, typename T>
        requires(hpx::traits::is_iterator_v<SegIter> &&
            hpx::traits::is_segmented_iterator_v<SegIter>)
    SegIter hpx_invoke(hpx::find_t, SegIter first, SegIter last, T const& val)
    {
        static_assert(
            std::input_iterator<SegIter>, "Requires at least input iterator.");

        if (first == last)
        {
            return first;
        }

        using iterator_traits = hpx::traits::segmented_iterator_traits<SegIter>;

        return hpx::parallel::detail::segmented_find(
            hpx::parallel::detail::find<
                typename iterator_traits::local_iterator>(),
            hpx::execution::seq, first, last, val, std::true_type{});
    }

    HPX_CXX_EXPORT template <typename ExPolicy, typename SegIter, typename T>
        requires(
            hpx::execution_policy<ExPolicy> && hpx::segmented_iterator<SegIter>)
    parallel::util::detail::algorithm_result_t<ExPolicy, SegIter> hpx_invoke(
        hpx::find_t, ExPolicy&& policy, SegIter first, SegIter last, T val)
    {
        static_assert(std::forward_iterator<SegIter>,
            "Requires at least forward iterator.");

        using is_seq = hpx::is_sequenced_execution_policy<ExPolicy>;

        if (first == last)
        {
            return parallel::util::detail::algorithm_result<ExPolicy,
                SegIter>::get(HPX_FORWARD(SegIter, first));
        }

        typedef hpx::traits::segmented_iterator_traits<SegIter> iterator_traits;

        return hpx::parallel::detail::segmented_find(
            hpx::parallel::detail::find<
                typename iterator_traits::local_iterator>(),
            HPX_FORWARD(ExPolicy, policy), first, last, val, is_seq());
    }

    HPX_CXX_EXPORT template <typename FwdIter, typename F>
        requires(hpx::traits::is_iterator_v<FwdIter> &&
            hpx::traits::is_segmented_iterator_v<FwdIter>)
    FwdIter hpx_invoke(hpx::find_if_t, FwdIter first, FwdIter last, F&& f)
    {
        static_assert(
            std::input_iterator<FwdIter>, "Requires at least input iterator.");

        if (first == last)
        {
            return first;
        }

        using iterator_traits = hpx::traits::segmented_iterator_traits<FwdIter>;

        return hpx::parallel::detail::segmented_find(
            hpx::parallel::detail::find_if<
                typename iterator_traits::local_iterator>(),
            hpx::execution::seq, first, last, HPX_FORWARD(F, f),
            std::true_type{});
    }

    HPX_CXX_EXPORT template <typename ExPolicy, typename FwdIter, typename F>
        requires(
            hpx::execution_policy<ExPolicy> && hpx::segmented_iterator<FwdIter>)
    parallel::util::detail::algorithm_result_t<ExPolicy, FwdIter> hpx_invoke(
        hpx::find_if_t, ExPolicy&& policy, FwdIter first, FwdIter last, F&& f)
    {
        static_assert(std::forward_iterator<FwdIter>,
            "Requires at least forward iterator.");

        using is_seq = hpx::is_sequenced_execution_policy<ExPolicy>;

        if (first == last)
        {
            return parallel::util::detail::algorithm_result<ExPolicy,
                FwdIter>::get(HPX_FORWARD(FwdIter, first));
        }

        using iterator_traits = hpx::traits::segmented_iterator_traits<FwdIter>;

        return hpx::parallel::detail::segmented_find(
            hpx::parallel::detail::find_if<
                typename iterator_traits::local_iterator>(),
            HPX_FORWARD(ExPolicy, policy), first, last, HPX_FORWARD(F, f),
            is_seq());
    }

    HPX_CXX_EXPORT template <typename FwdIter, typename F>
        requires(hpx::traits::is_iterator_v<FwdIter> &&
            hpx::traits::is_segmented_iterator_v<FwdIter>)
    FwdIter hpx_invoke(hpx::find_if_not_t, FwdIter first, FwdIter last, F&& f)
    {
        static_assert(
            std::input_iterator<FwdIter>, "Requires at least input iterator.");

        if (first == last)
        {
            return first;
        }

        using iterator_traits = hpx::traits::segmented_iterator_traits<FwdIter>;

        return hpx::parallel::detail::segmented_find(
            hpx::parallel::detail::find_if_not<
                typename iterator_traits::local_iterator>(),
            hpx::execution::seq, first, last, HPX_FORWARD(F, f),
            std::true_type{});
    }

    HPX_CXX_EXPORT template <typename ExPolicy, typename FwdIter, typename F>
        requires(
            hpx::execution_policy<ExPolicy> && hpx::segmented_iterator<FwdIter>)
    parallel::util::detail::algorithm_result_t<ExPolicy, FwdIter> hpx_invoke(
        hpx::find_if_not_t, ExPolicy&& policy, FwdIter first, FwdIter last,
        F&& f)
    {
        static_assert(std::forward_iterator<FwdIter>,
            "Requires at least forward iterator.");

        using is_seq = hpx::is_sequenced_execution_policy<ExPolicy>;

        if (first == last)
        {
            return parallel::util::detail::algorithm_result<ExPolicy,
                FwdIter>::get(HPX_FORWARD(FwdIter, first));
        }

        using iterator_traits = hpx::traits::segmented_iterator_traits<FwdIter>;

        return hpx::parallel::detail::segmented_find(
            hpx::parallel::detail::find_if_not<
                typename iterator_traits::local_iterator>(),
            HPX_FORWARD(ExPolicy, policy), first, last, HPX_FORWARD(F, f),
            is_seq());
    }
}    // namespace hpx::segmented
