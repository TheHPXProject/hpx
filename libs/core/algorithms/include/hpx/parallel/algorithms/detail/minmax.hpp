//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/algorithms/traits/is_value_proxy.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>
#include <hpx/parallel/util/loop.hpp>
#include <hpx/parallel/util/result_types.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // The projected value of an element, as the sequential min_element,
    // max_element and minmax_element compare it. For the identity it's the
    // value type: a copy, where the reference may be a proxy that would write
    // to the element (std::vector<bool>).
    HPX_CXX_CORE_EXPORT template <typename FwdIter, typename Proj>
    using min_max_element_type = hpx::traits::proxy_value_t<
        std::conditional_t<std::is_same_v<std::decay_t<Proj>, hpx::identity> ||
                std::is_same_v<std::decay_t<Proj>, std::identity>,
            hpx::traits::iter_value_t<FwdIter>,
            std::decay_t<std::invoke_result_t<Proj,
                hpx::traits::iter_reference_t<FwdIter>>>>>;

    HPX_CXX_CORE_EXPORT template <typename FwdIter, typename Proj>
    constexpr decltype(auto) min_max_element_projected(
        FwdIter const& it, Proj& proj)
    {
        if constexpr (std::is_same_v<std::decay_t<Proj>, hpx::identity>)
        {
            return *it;
        }
        else if constexpr (!std::is_reference_v<
                               hpx::traits::iter_reference_t<FwdIter>>)
        {
            // the projection may return a reference to the temporary
            return std::decay_t<decltype(HPX_INVOKE(proj, *it))>(
                HPX_INVOKE(proj, *it));
        }
        else
        {
            return HPX_INVOKE(proj, *it);
        }
    }

    // What the loops below keep of an element for the next comparisons: its
    // projected value if that is small and trivially copyable (it stays in a
    // register), or if the projection doesn't return a reference to it. All
    // others are referred to, as copying them may be expensive or impossible.
    HPX_CXX_CORE_EXPORT template <typename T>
    struct min_max_element_ref
    {
        T* value;
    };

    HPX_CXX_CORE_EXPORT template <typename FwdIter, typename Proj>
    struct min_max_element_kept
    {
        using projected_type = decltype(min_max_element_projected(
            std::declval<FwdIter const&>(), std::declval<Proj&>()));
        using value_type = min_max_element_type<FwdIter, Proj>;

        static constexpr bool is_ref =
            std::is_lvalue_reference_v<projected_type> &&
            std::is_same_v<std::remove_cvref_t<projected_type>, value_type> &&
            !(std::is_trivially_copyable_v<value_type> &&
                std::is_copy_constructible_v<value_type> &&
                std::is_copy_assignable_v<value_type> &&
                sizeof(value_type) <= 2 * sizeof(void*));

        using type = std::conditional_t<is_ref,
            min_max_element_ref<std::remove_reference_t<projected_type>>,
            value_type>;
    };

    HPX_CXX_CORE_EXPORT template <typename FwdIter, typename Proj>
    using min_max_element_kept_t =
        typename min_max_element_kept<FwdIter, Proj>::type;

    HPX_CXX_CORE_EXPORT template <typename FwdIter, typename Proj>
    constexpr min_max_element_kept_t<FwdIter, Proj> min_max_element_keep(
        FwdIter const& it, Proj& proj)
    {
        if constexpr (min_max_element_kept<FwdIter, Proj>::is_ref)
        {
            return {std::addressof(min_max_element_projected(it, proj))};
        }
        else
        {
            return min_max_element_projected(it, proj);
        }
    }

    // The value to compare.
    HPX_CXX_CORE_EXPORT template <typename T>
    constexpr T& min_max_element_get(T& value) noexcept
    {
        return value;
    }

    HPX_CXX_CORE_EXPORT template <typename T>
    constexpr T& min_max_element_get(min_max_element_ref<T>& ref) noexcept
    {
        return *ref.value;
    }

    ///////////////////////////////////////////////////////////////////////////
    // The sequential min_element, for a whole range and for a part of a
    // partitioned call. The datapar overloads (datapar/minmax.hpp) take the
    // calls they can vectorize.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_min_element_t final
      : hpx::detail::tag_dispatch<sequential_min_element_t<ExPolicy>,
            hpx::detail::no_base>
    {
        // Whole range: the first smallest element, or last if the range is
        // empty.
        template <typename Policy, typename FwdIter, typename Sent, typename F,
            typename Proj>
        static constexpr FwdIter invoke_default(
            Policy&& policy, FwdIter first, Sent last, F&& f, Proj&& proj)
        {
            if (first == last)
                return first;

            auto smallest = first;

            min_max_element_kept_t<FwdIter, Proj> value =
                min_max_element_keep(smallest, proj);
            util::const_loop(HPX_FORWARD(Policy, policy), ++first, last,
                [&](FwdIter const& curr) -> void {
                    if (min_max_element_kept_t<FwdIter, Proj> curr_value =
                            min_max_element_keep(curr, proj);
                        HPX_INVOKE(f, min_max_element_get(curr_value),
                            min_max_element_get(value)))
                    {
                        smallest = curr;
                        value = HPX_MOVE(curr_value);
                    }
                });

            return smallest;
        }

        // A part of count elements starting at it: its first smallest
        // element.
        template <typename FwdIter, typename F, typename Proj>
        static constexpr FwdIter invoke_default(
            FwdIter it, std::size_t const count, F const& f, Proj const& proj)
        {
            if (count == 0 || count == 1)
                return it;

            auto smallest = it;

            min_max_element_kept_t<FwdIter, Proj const> value =
                min_max_element_keep(smallest, proj);
            util::const_loop_n<ExPolicy>(
                ++it, count - 1, [&](FwdIter const& curr) -> void {
                    if (min_max_element_kept_t<FwdIter, Proj const> curr_value =
                            min_max_element_keep(curr, proj);
                        HPX_INVOKE(f, min_max_element_get(curr_value),
                            min_max_element_get(value)))
                    {
                        smallest = curr;
                        value = HPX_MOVE(curr_value);
                    }
                });

            return smallest;
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // The sequential max_element, for a whole range and for a part of a
    // partitioned call. The datapar overloads (datapar/minmax.hpp) take the
    // calls they can vectorize.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_max_element_t final
      : hpx::detail::tag_dispatch<sequential_max_element_t<ExPolicy>,
            hpx::detail::no_base>
    {
        // Whole range: the first largest element, or last if the range is
        // empty.
        template <typename Policy, typename FwdIter, typename Sent, typename F,
            typename Proj>
        static constexpr FwdIter invoke_default(
            Policy&& policy, FwdIter first, Sent last, F&& f, Proj&& proj)
        {
            if (first == last)
                return first;

            auto largest = first;

            min_max_element_kept_t<FwdIter, Proj> value =
                min_max_element_keep(largest, proj);
            util::const_loop(HPX_FORWARD(Policy, policy), ++first, last,
                [&](FwdIter const& curr) -> void {
                    if (min_max_element_kept_t<FwdIter, Proj> curr_value =
                            min_max_element_keep(curr, proj);
                        HPX_INVOKE(f, min_max_element_get(value),
                            min_max_element_get(curr_value)))
                    {
                        largest = curr;
                        value = HPX_MOVE(curr_value);
                    }
                });

            return largest;
        }

        // A part of count elements starting at it: its first largest
        // element.
        template <typename FwdIter, typename F, typename Proj>
        static constexpr FwdIter invoke_default(
            FwdIter it, std::size_t const count, F const& f, Proj const& proj)
        {
            if (count == 0 || count == 1)
                return it;

            auto largest = it;

            min_max_element_kept_t<FwdIter, Proj const> value =
                min_max_element_keep(largest, proj);
            util::const_loop_n<ExPolicy>(
                ++it, count - 1, [&](FwdIter const& curr) -> void {
                    if (min_max_element_kept_t<FwdIter, Proj const> curr_value =
                            min_max_element_keep(curr, proj);
                        HPX_INVOKE(f, min_max_element_get(value),
                            min_max_element_get(curr_value)))
                    {
                        largest = curr;
                        value = HPX_MOVE(curr_value);
                    }
                });

            return largest;
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // The sequential minmax_element, for a whole range and for a part of a
    // partitioned call: the first smallest and the last largest element. The
    // elements are taken in pairs; the smaller one of a pair is compared with
    // the smallest element so far, the other one with the largest. The
    // datapar overloads (datapar/minmax.hpp) take the calls they can
    // vectorize.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_minmax_element_t final
      : hpx::detail::tag_dispatch<sequential_minmax_element_t<ExPolicy>,
            hpx::detail::no_base>
    {
    private:
        // The elements from first on, after the first two. at_end(it) tells
        // whether it is the end of the range; it is called once for each
        // position, in order.
        template <typename FwdIter, typename AtEnd, typename F, typename Proj>
        static constexpr void pairs(util::min_max_result<FwdIter>& result,
            min_max_element_kept_t<FwdIter, Proj>& min_value,
            min_max_element_kept_t<FwdIter, Proj>& max_value, FwdIter first,
            AtEnd&& at_end, F& f, Proj& proj)
        {
            using element_type = min_max_element_kept_t<FwdIter, Proj>;

            while (!at_end(first))
            {
                FwdIter curr = first;
                element_type curr_value = min_max_element_keep(curr, proj);
                if (!at_end(++first))
                {
                    element_type next_value = min_max_element_keep(first, proj);
                    if (!HPX_INVOKE(f, min_max_element_get(next_value),
                            min_max_element_get(curr_value)))
                    {
                        if (HPX_INVOKE(f, min_max_element_get(curr_value),
                                min_max_element_get(min_value)))
                        {
                            result.min = curr;
                            min_value = HPX_MOVE(curr_value);
                        }
                        if (!HPX_INVOKE(f, min_max_element_get(next_value),
                                min_max_element_get(max_value)))
                        {
                            result.max = first;
                            max_value = HPX_MOVE(next_value);
                        }
                    }
                    else
                    {
                        if (HPX_INVOKE(f, min_max_element_get(next_value),
                                min_max_element_get(min_value)))
                        {
                            result.min = first;
                            min_value = HPX_MOVE(next_value);
                        }
                        if (!HPX_INVOKE(f, min_max_element_get(curr_value),
                                min_max_element_get(max_value)))
                        {
                            result.max = curr;
                            max_value = HPX_MOVE(curr_value);
                        }
                    }
                    ++first;
                }
                else
                {
                    if (HPX_INVOKE(f, min_max_element_get(curr_value),
                            min_max_element_get(min_value)))
                    {
                        result.min = curr;
                        min_value = curr_value;
                    }
                    if (!HPX_INVOKE(f, min_max_element_get(curr_value),
                            min_max_element_get(max_value)))
                    {
                        result.max = curr;
                        max_value = HPX_MOVE(curr_value);
                    }
                    break;
                }
            }
        }

        // The first two elements of a range with at least two elements, then
        // the pairs after them (at_end as for pairs, from the third element
        // on).
        template <typename FwdIter, typename AtEnd, typename F, typename Proj>
        static constexpr util::min_max_result<FwdIter> first_two(
            FwdIter first, AtEnd&& at_end, F& f, Proj& proj)
        {
            using element_type = min_max_element_kept_t<FwdIter, Proj>;

            util::min_max_result<FwdIter> result = {first, first};

            element_type min_value = min_max_element_keep(first, proj);
            element_type max_value = min_value;
            element_type second_value = min_max_element_keep(++first, proj);

            if (HPX_INVOKE(f, min_max_element_get(second_value),
                    min_max_element_get(min_value)))
            {
                result.min = first;
                min_value = HPX_MOVE(second_value);
            }
            else
            {
                result.max = first;
                max_value = HPX_MOVE(second_value);
            }

            pairs(result, min_value, max_value, ++first, at_end, f, proj);
            return result;
        }

    public:
        // Whole range.
        template <typename Policy, typename FwdIter, typename Sent, typename F,
            typename Proj>
        static constexpr util::min_max_result<FwdIter> invoke_default(
            Policy&&, FwdIter first, Sent last, F&& f, Proj&& proj)
        {
            if (first == last || std::next(first) == last)
                return util::min_max_result<FwdIter>{first, first};

            return first_two(
                first, [&last](FwdIter const& it) { return it == last; }, f,
                proj);
        }

        // A part of count elements starting at it.
        template <typename FwdIter, typename F, typename Proj>
        static constexpr util::min_max_result<FwdIter> invoke_default(
            FwdIter it, std::size_t const count, F const& f, Proj const& proj)
        {
            if (count == 0 || count == 1)
                return util::min_max_result<FwdIter>{it, it};

            return first_two(
                it,
                [left = count - 2](
                    FwdIter const&) mutable { return left-- == 0; },
                f, proj);
        }
    };

    // The cost of an iteration of the loop above (see parts_iteration_cost).
    template <typename Kind, typename... Args>
    struct parts_iteration_cost<sequential_minmax_element_t<Kind>, Args...>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::minmax_element;
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_min_element_t<policy_kind_t<ExPolicy>>
        sequential_min_element =
            sequential_min_element_t<policy_kind_t<ExPolicy>>{};

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_max_element_t<policy_kind_t<ExPolicy>>
        sequential_max_element =
            sequential_max_element_t<policy_kind_t<ExPolicy>>{};

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_minmax_element_t<policy_kind_t<ExPolicy>>
        sequential_minmax_element =
            sequential_minmax_element_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Policy,
        typename FwdIter, typename Sent, typename F, typename Proj>
    HPX_HOST_DEVICE HPX_FORCEINLINE FwdIter sequential_min_element(
        Policy&& policy, FwdIter first, Sent last, F&& f, Proj&& proj)
    {
        return sequential_min_element_t<policy_kind_t<ExPolicy>>{}(
            HPX_FORWARD(Policy, policy), first, last, HPX_FORWARD(F, f),
            HPX_FORWARD(Proj, proj));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename F, typename Proj>
    HPX_HOST_DEVICE HPX_FORCEINLINE FwdIter sequential_min_element(
        FwdIter it, std::size_t const count, F const& f, Proj const& proj)
    {
        return sequential_min_element_t<policy_kind_t<ExPolicy>>{}(
            it, count, f, proj);
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Policy,
        typename FwdIter, typename Sent, typename F, typename Proj>
    HPX_HOST_DEVICE HPX_FORCEINLINE FwdIter sequential_max_element(
        Policy&& policy, FwdIter first, Sent last, F&& f, Proj&& proj)
    {
        return sequential_max_element_t<policy_kind_t<ExPolicy>>{}(
            HPX_FORWARD(Policy, policy), first, last, HPX_FORWARD(F, f),
            HPX_FORWARD(Proj, proj));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename F, typename Proj>
    HPX_HOST_DEVICE HPX_FORCEINLINE FwdIter sequential_max_element(
        FwdIter it, std::size_t const count, F const& f, Proj const& proj)
    {
        return sequential_max_element_t<policy_kind_t<ExPolicy>>{}(
            it, count, f, proj);
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Policy,
        typename FwdIter, typename Sent, typename F, typename Proj>
    HPX_HOST_DEVICE HPX_FORCEINLINE util::min_max_result<FwdIter>
    sequential_minmax_element(
        Policy&& policy, FwdIter first, Sent last, F&& f, Proj&& proj)
    {
        return sequential_minmax_element_t<policy_kind_t<ExPolicy>>{}(
            HPX_FORWARD(Policy, policy), first, last, HPX_FORWARD(F, f),
            HPX_FORWARD(Proj, proj));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename F, typename Proj>
    HPX_HOST_DEVICE HPX_FORCEINLINE util::min_max_result<FwdIter>
    sequential_minmax_element(
        FwdIter it, std::size_t const count, F const& f, Proj const& proj)
    {
        return sequential_minmax_element_t<policy_kind_t<ExPolicy>>{}(
            it, count, f, proj);
    }
#endif
}    // namespace hpx::parallel::detail
