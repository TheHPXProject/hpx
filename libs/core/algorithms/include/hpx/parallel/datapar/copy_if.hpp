//  Copyright (c) 2026 Mohammad Izaan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/copy_if.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/datapar/loop.hpp>
#include <hpx/parallel/datapar/zip_iterator.hpp>
#include <hpx/parallel/util/result_types.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <concepts>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>
#endif

template <typename F, typename T>
struct hpx::traits::is_simd_safe<hpx::parallel::detail::remove_copy_negated<F>,
    T> : hpx::traits::is_simd_safe<F, T>
{
};

namespace hpx::parallel::detail {

    template <typename F, typename T>
    struct datapar_bound_comparison<remove_copy_negated<F>, T>
      : std::bool_constant<datapar_wrapped_bound_comparison<F, T>()>
    {
        static constexpr auto pack_predicate(remove_copy_negated<F> const& pred)
        {
            auto comparison = datapar_unary_pack_function<T>(pred.predicate);
            return [comparison = HPX_MOVE(comparison)](auto const& value) {
                return !HPX_INVOKE(comparison, value);
            };
        }
    };

    template <typename Pred, typename Vector>
    inline constexpr bool copy_if_may_probe_pack_v = true;

    // An unmarked generic remove_copy_if predicate may have a deduced return
    // type whose body only compiles for scalar arguments. Do not probe it.
    template <typename F, typename Vector>
    inline constexpr bool
        copy_if_may_probe_pack_v<remove_copy_negated<F>, Vector> = [] {
            if constexpr (traits::vector_pack_size_v<Vector> > 1)
            {
                using value_type = typename Vector::value_type;
                return hpx::traits::is_simd_safe_v<F, value_type> ||
                    datapar_wrapped_bound_comparison<F, value_type>();
            }
            return false;
        }();

    template <typename Pred, typename Proj, typename Vector>
    inline constexpr bool is_copy_if_invocable_v = false;

    template <typename Pred, typename Proj, typename Vector>
        requires(copy_if_may_probe_pack_v<std::decay_t<Pred>, Vector> &&
                    std::is_invocable_v<Proj&, Vector&>)
    inline constexpr bool is_copy_if_invocable_v<Pred, Proj, Vector> =
        std::is_invocable_v<Pred&, std::invoke_result_t<Proj&, Vector&>>;

    template <typename Pred, typename Proj, typename Vector>
    inline constexpr bool is_copy_if_datapar_compatible_impl_v = false;

    template <typename Pred, typename Proj, typename Vector>
        requires(is_copy_if_invocable_v<Pred, Proj, Vector>)
    inline constexpr bool
        is_copy_if_datapar_compatible_impl_v<Pred, Proj, Vector> = requires(
            Pred& pred, Proj& proj, Vector& v) {
            requires(!std::is_convertible_v<
                std::decay_t<decltype(HPX_INVOKE(pred, HPX_INVOKE(proj, v)))>,
                bool>);
            traits::any_of(HPX_INVOKE(pred, HPX_INVOKE(proj, v)));
            requires(has_mask_lane_access_v<
                std::decay_t<decltype(HPX_INVOKE(pred, HPX_INVOKE(proj, v)))>>);
        };

    HPX_CXX_CORE_EXPORT template <typename Pred, typename Proj, typename Vector>
    inline constexpr bool is_copy_if_datapar_compatible_v =
        is_copy_if_datapar_compatible_impl_v<Pred, Proj, Vector>;

    template <typename T, typename Proj, typename Pred>
    constexpr decltype(auto) datapar_copy_if_pack_predicate(Pred&& pred)
    {
        using pred_type = std::unwrap_ref_decay_t<Pred>;
        if constexpr (datapar_identity_v<Proj> &&
            datapar_wrapped_bound_comparison<pred_type, T>())
        {
            pred_type const& comparison = pred;
            return datapar_unary_pack_function<T>(comparison);
        }
        else
            return HPX_FORWARD(Pred, pred);
    }

    template <typename Pred>
    inline constexpr std::size_t copy_if_min_auto_lanes_v = 2;

