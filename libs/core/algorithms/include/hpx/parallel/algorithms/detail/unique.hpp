//  Copyright (c) 2026 Mohammad Izaan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/algorithms/traits/projected.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/loop.hpp>
#include <hpx/parallel/util/result_types.hpp>

#include <cstddef>
#include <iterator>
#include <optional>
#include <type_traits>
#include <utility>

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////
    // Emit each run's first element only after its last comparison. Even
    // a value projection (e.g. string_view) may refer to that element.
    template <typename Iter, typename Sent, typename Pred, typename Proj,
        typename Emit>
    constexpr void for_each_unique(
        Iter& first, Sent last, Pred& pred, Proj& proj, Emit emit)
    {
        if (first == last)
            return;

        Iter base = first;
        if (++first != last)
        {
            using reference = std::iter_reference_t<Iter>;
            using key_type = std::invoke_result_t<Proj&, reference>;
            if constexpr (!std::is_reference_v<key_type> &&
                std::is_move_constructible_v<key_type> &&
                std::is_lvalue_reference_v<reference>)
            {
                std::optional<key_type> key(HPX_INVOKE(proj, *base));
                do
                {
                    auto current = HPX_INVOKE(proj, *first);
                    if (!HPX_INVOKE(pred, *key, current))
                    {
                        // Assignment could write through a tuple of references.
                        key.emplace(HPX_MOVE(current));
                        emit(base);
                        base = first;
                    }
                } while (++first != last);
            }
            else
            {
                do
                {
                    if (!HPX_INVOKE(pred, HPX_INVOKE(proj, *base),
                            HPX_INVOKE(proj, *first)))
                    {
                        emit(base);
                        base = first;
                    }
                } while (++first != last);
            }
        }
        emit(base);
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_unique_t final
      : hpx::detail::tag_dispatch<sequential_unique_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename FwdIter, typename Sent, typename Pred, typename Proj>
        static constexpr FwdIter invoke_default(
            FwdIter first, Sent last, Pred&& pred, Proj&& proj)
        {
            FwdIter result = first;
            for_each_unique(first, last, pred, proj, [&](FwdIter& base) {
                if (result != base)
                    *result = std::ranges::iter_move(base);
                ++result;
            });
            return result;
        }

        template <typename ZipIter, typename Pred, typename Proj>
        static constexpr void invoke_default(
            ZipIter part_begin, std::size_t part_size, Pred&& pred, Proj&& proj)
        {
            using FwdIter = typename hpx::tuple_element<0,
                typename ZipIter::iterator_tuple_type>::type;

            FwdIter base = hpx::get<0>(part_begin.get_iterator_tuple());

            // Note: replacing the invoke() with HPX_INVOKE()
            // below makes gcc generate errors

            // MSVC complains if pred or proj is captured by ref below
#if defined(HPX_HAVE_DATAPAR)
            using policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
#else
            using policy_type = std::decay_t<ExPolicy>;
#endif
            util::const_loop_n<policy_type>(++part_begin, part_size,
                [base, pred = HPX_FORWARD(Pred, pred),
                    proj = HPX_FORWARD(Proj, proj)](
                    ZipIter it) mutable -> void {
                    bool r = hpx::invoke(pred, hpx::invoke(proj, *base),
                        hpx::invoke(proj, hpx::get<0>(*it)));

                    hpx::get<1>(*it) = r;
                    if (!r)
                    {
                        base = hpx::get<0>(it.get_iterator_tuple());
                    }
                });
        }
    };

    HPX_CXX_CORE_EXPORT template <
        typename ExPolicy = hpx::execution::sequenced_policy, typename FwdIter,
        typename Sent, typename Pred, typename Proj>
    HPX_HOST_DEVICE HPX_FORCEINLINE FwdIter sequential_unique(
        FwdIter first, Sent last, Pred&& pred, Proj&& proj)
    {
        return sequential_unique_t<ExPolicy>{}(
            first, last, HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
    }

    HPX_CXX_CORE_EXPORT template <
        typename ExPolicy = hpx::execution::sequenced_policy, typename ZipIter,
        typename Pred, typename Proj>
    HPX_HOST_DEVICE HPX_FORCEINLINE void sequential_unique(
        ZipIter part_begin, std::size_t part_size, Pred&& pred, Proj&& proj)
    {
        return sequential_unique_t<ExPolicy>{}(part_begin, part_size,
            HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
    }

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_unique_copy_t final
      : hpx::detail::tag_dispatch<sequential_unique_copy_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIter, typename Sent, typename OutIter,
            typename Pred, typename Proj>
        static constexpr util::in_out_result<InIter, OutIter> invoke_default(
            InIter first, Sent last, OutIter dest, Pred&& pred, Proj&& proj,
            std::true_type)
        {
            for_each_unique(first, last, pred, proj,
                [&](InIter& base) { *dest++ = *base; });
            return util::in_out_result<InIter, OutIter>{
                HPX_MOVE(first), HPX_MOVE(dest)};
        }

        template <typename InIter, typename Sent, typename OutIter,
            typename Pred, typename Proj>
        static constexpr util::in_out_result<InIter, OutIter> invoke_default(
            InIter first, Sent last, OutIter dest, Pred&& pred, Proj&& proj,
            std::false_type)
        {
            if (first == last)
            {
                return util::in_out_result<InIter, OutIter>{
                    HPX_MOVE(first), HPX_MOVE(dest)};
            }

            using element_type =
                typename std::iterator_traits<InIter>::value_type;
            // Incrementing a single-pass iterator may invalidate even a
            // projected view. Keep the element and compare before advancing.
            element_type base_val = *first;
            *dest++ = base_val;
            while (++first != last)
            {
                if (!HPX_INVOKE(pred, HPX_INVOKE(proj, base_val),
                        HPX_INVOKE(proj, *first)))
                {
                    base_val = *first;
                    *dest++ = base_val;
                }
            }
            return util::in_out_result<InIter, OutIter>{
                HPX_MOVE(first), HPX_MOVE(dest)};
        }

        template <typename ZipIter, typename Pred, typename Proj>
        static constexpr std::size_t invoke_default(
            ZipIter part_begin, std::size_t part_size, Pred&& pred, Proj&& proj)
        {
            using InIter = typename hpx::tuple_element<0,
                typename ZipIter::iterator_tuple_type>::type;

            InIter base = hpx::get<0>(part_begin.get_iterator_tuple());
            std::size_t curr = 0;

            // Note: replacing the invoke() with HPX_INVOKE()
            // below makes gcc generate errors

            // MSVC complains if pred or proj is captured by ref below
#if defined(HPX_HAVE_DATAPAR)
            using policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
#else
            using policy_type = std::decay_t<ExPolicy>;
#endif
            util::const_loop_n<policy_type>(++part_begin, part_size,
                [base, &curr, pred = HPX_FORWARD(Pred, pred),
                    proj = HPX_FORWARD(Proj, proj)](
                    ZipIter it) mutable -> void {
                    bool r = hpx::invoke(pred, hpx::invoke(proj, *base),
                        hpx::invoke(proj, hpx::get<0>(*it)));

                    hpx::get<1>(*it) = r;
                    if (!r)
                    {
                        base = hpx::get<0>(it.get_iterator_tuple());
                        ++curr;
                    }
                });

            return curr;
        }
    };

    HPX_CXX_CORE_EXPORT template <
        typename ExPolicy = hpx::execution::sequenced_policy, typename InIter,
        typename Sent, typename OutIter, typename Pred, typename Proj,
        typename IsForwardIter>
    HPX_HOST_DEVICE HPX_FORCEINLINE util::in_out_result<InIter, OutIter>
    sequential_unique_copy(InIter first, Sent last, OutIter dest, Pred&& pred,
        Proj&& proj, IsForwardIter is_fwd)
    {
        return sequential_unique_copy_t<ExPolicy>{}(first, last, dest,
            HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj), is_fwd);
    }

    HPX_CXX_CORE_EXPORT template <
        typename ExPolicy = hpx::execution::sequenced_policy, typename ZipIter,
        typename Pred, typename Proj>
    HPX_HOST_DEVICE HPX_FORCEINLINE std::size_t sequential_unique_copy(
        ZipIter part_begin, std::size_t part_size, Pred&& pred, Proj&& proj)
    {
        return sequential_unique_copy_t<ExPolicy>{}(part_begin, part_size,
            HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
    }

}    // namespace hpx::parallel::detail
