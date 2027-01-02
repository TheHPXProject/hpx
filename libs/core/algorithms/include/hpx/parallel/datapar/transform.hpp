//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/parallel/algorithms/transform.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/datapar/reduce.hpp>
#include <hpx/parallel/util/detail/elements_per_task_size.hpp>
#include <hpx/parallel/util/result_types.hpp>
#include <hpx/parallel/util/transform_loop.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // Whether transform, called with ExPolicy, one of the policies other than
    // the vectorpack ones, with the function F on one or two ranges of Iters
    // (without projections) writing to a range of OutIter, calls F with packs
    // (see datapar_transform_kernel). This is the case for contiguous ranges
    // of the same value type, an output of a type the backend puts into packs,
    // and a function HPX knows or one marked with hpx::simd_safe that gives
    // the output's type, for elements and for packs (see
    // datapar_conversion_applies). Each lane gets what the call with its
    // elements gives, so floating point qualifies as well. x * x on
    // std::uint8_t (an int for elements) runs in the kernel too where the
    // output is std::uint8_t, as the store wraps it as the lanes do (see
    // datapar_wrapping_conversion_applies), and keeps the scalar loop for a
    // wider output, as do the operations the backend has no fast instruction
    // for. The unsequenced policies have loops of their own (see
    // unseq/transform_loop.hpp).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename F,
        typename OutIter, typename Iter, typename... Iters>
    constexpr bool datapar_transform_applies() noexcept
    {
        using policy = std::decay_t<ExPolicy>;
        if constexpr (!hpx::is_vectorpack_execution_policy_v<policy> &&
            !hpx::is_unsequenced_execution_policy_v<policy> &&
            datapar_policy_takes_kernel_v<ExPolicy>)
        {
            using packs = datapar_native_packs_t<ExPolicy>;
            using pack = datapar_reduce_pack_t<Iter, packs>;
            using out_pack = datapar_reduce_pack_t<OutIter, packs>;
            if constexpr (!std::is_void_v<pack> && !std::is_void_v<out_pack> &&
                (std::is_same_v<pack, datapar_reduce_pack_t<Iters, packs>> &&
                    ...))
            {
                using V = std::iter_value_t<Iter>;
                using T = std::iter_value_t<OutIter>;
                using function = std::decay_t<F>;
                // (nested, as the check calls the function with packs)
                if constexpr (std::is_assignable_v<
                                  std::iter_reference_t<OutIter>, T> &&
                    std::is_copy_constructible_v<function> &&
                    datapar_has_fast_operation<function, V,
                        traits::policy_datapar_backend_t<ExPolicy>>())
                {
                    return datapar_conversion_applies<ExPolicy, function, T,
                               pack, Iter, Iters...>() ||
                        datapar_wrapping_conversion_applies<ExPolicy, function,
                            T, pack, Iter, Iters...>();
                }
            }
        }
        return false;
    }

    // The same for a range given by its end.
    template <typename ExPolicy, typename F, typename OutIter, typename Iter,
        typename Sent, typename... Iters>
    constexpr bool datapar_transform_range_applies() noexcept
    {
        if constexpr (std::sized_sentinel_for<Sent, Iter>)
        {
            return datapar_transform_applies<ExPolicy, F, OutIter, Iter,
                Iters...>();
        }
        else
        {
            return false;
        }
    }

    // Stores the results of the calls of F with the count elements from
    // first (and firsts) to dest: four packs at a time, which is faster than
    // one with short ranges, then the packs and the elements left. Each pack
    // is stored before the next is computed: stores in another order than
    // that of the addresses are slower once the output isn't in the L1 cache
    // (gcc reorders those of four packs computed first).
    //
    // Not inlined, as datapar_reduce_kernel: the parallel algorithms inline
    // their parts into large functions, where gcc then stops inlining the
    // operations on the packs.
    HPX_CXX_CORE_EXPORT template <typename Pack, typename F, typename T,
        typename V, typename... Vs>
    HPX_HOST_DEVICE HPX_NOINLINE void datapar_transform_kernel(
        std::size_t const count, F f, T* dest, V* first, Vs*... firsts)
    {
        constexpr std::size_t lanes = traits::vector_pack_size_v<Pack>;

        static_assert(std::is_invocable_v<F&, Pack const&,
                          datapar_pack_for<Pack, Vs> const&...>,
            "a function called with packs (hpx::simd_safe) has to accept "
            "them");

        using result = std::decay_t<decltype(datapar_converted_pack<Pack>(
            f, 0, first, firsts...))>;

        std::size_t i = 0;
        for (/**/; count - i >= 4 * lanes; i += 4 * lanes)
        {
            T* out = dest + i;
            result values0 =
                datapar_converted_pack<Pack>(f, i, first, firsts...);
            traits::vector_pack_store<result, T>::unaligned(values0, out);
            out += lanes;
            result values1 =
                datapar_converted_pack<Pack>(f, i + lanes, first, firsts...);
            traits::vector_pack_store<result, T>::unaligned(values1, out);
            out += lanes;
            result values2 = datapar_converted_pack<Pack>(
                f, i + 2 * lanes, first, firsts...);
            traits::vector_pack_store<result, T>::unaligned(values2, out);
            out += lanes;
            result values3 = datapar_converted_pack<Pack>(
                f, i + 3 * lanes, first, firsts...);
            traits::vector_pack_store<result, T>::unaligned(values3, out);
        }
        for (/**/; count - i >= lanes; i += lanes)
        {
            result values =
                datapar_converted_pack<Pack>(f, i, first, firsts...);
            T* out = dest + i;
            traits::vector_pack_store<result, T>::unaligned(values, out);
        }
        for (/**/; i != count; ++i)
        {
            dest[i] = HPX_INVOKE(f, first[i], firsts[i]...);
        }
    }

    // Runs the kernel for the iterators of a call datapar_transform_applies
    // accepts.
    template <typename ExPolicy, typename F, typename OutIter, typename Iter,
        typename... Iters>
    HPX_HOST_DEVICE HPX_FORCEINLINE void datapar_transform_n(
        std::size_t const count, F const& f, OutIter dest, Iter first,
        Iters... firsts)
    {
        using V = std::iter_value_t<Iter>;
        datapar_transform_kernel<
            datapar_reduce_pack_t<Iter, datapar_native_packs_t<ExPolicy>>>(
            count, datapar_pack_function<V>(f), std::to_address(dest),
            std::to_address(first), std::to_address(firsts)...);
    }

    ///////////////////////////////////////////////////////////////////////////
    // Whether the parts of transform with ExPolicy on a range of Iter (a
    // zip_iterator of the ranges), Iteration their loop body, run the kernel.
    template <typename ExPolicy, typename Iter, typename Iteration>
    inline constexpr bool datapar_transform_iteration_applies_v = false;

    template <typename ExPolicy, typename Iter, typename OutIter, typename P,
        typename F>
    inline constexpr bool datapar_transform_iteration_applies_v<ExPolicy,
        hpx::util::zip_iterator<Iter, OutIter>,
        transform_iteration<P, F, hpx::identity>> =
        datapar_transform_applies<ExPolicy, F, OutIter, Iter>();

    template <typename ExPolicy, typename Iter1, typename Iter2,
        typename OutIter, typename P, typename F>
    inline constexpr bool datapar_transform_iteration_applies_v<ExPolicy,
        hpx::util::zip_iterator<Iter1, Iter2, OutIter>,
        transform_binary_iteration<P, F, hpx::identity, hpx::identity>> =
        datapar_transform_applies<ExPolicy, F, OutIter, Iter1, Iter2>();

    // (see parts_call_with_packs)
    template <typename ExPolicy, typename Iter, typename OutIter, typename F>
        requires(datapar_transform_applies<ExPolicy, F, OutIter, Iter>())
    struct parts_call_with_packs<util::transform_loop_n_ind_t<ExPolicy>, Iter,
        OutIter, F, hpx::identity> : std::true_type
    {
    };

    template <typename ExPolicy, typename Iter1, typename Iter2,
        typename OutIter, typename F>
        requires(
            datapar_transform_applies<ExPolicy, F, OutIter, Iter1, Iter2>())
    struct parts_call_with_packs<util::transform_binary_loop_ind_n_t<ExPolicy>,
        Iter1, Iter2, OutIter, F, hpx::identity, hpx::identity> : std::true_type
    {
    };
}    // namespace hpx::parallel::detail

