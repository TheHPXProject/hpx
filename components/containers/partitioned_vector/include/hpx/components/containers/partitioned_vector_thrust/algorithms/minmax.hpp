//  Copyright (c) 2026 Ryan Thomas
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/thrust.hpp>

#include <thrust/iterator/reverse_iterator.h>

#include <iterator>
#include <type_traits>
#include <utility>

namespace hpx::thrust::detail {

    template <typename Tag, typename LocalIter>
    using hpx_minmax_algorithm =
        std::conditional_t<std::is_same_v<Tag, hpx::min_element_t>,
            hpx::parallel::detail::min_element<LocalIter>,
            std::conditional_t<std::is_same_v<Tag, hpx::max_element_t>,
                hpx::parallel::detail::max_element<LocalIter>,
                hpx::parallel::detail::minmax_element<LocalIter>>>;

    template <typename Tag, typename LocalIter>
    using thrust_minmax_result =
        std::conditional_t<std::is_same_v<Tag, hpx::minmax_element_t>,
            hpx::parallel::util::min_max_result<LocalIter>, LocalIter>;

    template <typename Tag, typename LocalIter, typename Policy>
    struct thrust_segment_minmax_object
      : hpx::parallel::detail::algorithm<
            thrust_segment_minmax_object<Tag, LocalIter, Policy>,
            thrust_minmax_result<Tag, LocalIter>>
    {
        constexpr thrust_segment_minmax_object()
          : hpx::parallel::detail::algorithm<thrust_segment_minmax_object,
                thrust_minmax_result<Tag, LocalIter>>("thrust_segment_minmax")
        {
        }

        template <typename ExPolicy, typename Iter, typename F, typename Proj>
        static auto parallel(ExPolicy&&, Iter first, Iter last, F&& f, Proj&&)
        {
            static_assert(std::is_same_v<std::decay_t<Proj>, hpx::identity>);

            auto const begin = first.base();
            if constexpr (std::is_same_v<Tag, hpx::minmax_element_t>)
            {
                auto const min = algorithm_map<hpx::min_element_t>::invoke(
                    Policy{}, begin, last.base(), f);
                auto const rmax = algorithm_map<hpx::max_element_t>::invoke(
                    Policy{}, ::thrust::make_reverse_iterator(last.base()),
                    ::thrust::make_reverse_iterator(begin), f);
                return hpx::parallel::util::min_max_result<Iter>{
                    first + (min - begin), first + ((rmax.base() - 1) - begin)};
            }
            else
            {
                auto const found = algorithm_map<Tag>::invoke(
                    Policy{}, begin, last.base(), HPX_FORWARD(F, f));
                return first + (found - begin);
            }
        }

        template <typename... MoreArgs>
        static decltype(auto) sequential_minmax_element_ind(
            MoreArgs&&... more_args)
        {
            return hpx_minmax_algorithm<Tag,
                LocalIter>::sequential_minmax_element_ind(HPX_FORWARD(MoreArgs,
                more_args)...);
        }
    };

    template <typename Tag, typename Policy, typename SegIter, typename F>
    auto thrust_segmented_minmax(SegIter first, SegIter last, F&& f)
    {
        using iterator_traits = hpx::traits::segmented_iterator_traits<SegIter>;
        using local_iterator = typename iterator_traits::local_iterator;

        using algo = thrust_segment_minmax_object<Tag, local_iterator, Policy>;
        if constexpr (std::is_same_v<Tag, hpx::minmax_element_t>)
        {
            return hpx::parallel::detail::segmented_minmax(algo(),
                hpx::execution::par, first, last, HPX_FORWARD(F, f),
                hpx::identity_v, std::false_type{});
        }
        else
        {
            return hpx::parallel::detail::segmented_minormax(algo(),
                hpx::execution::par, first, last, HPX_FORWARD(F, f),
                hpx::identity_v, std::false_type{});
        }
    }
}    // namespace hpx::thrust::detail

namespace hpx::thrust {

    template <typename Policy, typename SegIter,
        typename F = hpx::parallel::detail::less>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    SegIter hpx_invoke(
        hpx::min_element_t, Policy&&, SegIter first, SegIter last, F&& f = F())
    {
        if (first == last || std::next(first) == last)
        {
            return first;
        }

        return detail::thrust_segmented_minmax<hpx::min_element_t,
            std::decay_t<Policy>>(
            HPX_MOVE(first), HPX_MOVE(last), HPX_FORWARD(F, f));
    }

    template <typename Policy, typename SegIter,
        typename F = hpx::parallel::detail::less>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    SegIter hpx_invoke(
        hpx::max_element_t, Policy&&, SegIter first, SegIter last, F&& f = F())
    {
        if (first == last || std::next(first) == last)
        {
            return first;
        }

        return detail::thrust_segmented_minmax<hpx::max_element_t,
            std::decay_t<Policy>>(
            HPX_MOVE(first), HPX_MOVE(last), HPX_FORWARD(F, f));
    }

    template <typename Policy, typename SegIter,
        typename F = hpx::parallel::detail::less>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    hpx::parallel::util::min_max_result<SegIter> hpx_invoke(
        hpx::minmax_element_t, Policy&&, SegIter first, SegIter last,
        F&& f = F())
    {
        if (first == last || std::next(first) == last)
        {
            return {first, first};
        }

        return detail::thrust_segmented_minmax<hpx::minmax_element_t,
            std::decay_t<Policy>>(
            HPX_MOVE(first), HPX_MOVE(last), HPX_FORWARD(F, f));
    }
}    // namespace hpx::thrust