    template <typename F>
    inline constexpr std::size_t
        copy_if_min_auto_lanes_v<remove_copy_negated<F>> = 4;

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Pred, typename Proj>
    constexpr bool datapar_copy_if_auto_applies() noexcept
    {
        if constexpr (!hpx::is_vectorpack_execution_policy_v<ExPolicy> &&
            datapar_policy_takes_kernel_v<ExPolicy> &&
            std::contiguous_iterator<Iter> &&
            std::is_same_v<std::remove_cvref_t<Proj>, hpx::identity>)
        {
            using value_type = std::iter_value_t<Iter>;
            using pred_type = std::unwrap_ref_decay_t<Pred>;
            using backend = traits::policy_datapar_backend_t<ExPolicy>;
            if constexpr (!std::is_volatile_v<std::remove_reference_t<
                              std::iter_reference_t<Iter>>> &&
                datapar_kernel_value_type_v<value_type, backend> &&
                util::detail::iterator_datapar_compatible_v<Iter, backend> &&
                (datapar_wrapped_bound_comparison<pred_type, value_type>() ||
                    hpx::traits::is_simd_safe_v<pred_type, value_type>) )
            {
                using pack =
                    traits::datapar_pack_t<datapar_kernel_packs_t<ExPolicy>,
                        value_type>;
                // Native measurements favor keeping two-lane copy_if
                // kernels even without compression, unlike remove.
                return traits::vector_pack_size_v<pack> >=
                    copy_if_min_auto_lanes_v<std::decay_t<pred_type>> &&

                    is_copy_if_datapar_compatible_v<
                        decltype(datapar_copy_if_pack_predicate<value_type,
                            Proj>(std::declval<Pred>())),
                        Proj, pack>;
            }
        }
        return false;
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_copy_if
    {
        template <typename InIter1, typename InIter2, typename OutIter,
            typename Pred, typename Proj>
        static util::in_out_result<InIter1, OutIter> call(
            InIter1 first, InIter2 last, OutIter dest, Pred&& pred, Proj&& proj)
        {
            if (first == last)
            {
                return util::in_out_result<InIter1, OutIter>{
                    HPX_MOVE(first), HPX_MOVE(dest)};
            }

            using value_type =
                typename std::iterator_traits<InIter1>::value_type;

            constexpr bool can_vectorize_values =
                is_vectorizable_value_type_v<value_type,
                    traits::policy_datapar_backend_t<ExPolicy>>;

            if constexpr (!can_vectorize_values)
            {
                using base_policy_type =
                    decltype(hpx::execution::experimental::to_non_simd(
                        std::declval<ExPolicy>()));
                return sequential_copy_if<base_policy_type>(first, last, dest,
                    HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
            }
            else
            {
                using vector_type = traits::datapar_pack_t<
                    traits::policy_datapar_packs_t<ExPolicy>, value_type>;
                constexpr std::size_t num_lanes =
                    traits::vector_pack_size_v<vector_type>;

                constexpr bool can_vectorize = (num_lanes > 1) &&
                    is_copy_if_datapar_compatible_v<Pred, Proj, vector_type>;

                if constexpr (!can_vectorize)
                {
                    using base_policy_type =
                        decltype(hpx::execution::experimental::to_non_simd(
                            std::declval<ExPolicy>()));
                    return sequential_copy_if<base_policy_type>(first, last,
                        dest, HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
                }
                else
                {
                    auto count = detail::distance(first, last);

                    while (count >= static_cast<decltype(count)>(num_lanes))
                    {
                        auto v = traits::vector_pack_load<vector_type,
                            value_type>::unaligned(first);

                        auto msk = HPX_INVOKE(pred, HPX_INVOKE(proj, v));

                        if (traits::all_of(msk))
                        {
                            for (std::size_t i = 0; i != num_lanes; ++i)
                            {
                                *dest++ = *std::next(first, i);
                            }
                        }
                        else if constexpr (std::contiguous_iterator<InIter1> &&
                            std::contiguous_iterator<OutIter> &&
                            std::is_same_v<std::iter_reference_t<OutIter>,
                                value_type&> &&
                            !std::is_volatile_v<std::remove_reference_t<
                                std::iter_reference_t<InIter1>>> &&
                            num_lanes >= 4 &&
                            traits::vector_pack_compresses_v<vector_type> &&
                            std::is_same_v<decltype(msk),
                                traits::vector_pack_mask_type_t<vector_type>>)
                        {
                            if (traits::any_of(msk))
                            {
                                auto const values = [&] {
                                    if constexpr (std::is_same_v<
                                                      std::decay_t<Proj>,
                                                      hpx::identity>)
                                        return v;
                                    else
                                        return traits::vector_pack_load<
                                            vector_type,
                                            value_type>::unaligned(first);
                                }();
                                auto* const out = std::to_address(dest);
                                dest += traits::vector_pack_compress_store(
                                            values, msk, out) -
                                    out;
                            }
                        }
                        else if (traits::any_of(msk))
                        {
                            for (std::size_t i = 0; i != num_lanes; ++i)
                            {
                                if (mask_lane_is_true(msk, i))
                                {
                                    *dest++ = *std::next(first, i);
                                }
                            }
                        }

                        std::advance(first, num_lanes);
                        count -= num_lanes;
                    }

                    while (first != last)
                    {
                        if (HPX_INVOKE(pred, HPX_INVOKE(proj, *first)))
                        {
                            *dest++ = *first;
                        }
                        ++first;
                    }

                    return util::in_out_result<InIter1, OutIter>{
                        HPX_MOVE(first), HPX_MOVE(dest)};
                }
            }
        }

        template <typename ZipIter, typename Pred, typename Proj>
        static std::size_t call(
            ZipIter part_begin, std::size_t part_size, Pred&& pred, Proj&& proj)
        {
            if (part_size == 0)
            {
                return 0;
            }

            using Iter1 = typename hpx::tuple_element<0,
                typename ZipIter::iterator_tuple_type>::type;
            using value_type = typename std::iterator_traits<Iter1>::value_type;

            constexpr bool can_vectorize_values =
                is_vectorizable_value_type_v<value_type,
                    traits::policy_datapar_backend_t<ExPolicy>>;

            if constexpr (!can_vectorize_values)
            {
                using base_policy_type =
                    decltype(hpx::execution::experimental::to_non_simd(
                        std::declval<ExPolicy>()));
                return sequential_copy_if<base_policy_type>(part_begin,
                    part_size, HPX_FORWARD(Pred, pred),
                    HPX_FORWARD(Proj, proj));
            }
            else
            {
                using vector_type = traits::datapar_pack_t<
                    traits::policy_datapar_packs_t<ExPolicy>, value_type>;
                constexpr std::size_t num_lanes =
                    traits::vector_pack_size_v<vector_type>;

                constexpr bool can_vectorize = (num_lanes > 1) &&
                    is_copy_if_datapar_compatible_v<Pred, Proj, vector_type>;

                if constexpr (!can_vectorize)
                {
                    using base_policy_type =
                        decltype(hpx::execution::experimental::to_non_simd(
                            std::declval<ExPolicy>()));
                    return sequential_copy_if<base_policy_type>(part_begin,
                        part_size, HPX_FORWARD(Pred, pred),
                        HPX_FORWARD(Proj, proj));
                }
                else
                {
                    auto first = hpx::get<0>(part_begin.get_iterator_tuple());
                    auto flags_ptr =
                        hpx::get<1>(part_begin.get_iterator_tuple());
                    std::size_t curr = 0;

                    while (part_size >= num_lanes)
                    {
                        auto v = traits::vector_pack_load<vector_type,
                            value_type>::unaligned(first);

                        auto msk = HPX_INVOKE(pred, HPX_INVOKE(proj, v));

                        if (traits::all_of(msk))
                        {
                            for (std::size_t i = 0; i != num_lanes; ++i)
                            {
                                *flags_ptr++ = true;
                            }
                            curr += num_lanes;
                        }
                        else if (!traits::any_of(msk))
                        {
                            for (std::size_t i = 0; i != num_lanes; ++i)
                            {
                                *flags_ptr++ = false;
                            }
                        }
                        else
                        {
                            for (std::size_t i = 0; i != num_lanes; ++i)
                            {
                                *flags_ptr++ = mask_lane_is_true(msk, i);
                            }
                            curr += traits::count_bits(msk);
                        }

                        std::advance(first, num_lanes);
                        part_size -= num_lanes;
                    }

                    while (part_size != 0)
                    {
                        bool const f = static_cast<bool>(
                            hpx::invoke(pred, hpx::invoke(proj, *first)));
                        *flags_ptr++ = f;
                        if (f)
                        {
                            ++curr;
                        }
                        ++first;
                        --part_size;
                    }

                    return curr;
                }
            }
        }
    };

    template <typename ExPolicy, typename Iter, typename Pred>
    constexpr bool datapar_copy_if_explicit_width_applies() noexcept
    {
        constexpr auto min_lanes =
            copy_if_min_auto_lanes_v<std::unwrap_ref_decay_t<Pred>>;
        if constexpr (min_lanes > 2 &&
            util::detail::iterator_datapar_compatible_v<Iter,
                traits::policy_datapar_backend_t<ExPolicy>>)
        {
            using pack =
                traits::datapar_pack_t<traits::policy_datapar_packs_t<ExPolicy>,
                    std::iter_value_t<Iter>>;
            return traits::vector_pack_size_v<pack> >= min_lanes;
        }
        return true;
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter1,
        typename InIter2, typename OutIter, typename Pred, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            (std::sized_sentinel_for<InIter2, InIter1> &&
                datapar_copy_if_auto_applies<ExPolicy, InIter1, Pred, Proj>()))
    constexpr util::in_out_result<InIter1, OutIter> hpx_invoke(
        sequential_copy_if_t<ExPolicy>, InIter1 first, InIter2 last,
        OutIter dest, Pred&& pred, Proj&& proj)
    {
        constexpr bool is_contiguous =
            std::contiguous_iterator<std::decay_t<InIter1>> ||
            hpx::traits::is_contiguous_iterator_v<std::decay_t<InIter1>>;

        constexpr bool is_datapar_compatible =
            hpx::parallel::util::detail::iterator_datapar_compatible_v<InIter1,
                traits::policy_datapar_backend_t<ExPolicy>>;

        if constexpr (!hpx::is_vectorpack_execution_policy_v<ExPolicy>)
        {
            return datapar_copy_if<datapar_kernel_policy_t<ExPolicy>>::call(
                first, last, dest,
                datapar_copy_if_pack_predicate<std::iter_value_t<InIter1>,
                    Proj>(HPX_FORWARD(Pred, pred)),
                HPX_FORWARD(Proj, proj));
        }
        else if constexpr (is_contiguous && is_datapar_compatible &&
            datapar_copy_if_explicit_width_applies<ExPolicy, InIter1, Pred>())
        {
            return datapar_copy_if<ExPolicy>::call(first, last, dest,
                datapar_copy_if_pack_predicate<std::iter_value_t<InIter1>,
                    Proj>(HPX_FORWARD(Pred, pred)),
                HPX_FORWARD(Proj, proj));
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            return sequential_copy_if<base_policy_type>(first, last, dest,
                HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename ZipIter,
        typename Pred, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_copy_if_auto_applies<ExPolicy,
                hpx::tuple_element_t<0, typename ZipIter::iterator_tuple_type>,
                Pred, Proj>())
    constexpr std::size_t hpx_invoke(sequential_copy_if_t<ExPolicy>,
        ZipIter part_begin, std::size_t part_size, Pred&& pred, Proj&& proj)
    {
        using Iter1 = typename hpx::tuple_element<0,
            typename ZipIter::iterator_tuple_type>::type;

        constexpr bool is_contiguous =
            std::contiguous_iterator<std::decay_t<Iter1>> ||
            hpx::traits::is_contiguous_iterator_v<std::decay_t<Iter1>>;

        constexpr bool is_datapar_compatible =
            hpx::parallel::util::detail::iterator_datapar_compatible_v<Iter1,
                traits::policy_datapar_backend_t<ExPolicy>>;

        if constexpr (!hpx::is_vectorpack_execution_policy_v<ExPolicy>)
        {
            return datapar_copy_if<datapar_kernel_policy_t<ExPolicy>>::call(
                part_begin, part_size,
                datapar_copy_if_pack_predicate<std::iter_value_t<Iter1>, Proj>(
                    HPX_FORWARD(Pred, pred)),
                HPX_FORWARD(Proj, proj));
        }
        else if constexpr (is_contiguous && is_datapar_compatible &&
            datapar_copy_if_explicit_width_applies<ExPolicy, Iter1, Pred>())
        {
            return datapar_copy_if<ExPolicy>::call(part_begin, part_size,
                datapar_copy_if_pack_predicate<std::iter_value_t<Iter1>, Proj>(
                    HPX_FORWARD(Pred, pred)),
                HPX_FORWARD(Proj, proj));
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            return sequential_copy_if<base_policy_type>(part_begin, part_size,
                HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
        }
    }

}    // namespace hpx::parallel::detail

#endif