namespace hpx::parallel::util {

    ///////////////////////////////////////////////////////////////////////////
    // The overloads of the dispatch points for the calls that run the kernel
    // (see datapar_transform_applies). The vectorpack policies have their own
    // (see datapar/transform_loop.hpp).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename IterB,
        typename IterE, typename OutIter, typename F>
        requires(
            hpx::parallel::detail::datapar_transform_range_applies<ExPolicy, F,
                OutIter, IterB, IterE>())
    HPX_HOST_DEVICE HPX_FORCEINLINE util::in_out_result<IterB, OutIter>
    hpx_invoke(hpx::parallel::util::transform_loop_ind_t, ExPolicy&&,
        IterB first, IterE last, OutIter dest, F&& f)
    {
        auto const count = static_cast<std::size_t>(last - first);
        hpx::parallel::detail::datapar_transform_n<ExPolicy>(
            count, f, dest, first);
        return {first + count, dest + count};
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename OutIter, typename F>
        requires(hpx::parallel::detail::datapar_transform_applies<ExPolicy, F,
            OutIter, Iter>())
    HPX_HOST_DEVICE HPX_FORCEINLINE std::pair<Iter, OutIter> hpx_invoke(
        hpx::parallel::util::transform_loop_n_ind_t<ExPolicy>, Iter first,
        std::size_t const count, OutIter dest, F&& f)
    {
        hpx::parallel::detail::datapar_transform_n<ExPolicy>(
            count, f, dest, first);
        return {first + count, dest + count};
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter1B,
        typename InIter1E, typename InIter2, typename OutIter, typename F>
        requires(
            hpx::parallel::detail::datapar_transform_range_applies<ExPolicy, F,
                OutIter, InIter1B, InIter1E, InIter2>())
    HPX_HOST_DEVICE HPX_FORCEINLINE
        util::in_in_out_result<InIter1B, InIter2, OutIter>
        hpx_invoke(hpx::parallel::util::transform_binary_loop_ind_t<ExPolicy>,
            InIter1B first1, InIter1E last1, InIter2 first2, OutIter dest,
            F&& f)
    {
        auto const count = static_cast<std::size_t>(last1 - first1);
        hpx::parallel::detail::datapar_transform_n<ExPolicy>(
            count, f, dest, first1, first2);
        return {first1 + count, first2 + count, dest + count};
    }

    // (stops where the shorter range ends)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter1B,
        typename InIter1E, typename InIter2B, typename InIter2E,
        typename OutIter, typename F>
        requires(
            hpx::parallel::detail::datapar_transform_range_applies<ExPolicy, F,
                OutIter, InIter1B, InIter1E, InIter2B>() &&
            std::sized_sentinel_for<InIter2E, InIter2B>)
    HPX_HOST_DEVICE HPX_FORCEINLINE
        util::in_in_out_result<InIter1B, InIter2B, OutIter>
        hpx_invoke(hpx::parallel::util::transform_binary_loop_ind_t<ExPolicy>,
            InIter1B first1, InIter1E last1, InIter2B first2, InIter2E last2,
            OutIter dest, F&& f)
    {
        auto const count = static_cast<std::size_t>(
            (std::min) (last1 - first1, last2 - first2));
        hpx::parallel::detail::datapar_transform_n<ExPolicy>(
            count, f, dest, first1, first2);
        return {first1 + count, first2 + count, dest + count};
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter1,
        typename InIter2, typename OutIter, typename F>
        requires(hpx::parallel::detail::datapar_transform_applies<ExPolicy, F,
            OutIter, InIter1, InIter2>())
    HPX_HOST_DEVICE HPX_FORCEINLINE hpx::tuple<InIter1, InIter2, OutIter>
    hpx_invoke(hpx::parallel::util::transform_binary_loop_ind_n_t<ExPolicy>,
        InIter1 first1, std::size_t const count, InIter2 first2, OutIter dest,
        F&& f)
    {
        hpx::parallel::detail::datapar_transform_n<ExPolicy>(
            count, f, dest, first1, first2);
        return hpx::make_tuple(first1 + count, first2 + count, dest + count);
    }
}    // namespace hpx::parallel::util

// A call of the function in a part that runs the kernel handles a pack of
// the elements of the first input range, as with the vectorpack policies
// (see policy_elements_per_call). (Not the zip of the ranges: it can't be
// loaded in packs where the input and the output have different numbers of
// lanes, double and float for instance, which the kernel allows.)
template <typename ExPolicy, typename Iter, typename... Iters,
    typename Iteration>
    requires(
        hpx::parallel::detail::datapar_transform_iteration_applies_v<ExPolicy,
            hpx::util::zip_iterator<Iter, Iters...>, Iteration>)
struct hpx::parallel::util::detail::elements_per_call<ExPolicy,
    hpx::util::zip_iterator<Iter, Iters...>, Iteration>
{
    [[nodiscard]] static constexpr std::size_t call(
        Iteration const&, hpx::threads::task_size const size) noexcept
    {
        return hpx::parallel::util::detail::policy_elements_per_call<
            hpx::parallel::detail::datapar_kernel_policy_t<ExPolicy>,
            Iter>::call(size);
    }
};

#endif
