//  Copyright (c) 2014-2023 Hartmut Kaiser
//  Copyright (c) 2016 Minh-Khanh Do
//  Copyright (c) 2021 Akhil J Nair
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>
#include <hpx/parallel/util/loop.hpp>
#include <hpx/parallel/util/result_types.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    // The scalar loops of the scans (the default implementations of the
    // dispatch points below, and the references of the tests).

    ///////////////////////////////////////////////////////////////////////
    // Our own version of the sequential inclusive_scan.
    HPX_CXX_CORE_EXPORT template <typename InIter, typename Sent,
        typename OutIter, typename T, typename Op>
    constexpr util::in_out_result<InIter, OutIter> scalar_inclusive_scan(
        InIter first, Sent last, OutIter dest, T init, Op&& op)
    {
        for (/* */; first != last; (void) ++first, ++dest)
        {
            init = HPX_INVOKE(op, init, *first);
            *dest = init;
        }
        return util::in_out_result<InIter, OutIter>{first, dest};
    }

    HPX_CXX_CORE_EXPORT template <typename InIter, typename Sent,
        typename OutIter, typename Op>
    constexpr util::in_out_result<InIter, OutIter> scalar_inclusive_scan_noinit(
        InIter first, Sent last, OutIter dest, Op&& op)
    {
        if (first != last)
        {
            // (a value, also if the reference is a proxy)
            std::iter_value_t<InIter> init = *first;
            *dest++ = init;
            return scalar_inclusive_scan(
                ++first, last, dest, HPX_MOVE(init), HPX_FORWARD(Op, op));
        }
        return util::in_out_result<InIter, OutIter>{first, dest};
    }

    HPX_CXX_CORE_EXPORT template <typename InIter, typename OutIter, typename T,
        typename Op>
    constexpr T scalar_inclusive_scan_n(
        InIter first, std::size_t count, OutIter dest, T init, Op&& op)
    {
        for (/* */; count-- != 0; (void) ++first, ++dest)
        {
            init = HPX_INVOKE(op, init, *first);
            *dest = init;
        }
        return init;
    }

    ///////////////////////////////////////////////////////////////////////
    // Our own version of the sequential exclusive_scan.
    HPX_CXX_CORE_EXPORT template <typename InIter, typename Sent,
        typename OutIter, typename T, typename Op>
    constexpr util::in_out_result<InIter, OutIter> scalar_exclusive_scan(
        InIter first, Sent last, OutIter dest, T init, Op&& op)
    {
        T temp = init;
        for (/* */; first != last; (void) ++first, ++dest)
        {
            init = HPX_INVOKE(op, init, *first);
            *dest = temp;
            temp = init;
        }
        return util::in_out_result<InIter, OutIter>{first, dest};
    }

    HPX_CXX_CORE_EXPORT template <typename InIter, typename OutIter, typename T,
        typename Op>
    constexpr T scalar_exclusive_scan_n(
        InIter first, std::size_t count, OutIter dest, T init, Op&& op)
    {
        T temp = init;
        for (/* */; count-- != 0; (void) ++first, ++dest)
        {
            init = HPX_INVOKE(op, init, *first);
            *dest = temp;
            temp = init;
        }
        return init;
    }

    ///////////////////////////////////////////////////////////////////////
    // Our own version of the sequential transform_inclusive_scan.
    HPX_CXX_CORE_EXPORT template <typename InIter, typename Sent,
        typename OutIter, typename Conv, typename T, typename Op>
    constexpr util::in_out_result<InIter, OutIter>
    scalar_transform_inclusive_scan(
        InIter first, Sent last, OutIter dest, Conv&& conv, T init, Op&& op)
    {
        for (/**/; first != last; (void) ++first, ++dest)
        {
            init = HPX_INVOKE(op, init, HPX_INVOKE(conv, *first));
            *dest = init;
        }
        return util::in_out_result<InIter, OutIter>{first, dest};
    }

    HPX_CXX_CORE_EXPORT template <typename InIter, typename Sent,
        typename OutIter, typename Conv, typename Op>
    constexpr util::in_out_result<InIter, OutIter>
    scalar_transform_inclusive_scan_noinit(
        InIter first, Sent last, OutIter dest, Conv&& conv, Op&& op)
    {
        if (first != last)
        {
            auto init = HPX_INVOKE(conv, *first);

            *dest++ = init;
            return scalar_transform_inclusive_scan(++first, last, dest,
                HPX_FORWARD(Conv, conv), HPX_MOVE(init), HPX_FORWARD(Op, op));
        }
        return util::in_out_result<InIter, OutIter>{first, dest};
    }

    HPX_CXX_CORE_EXPORT template <typename InIter, typename OutIter,
        typename Conv, typename T, typename Op>
    constexpr T scalar_transform_inclusive_scan_n(InIter first,
        std::size_t count, OutIter dest, Conv&& conv, T init, Op&& op)
    {
        for (/**/; count-- != 0; (void) ++first, ++dest)
        {
            init = HPX_INVOKE(op, init, HPX_INVOKE(conv, *first));
            *dest = init;
        }
        return init;
    }

    // Our own version of the sequential transform_exclusive_scan.
    HPX_CXX_CORE_EXPORT template <typename InIter, typename Sent,
        typename OutIter, typename Conv, typename T, typename Op>
    constexpr util::in_out_result<InIter, OutIter>
    scalar_transform_exclusive_scan(
        InIter first, Sent last, OutIter dest, Conv&& conv, T init, Op&& op)
    {
        T temp = init;
        for (/* */; first != last; (void) ++first, ++dest)
        {
            init = HPX_INVOKE(op, init, HPX_INVOKE(conv, *first));
            *dest = temp;
            temp = init;
        }
        return util::in_out_result<InIter, OutIter>{first, dest};
    }

    HPX_CXX_CORE_EXPORT template <typename InIter, typename OutIter,
        typename Conv, typename T, typename Op>
    constexpr T scalar_transform_exclusive_scan_n(InIter first,
        std::size_t count, OutIter dest, Conv&& conv, T init, Op&& op)
    {
        T temp = init;
        for (/* */; count-- != 0; (void) ++first, ++dest)
        {
            init = HPX_INVOKE(op, init, HPX_INVOKE(conv, *first));
            *dest = temp;
            temp = init;
        }
        return init;
    }

    ///////////////////////////////////////////////////////////////////////////
    // The dispatch points of the scans: other implementations add overloads
    // to the _n forms and to sequential_scan_update_n; the forms of a range
    // go through the _n forms where the size of the range is known. The
    // parallel scans call the _n forms for step 1 of a part (the scan of the
    // part, which returns its carry) and sequential_scan_update_n for step 3
    // (the carry of the parts before it combined with each element). The
    // dispatch points are templates on the kind of the policy: the scans on
    // policy_kind_no_unseq_t (they run no unseq loops, the unsequenced
    // policies share the instantiations of the others),
    // sequential_scan_update_n on policy_kind_t (the unsequenced policies
    // keep their unseq loops).

    // The forms of a range go through the _n forms where the size of the
    // range is known and both iterators may be advanced again (the _n forms
    // don't return them): not single-pass inputs or output-only iterators.
    HPX_CXX_CORE_EXPORT template <typename InIter, typename Sent,
        typename OutIter>
    inline constexpr bool scan_takes_count_v =
        std::sized_sentinel_for<Sent, InIter> &&
        std::forward_iterator<InIter> && std::forward_iterator<OutIter>;

    // inclusive_scan of count elements: returns init combined with them
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_inclusive_scan_n_t final
      : hpx::detail::tag_dispatch<sequential_inclusive_scan_n_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIter, typename OutIter, typename T, typename Op>
        static constexpr T invoke_default(
            InIter first, std::size_t count, OutIter dest, T init, Op&& op)
        {
            return scalar_inclusive_scan_n(
                first, count, dest, HPX_MOVE(init), HPX_FORWARD(Op, op));
        }
    };

    // The cost of an iteration of the loop above (see parts_iteration_cost).
    template <typename Kind, typename... Args>
    struct parts_iteration_cost<sequential_inclusive_scan_n_t<Kind>, Args...>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::scan_chain;
    };

    // inclusive_scan of a range, with and without an initial value
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_inclusive_scan_t final
      : hpx::detail::tag_dispatch<sequential_inclusive_scan_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIter, typename Sent, typename OutIter, typename T,
            typename Op>
        static constexpr util::in_out_result<InIter, OutIter> invoke_default(
            InIter first, Sent last, OutIter dest, T init, Op&& op)
        {
            if constexpr (scan_takes_count_v<InIter, Sent, OutIter>)
            {
                auto const count = last - first;
                sequential_inclusive_scan_n_t<ExPolicy>{}(first,
                    static_cast<std::size_t>(count), dest, HPX_MOVE(init), op);
                return util::in_out_result<InIter, OutIter>{
                    std::ranges::next(first, count),
                    std::ranges::next(dest,
                        static_cast<std::iter_difference_t<OutIter>>(count))};
            }
            else
            {
                return scalar_inclusive_scan(
                    first, last, dest, HPX_MOVE(init), HPX_FORWARD(Op, op));
            }
        }

        template <typename InIter, typename Sent, typename OutIter, typename Op>
        static constexpr util::in_out_result<InIter, OutIter> invoke_default(
            InIter first, Sent last, OutIter dest, Op&& op)
        {
            if (first == last)
            {
                return util::in_out_result<InIter, OutIter>{first, dest};
            }

            // (a value, also if the reference is a proxy)
            std::iter_value_t<InIter> init = *first;
            *dest = init;
            return invoke_default(
                ++first, last, ++dest, HPX_MOVE(init), HPX_FORWARD(Op, op));
        }
    };

    // exclusive_scan of count elements: returns init combined with them
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_exclusive_scan_n_t final
      : hpx::detail::tag_dispatch<sequential_exclusive_scan_n_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIter, typename OutIter, typename T, typename Op>
        static constexpr T invoke_default(
            InIter first, std::size_t count, OutIter dest, T init, Op&& op)
        {
            return scalar_exclusive_scan_n(
                first, count, dest, HPX_MOVE(init), HPX_FORWARD(Op, op));
        }
    };

    // The cost of an iteration of the loop above (see parts_iteration_cost).
    template <typename Kind, typename... Args>
    struct parts_iteration_cost<sequential_exclusive_scan_n_t<Kind>, Args...>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::scan_chain;
    };

    // exclusive_scan of a range
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_exclusive_scan_t final
      : hpx::detail::tag_dispatch<sequential_exclusive_scan_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIter, typename Sent, typename OutIter, typename T,
            typename Op>
        static constexpr util::in_out_result<InIter, OutIter> invoke_default(
            InIter first, Sent last, OutIter dest, T init, Op&& op)
        {
            if constexpr (scan_takes_count_v<InIter, Sent, OutIter>)
            {
                auto const count = last - first;
                sequential_exclusive_scan_n_t<ExPolicy>{}(first,
                    static_cast<std::size_t>(count), dest, HPX_MOVE(init), op);
                return util::in_out_result<InIter, OutIter>{
                    std::ranges::next(first, count),
                    std::ranges::next(dest,
                        static_cast<std::iter_difference_t<OutIter>>(count))};
            }
            else
            {
                return scalar_exclusive_scan(
                    first, last, dest, HPX_MOVE(init), HPX_FORWARD(Op, op));
            }
        }
    };

    // transform_inclusive_scan of count elements: returns init combined with
    // them (converted)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_transform_inclusive_scan_n_t final
      : hpx::detail::tag_dispatch<
            sequential_transform_inclusive_scan_n_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIter, typename OutIter, typename Conv, typename T,
            typename Op>
        static constexpr T invoke_default(InIter first, std::size_t count,
            OutIter dest, Conv&& conv, T init, Op&& op)
        {
            return scalar_transform_inclusive_scan_n(first, count, dest,
                HPX_FORWARD(Conv, conv), HPX_MOVE(init), HPX_FORWARD(Op, op));
        }
    };

    // transform_inclusive_scan of a range, with and without an initial value
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_transform_inclusive_scan_t final
      : hpx::detail::tag_dispatch<
            sequential_transform_inclusive_scan_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIter, typename Sent, typename OutIter,
            typename Conv, typename T, typename Op>
        static constexpr util::in_out_result<InIter, OutIter> invoke_default(
            InIter first, Sent last, OutIter dest, Conv&& conv, T init, Op&& op)
        {
            if constexpr (scan_takes_count_v<InIter, Sent, OutIter>)
            {
                auto const count = last - first;
                sequential_transform_inclusive_scan_n_t<ExPolicy>{}(first,
                    static_cast<std::size_t>(count), dest, conv, HPX_MOVE(init),
                    op);
                return util::in_out_result<InIter, OutIter>{
                    std::ranges::next(first, count),
                    std::ranges::next(dest,
                        static_cast<std::iter_difference_t<OutIter>>(count))};
            }
            else
            {
                return scalar_transform_inclusive_scan(first, last, dest,
                    HPX_FORWARD(Conv, conv), HPX_MOVE(init),
                    HPX_FORWARD(Op, op));
            }
        }

        template <typename InIter, typename Sent, typename OutIter,
            typename Conv, typename Op>
        static constexpr util::in_out_result<InIter, OutIter> invoke_default(
            InIter first, Sent last, OutIter dest, Conv&& conv, Op&& op)
        {
            if (first == last)
            {
                return util::in_out_result<InIter, OutIter>{first, dest};
            }

            auto init = HPX_INVOKE(conv, *first);
            *dest = init;
            return invoke_default(++first, last, ++dest,
                HPX_FORWARD(Conv, conv), HPX_MOVE(init), HPX_FORWARD(Op, op));
        }
    };

    // transform_exclusive_scan of count elements: returns init combined with
    // them (converted)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_transform_exclusive_scan_n_t final
      : hpx::detail::tag_dispatch<
            sequential_transform_exclusive_scan_n_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIter, typename OutIter, typename Conv, typename T,
            typename Op>
        static constexpr T invoke_default(InIter first, std::size_t count,
            OutIter dest, Conv&& conv, T init, Op&& op)
        {
            return scalar_transform_exclusive_scan_n(first, count, dest,
                HPX_FORWARD(Conv, conv), HPX_MOVE(init), HPX_FORWARD(Op, op));
        }
    };

    // transform_exclusive_scan of a range
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_transform_exclusive_scan_t final
      : hpx::detail::tag_dispatch<
            sequential_transform_exclusive_scan_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIter, typename Sent, typename OutIter,
            typename Conv, typename T, typename Op>
        static constexpr util::in_out_result<InIter, OutIter> invoke_default(
            InIter first, Sent last, OutIter dest, Conv&& conv, T init, Op&& op)
        {
            if constexpr (scan_takes_count_v<InIter, Sent, OutIter>)
            {
                auto const count = last - first;
                sequential_transform_exclusive_scan_n_t<ExPolicy>{}(first,
                    static_cast<std::size_t>(count), dest, conv, HPX_MOVE(init),
                    op);
                return util::in_out_result<InIter, OutIter>{
                    std::ranges::next(first, count),
                    std::ranges::next(dest,
                        static_cast<std::iter_difference_t<OutIter>>(count))};
            }
            else
            {
                return scalar_transform_exclusive_scan(first, last, dest,
                    HPX_FORWARD(Conv, conv), HPX_MOVE(init),
                    HPX_FORWARD(Op, op));
            }
        }
    };

    // Step 3 of the parallel scans: combines val with each of count elements
    // from dest (*dest = op(val, *dest)).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_scan_update_n_t final
      : hpx::detail::tag_dispatch<sequential_scan_update_n_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename Iter, typename T, typename Op>
        static constexpr void invoke_default(
            Iter dest, std::size_t count, T const& val, Op&& op)
        {
            util::const_loop_n<ExPolicy>(
                dest, count, [&val, &op](Iter it) -> void {
                    *it = HPX_INVOKE(op, val, *it);
                });
        }
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_inclusive_scan_t<
        policy_kind_no_unseq_t<ExPolicy>>
        sequential_inclusive_scan =
            sequential_inclusive_scan_t<policy_kind_no_unseq_t<ExPolicy>>{};

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_inclusive_scan_n_t<
        policy_kind_no_unseq_t<ExPolicy>>
        sequential_inclusive_scan_n =
            sequential_inclusive_scan_n_t<policy_kind_no_unseq_t<ExPolicy>>{};

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_exclusive_scan_t<
        policy_kind_no_unseq_t<ExPolicy>>
        sequential_exclusive_scan =
            sequential_exclusive_scan_t<policy_kind_no_unseq_t<ExPolicy>>{};

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_exclusive_scan_n_t<
        policy_kind_no_unseq_t<ExPolicy>>
        sequential_exclusive_scan_n =
            sequential_exclusive_scan_n_t<policy_kind_no_unseq_t<ExPolicy>>{};

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_transform_inclusive_scan_t<
        policy_kind_no_unseq_t<ExPolicy>>
        sequential_transform_inclusive_scan =
            sequential_transform_inclusive_scan_t<
                policy_kind_no_unseq_t<ExPolicy>>{};

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_transform_inclusive_scan_n_t<
        policy_kind_no_unseq_t<ExPolicy>>
        sequential_transform_inclusive_scan_n =
            sequential_transform_inclusive_scan_n_t<
                policy_kind_no_unseq_t<ExPolicy>>{};

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_transform_exclusive_scan_t<
        policy_kind_no_unseq_t<ExPolicy>>
        sequential_transform_exclusive_scan =
            sequential_transform_exclusive_scan_t<
                policy_kind_no_unseq_t<ExPolicy>>{};

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_transform_exclusive_scan_n_t<
        policy_kind_no_unseq_t<ExPolicy>>
        sequential_transform_exclusive_scan_n =
            sequential_transform_exclusive_scan_n_t<
                policy_kind_no_unseq_t<ExPolicy>>{};

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_scan_update_n_t<policy_kind_t<ExPolicy>>
        sequential_scan_update_n =
            sequential_scan_update_n_t<policy_kind_t<ExPolicy>>{};
