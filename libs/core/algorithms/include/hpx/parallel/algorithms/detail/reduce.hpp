//  Copyright (c) 2022 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>
#include <hpx/parallel/util/loop.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    // Whether r may be regrouped: not minus, divides or modulus, also when
    // their type argument isn't T or they are wrapped (std::ref, wrappers
    // that declare the function they wrap).
    template <typename T, typename Reduce>
    struct reduce_may_regroup
      : std::bool_constant<hpx::traits::binary_operation_of_v<Reduce, T> !=
                hpx::traits::binary_operation::minus &&
            hpx::traits::binary_operation_of_v<Reduce, T> !=
                hpx::traits::binary_operation::divides &&
            hpx::traits::binary_operation_of_v<Reduce, T> !=
                hpx::traits::binary_operation::modulus>
    {
    };

    template <typename T, typename Reduce>
        requires(hpx::traits::has_underlying_function<Reduce>)
    struct reduce_may_regroup<T, Reduce>
      : reduce_may_regroup<T, hpx::traits::underlying_function_t<Reduce>>
    {
    };

    template <typename T, typename Op>
    struct reduce_may_regroup<T, std::reference_wrapper<Op>>
      : reduce_may_regroup<T, std::remove_cv_t<Op>>
    {
    };

    template <typename T, typename Op, typename Enable>
    struct reduce_may_regroup<T, hpx::reference_wrapper<Op, Enable>>
      : reduce_may_regroup<T, std::remove_cv_t<Op>>
    {
    };

    template <typename T, typename U>
    struct reduce_may_regroup<T, std::minus<U>> : std::false_type
    {
    };

    template <typename T, typename U>
    struct reduce_may_regroup<T, std::divides<U>> : std::false_type
    {
    };

    template <typename T, typename U>
    struct reduce_may_regroup<T, std::modulus<U>> : std::false_type
    {
    };

    // Combine blocks of 4 first (util::detail::reduce_n_ind_helper) only for
    // floating point elements of init's type and an r that may be regrouped:
    // only the grouping of the calls of r changes. r always gets a T& first,
    // as in the plain loop, std::conjunction probes it only if the rest holds.
    template <typename T, typename Reduce, typename Elem>
    inline constexpr bool reduce_in_blocks =
        std::conjunction_v<std::is_floating_point<T>,
            std::is_same<std::remove_cvref_t<Elem>, T>,
            reduce_may_regroup<T, std::remove_cvref_t<Reduce>>,
            hpx::is_invocable_r<T, Reduce&, T&, Elem>,
            hpx::is_invocable_r<T, Reduce&, T&, T&>>;

    // reduce_in_blocks for the elements conv gives for the given arguments
    template <typename T, typename Reduce, typename Convert, typename... Args>
    constexpr bool transform_reduce_in_blocks() noexcept
    {
        if constexpr (hpx::is_invocable_v<Convert&, Args...>)
        {
            return reduce_in_blocks<T, Reduce,
                hpx::util::invoke_result_t<Convert&, Args...>>;
        }
        else
        {
            return false;
        }
    }

    // The sequential dispatch point of reduce and transform_reduce, a template
    // on the kind of the policy only (see policy_kind_t): it reduces a range,
    // given by its end or by its number of elements, the results of a
    // conversion of its elements, or those of a conversion of the elements of
    // two ranges.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_reduce_t final
      : hpx::detail::tag_dispatch<sequential_reduce_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIterB, typename InIterE, typename T,
            typename Reduce>
        static constexpr T invoke_default(
            InIterB first, InIterE last, T init, Reduce&& r)
        {
            using element_ref =
                std::remove_reference_t<std::iter_reference_t<InIterB>> const&;

            if constexpr (std::random_access_iterator<InIterB> &&
                std::sized_sentinel_for<InIterE, InIterB> &&
                reduce_in_blocks<T, Reduce, element_ref>)
            {
                // r gets each element as in the loop below: as auto const&
                auto element = [](auto const& v) -> auto const& { return v; };
                return util::detail::reduce_n_ind_helper::call(
                    static_cast<std::size_t>(last - first), HPX_MOVE(init),
                    HPX_FORWARD(Reduce, r), HPX_MOVE(element), first);
            }
            else
            {
                util::loop_ind<ExPolicy>(
                    first, last, [&init, &r](auto const& v) mutable {
                        init = HPX_INVOKE(r, init, v);
                    });
                return init;
            }
        }

        template <typename T, typename FwdIterB, typename Reduce>
        static constexpr T invoke_default(
            FwdIterB part_begin, std::size_t part_size, T init, Reduce r)
        {
            using element_ref =
                std::remove_reference_t<std::iter_reference_t<FwdIterB>> const&;

            if constexpr (std::random_access_iterator<FwdIterB> &&
                reduce_in_blocks<T, Reduce, element_ref>)
            {
                // r gets each element as in the loop below: as auto const&
                auto element = [](auto const& v) -> auto const& { return v; };
                return util::detail::reduce_n_ind_helper::call(part_size,
                    HPX_MOVE(init), HPX_MOVE(r), HPX_MOVE(element), part_begin);
            }
            else
            {
                util::loop_n_ind<ExPolicy>(
                    part_begin, part_size, [&init, &r](auto const& v) mutable {
                        init = HPX_INVOKE(r, init, v);
                    });
                return init;
            }
        }

        template <typename Iter, typename Sent, typename T, typename Reduce,
            typename Convert>
        static constexpr T invoke_default(
            Iter first, Sent last, T init, Reduce&& r, Convert&& conv)
        {
            using element_ref =
                std::remove_reference_t<std::iter_reference_t<Iter>> const&;

            if constexpr (std::random_access_iterator<Iter> &&
                std::sized_sentinel_for<Sent, Iter> &&
                transform_reduce_in_blocks<T, Reduce, Convert, element_ref>())
            {
                // conv gets each element as in the loop below: as auto const&
                auto convert = [&conv](auto const& v) -> decltype(auto) {
                    return HPX_INVOKE(conv, v);
                };
                return util::detail::reduce_n_ind_helper::call(
                    static_cast<std::size_t>(last - first), HPX_MOVE(init),
                    HPX_FORWARD(Reduce, r), HPX_MOVE(convert), first);
            }
            else
            {
                util::loop_ind<ExPolicy>(
                    first, last, [&init, &r, &conv](auto const& v) mutable {
                        init = HPX_INVOKE(r, init, HPX_INVOKE(conv, v));
                    });
                return init;
            }
        }

        template <typename T, typename Iter, typename Reduce, typename Convert>
        static constexpr T invoke_default(Iter part_begin,
            std::size_t part_size, T init, Reduce r, Convert conv)
        {
            using element_ref =
                std::remove_reference_t<std::iter_reference_t<Iter>> const&;

            if constexpr (std::random_access_iterator<Iter> &&
                transform_reduce_in_blocks<T, Reduce, Convert, element_ref>())
            {
                // conv gets each element as in the loop below: as auto const&
                auto convert = [&conv](auto const& v) -> decltype(auto) {
                    return HPX_INVOKE(conv, v);
                };
                return util::detail::reduce_n_ind_helper::call(part_size,
                    HPX_MOVE(init), HPX_MOVE(r), HPX_MOVE(convert), part_begin);
            }
            else
            {
                util::loop_n_ind<ExPolicy>(part_begin, part_size,
                    [&init, &r, &conv](auto const& v) mutable {
                        init = HPX_INVOKE(r, init, HPX_INVOKE(conv, v));
                    });
                return init;
            }
        }

        template <typename Iter1, typename Sent, typename Iter2, typename T,
            typename Reduce, typename Convert>
        static constexpr T invoke_default(Iter1 first1, Sent last1,
            Iter2 first2, T init, Reduce&& r, Convert&& conv)
        {
            if constexpr (std::random_access_iterator<Iter1> &&
                std::random_access_iterator<Iter2> &&
                std::sized_sentinel_for<Sent, Iter1> &&
                transform_reduce_in_blocks<T, Reduce, Convert,
                    std::iter_reference_t<Iter1>,
                    std::iter_reference_t<Iter2>>())
            {
                // conv gets the elements as in the loop below: as *it1, *it2
                return util::detail::reduce_n_ind_helper::call(
                    static_cast<std::size_t>(last1 - first1), HPX_MOVE(init),
                    HPX_FORWARD(Reduce, r), HPX_FORWARD(Convert, conv), first1,
                    first2);
            }
            else
            {
                util::loop2<ExPolicy>(first1, last1, first2,
                    [&init, &r, &conv](Iter1 it1, Iter2 it2) mutable {
                        init =
                            HPX_INVOKE(r, init, HPX_INVOKE(conv, *it1, *it2));
                    });
                return init;
            }
        }
    };

    // The cost of an iteration of the loops above (see parts_iteration_cost).
    template <typename Kind, typename Iter, typename T, typename Reduce>
    struct parts_iteration_cost<sequential_reduce_t<Kind>, Iter, T, Reduce>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::reduce<T>;
    };

    template <typename Kind, typename Iter, typename T, typename Reduce,
        typename Convert>
    struct parts_iteration_cost<sequential_reduce_t<Kind>, Iter, T, Reduce,
        Convert>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::reduce<T>;
    };

    template <typename Kind, typename Iter1, typename Iter2, typename T,
        typename Reduce, typename Convert>
    struct parts_iteration_cost<sequential_reduce_t<Kind>, Iter1, Iter2, T,
        Reduce, Convert>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::transform_reduce_binary<T>;
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_reduce_t<policy_kind_t<ExPolicy>>
        sequential_reduce = sequential_reduce_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto sequential_reduce(Args&&... args)
    {
        return sequential_reduce_t<policy_kind_t<ExPolicy>>{}(
            std::forward<Args>(args)...);
    }