#else
#define HPX_SEQUENTIAL_SCAN_FUNCTION(name, kind)                               \
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args>         \
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr decltype(auto) name(             \
        Args&&... args)                                                        \
    {                                                                          \
        return name##_t<kind<ExPolicy>>{}(HPX_FORWARD(Args, args)...);         \
    }                                                                          \
    /**/

    HPX_SEQUENTIAL_SCAN_FUNCTION(
        sequential_inclusive_scan, policy_kind_no_unseq_t)
    HPX_SEQUENTIAL_SCAN_FUNCTION(
        sequential_inclusive_scan_n, policy_kind_no_unseq_t)
    HPX_SEQUENTIAL_SCAN_FUNCTION(
        sequential_exclusive_scan, policy_kind_no_unseq_t)
    HPX_SEQUENTIAL_SCAN_FUNCTION(
        sequential_exclusive_scan_n, policy_kind_no_unseq_t)
    HPX_SEQUENTIAL_SCAN_FUNCTION(
        sequential_transform_inclusive_scan, policy_kind_no_unseq_t)
    HPX_SEQUENTIAL_SCAN_FUNCTION(
        sequential_transform_inclusive_scan_n, policy_kind_no_unseq_t)
    HPX_SEQUENTIAL_SCAN_FUNCTION(
        sequential_transform_exclusive_scan, policy_kind_no_unseq_t)
    HPX_SEQUENTIAL_SCAN_FUNCTION(
        sequential_transform_exclusive_scan_n, policy_kind_no_unseq_t)
    HPX_SEQUENTIAL_SCAN_FUNCTION(sequential_scan_update_n, policy_kind_t)

#undef HPX_SEQUENTIAL_SCAN_FUNCTION
#endif
}    // namespace hpx::parallel::detail