#endif

    // The loop bodies of the parallel reduce and transform_reduce: they reduce
    // a part, starting with its first element, as the sequential algorithm
    // does for the policy. Types of their own, so that the number of elements
    // a call of the functions handles can be given for the implementations of
    // the dispatch point that process several at once (see elements_per_call).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename T,
        typename Reduce, typename Convert = hpx::identity>
    struct reduce_iteration
    {
        HPX_NO_UNIQUE_ADDRESS Reduce r_;
        HPX_NO_UNIQUE_ADDRESS Convert conv_;

        template <typename Iter>
        T operator()(Iter part_begin, std::size_t part_size)
        {
            // accumulate in T, not in the type conv_ returns (sign extension
            // into T is intended)
            if constexpr (std::is_same_v<Convert, hpx::identity>)
            {
                // NOLINTNEXTLINE(bugprone-signed-char-misuse)
                T val = *part_begin;
                return sequential_reduce<ExPolicy>(
                    ++part_begin, --part_size, HPX_MOVE(val), r_);
            }
            else
            {
                // NOLINTNEXTLINE(bugprone-signed-char-misuse)
                T val = HPX_INVOKE(conv_, *part_begin);
                return sequential_reduce<ExPolicy>(
                    ++part_begin, --part_size, HPX_MOVE(val), r_, conv_);
            }
        }
    };

    // The same for two ranges, part_begin is a zip_iterator of them.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename T,
        typename Reduce, typename Convert>
    struct reduce_binary_iteration
    {
        HPX_NO_UNIQUE_ADDRESS Reduce r_;
        HPX_NO_UNIQUE_ADDRESS Convert conv_;

        template <typename ZipIter>
        T operator()(ZipIter part_begin, std::size_t part_size)
        {
            auto iters = part_begin.get_iterator_tuple();
            auto it1 = hpx::get<0>(iters);
            auto it2 = hpx::get<1>(iters);

            auto last = it1;
            std::advance(last, part_size);

            // NOLINTNEXTLINE(bugprone-signed-char-misuse)
            T val = HPX_INVOKE(conv_, *it1, *it2);
            ++it1;
            ++it2;

            return sequential_reduce<ExPolicy>(
                it1, last, it2, HPX_MOVE(val), r_, conv_);
        }
    };
}    // namespace hpx::parallel::detail
