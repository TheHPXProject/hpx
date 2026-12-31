//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/parallel/algorithms/detail/scan.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/util/transform_loop.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <type_traits>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // The datapar kernel of the scans: scans count elements from first into
    // dest, starting with init, and returns init combined with all of them
    // (what the scalar_*_scan_n functions return, the carry for
    // the next part of a parallel scan). Inclusive stores at each position
    // the combination up to and including its element, exclusive the one
    // before it.
    //
    // Whole packs (of Packs, see traits::datapar_packs), then the remaining
    // elements one by one as packs of one lane (as the datapar loops call the
    // functions). conv is applied to each pack (or element) before it is
    // combined. With ByElement, conv is called with each element instead (for
    // conversions that don't take packs): a block of elements at a time is
    // converted into dest, and the block is then scanned in place. (Lanes
    // written one at a time and loaded right away as a pack would wait for the
    // stores to reach the cache; a block written before it is loaded doesn't.)
    // op is called with packs: it must be associative and commutative (the
    // lanes are combined in another order than the scalar loop's), identity its
    // neutral value. The elements (unless ByElement), the values conv returns
    // and init have the same type T. Inverse is the operation that undoes op
    // exactly (void if there is none).
    //
    // Per pack, the prefix of its lanes p and their combination total don't
    // depend on the carry; the carry goes into the stored values with one op
    // and into the next carry with another, so the chain from one pack to
    // the next is a single op. A pack is loaded before it is stored, so dest
    // may be first (in place).
    HPX_CXX_CORE_EXPORT template <bool Inclusive, typename T, typename Packs,
        typename Inverse = void, bool ByElement = false>
    struct datapar_scan_n
    {
        using V = traits::datapar_pack_t<Packs, T>;
        using V1 = traits::datapar_pack_t<Packs, T, 1>;

        // The prefix of the lanes of a pack and their combination. Exclusive:
        // the inclusive prefix with each lane taken out again where the
        // operation has an exact inverse, else the prefix of the lanes shifted
        // up by one (one shift more, and the combination needs the last lane
        // again). (Functions, not lambdas called in place: the compiler may
        // leave those out of line in a large translation unit, a call per
        // pack.)
        static constexpr bool from_inclusive =
            Inclusive || !std::is_void_v<Inverse>;

        template <typename Op>
        HPX_HOST_DEVICE HPX_FORCEINLINE static V prefix(
            V const& v, Op& op, T const& identity)
        {
            if constexpr (from_inclusive)
            {
                return traits::vector_pack_inclusive_scan(v, op, identity);
            }
            else
            {
                return traits::vector_pack_exclusive_scan(v, op, identity);
            }
        }

        HPX_HOST_DEVICE HPX_FORCEINLINE static V lanes(V const& q, V const& v)
        {
            if constexpr (Inclusive || !from_inclusive)
            {
                return q;
            }
            else
            {
                return V(HPX_INVOKE(Inverse{}, q, v));
            }
        }

        template <typename Op>
        HPX_HOST_DEVICE HPX_FORCEINLINE static V combination(
            V const& q, V const& v, Op& op)
        {
            if constexpr (from_inclusive)
            {
                return traits::vector_pack_broadcast_last(q);
            }
            else
            {
                return traits::vector_pack_broadcast_last(
                    V(HPX_INVOKE(op, q, v)));
            }
        }

        template <typename InIter, typename OutIter, typename Op, typename Conv>
        HPX_HOST_DEVICE HPX_FORCEINLINE static T call_elements(InIter first,
            std::size_t count, OutIter dest, T init, Op& op, Conv& conv,
            T const& identity)
        {
            constexpr std::size_t size = traits::vector_pack_size_v<V>;
            // blocks of 64 packs (2 KB with 32-byte packs)
            constexpr std::size_t block_size = 64 * size;
            while (count != 0)
            {
                std::size_t const n = (std::min) (count, block_size);
                // (a policy without packs: conv takes elements)
                first =
                    util::transform_loop_n<hpx::execution::sequenced_policy>(
                        first, n, dest,
                        [&conv](
                            InIter const& it) { return HPX_INVOKE(conv, *it); })
                        .first;
                init = datapar_scan_n<Inclusive, T, Packs, Inverse>::call(
                    dest, n, dest, init, op, hpx::identity_v, identity);
                std::advance(dest, n);
                count -= n;
            }
            return init;
        }

        template <typename InIter, typename OutIter, typename Op, typename Conv>
        // (flattened: the pack operations of the backend are inlined into
        // the loop, see HPX_FLATTEN)
        HPX_HOST_DEVICE HPX_FLATTEN static T call_packs(InIter first,
            std::size_t count, OutIter dest, T init, Op& op, Conv& conv,
            T const& identity)
        {
            constexpr std::size_t size = traits::vector_pack_size_v<V>;
            if constexpr (size != 1)
            {
                if (count >= size)
                {
                    V carry(init);
                    for (/* */; count >= size; count -= size)
                    {
                        V const v(HPX_INVOKE(conv,
                            V(traits::vector_pack_load<V, T>::unaligned(
                                first))));

                        V const q = prefix(v, op, identity);
                        V const p = lanes(q, v);
                        V const total = combination(q, v, op);

                        // (the stores take the pack by reference)
                        V result(HPX_INVOKE(op, carry, p));
                        traits::vector_pack_store<V, T>::unaligned(
                            result, dest);
                        carry = V(HPX_INVOKE(op, carry, total));

                        std::advance(first, size);
                        std::advance(dest, size);
                    }
                    init = static_cast<T>(traits::get(carry, 0));
                }
            }

            V1 acc(init);
            for (/* */; count != 0; --count)
            {
                V1 const x(HPX_INVOKE(conv,
                    V1(traits::vector_pack_load<V1, T>::unaligned(first))));
                if constexpr (Inclusive)
                {
                    acc = V1(HPX_INVOKE(op, acc, x));
                    traits::vector_pack_store<V1, T>::unaligned(acc, dest);
                }
                else
                {
                    traits::vector_pack_store<V1, T>::unaligned(acc, dest);
                    acc = V1(HPX_INVOKE(op, acc, x));
                }
                ++first;
                ++dest;
            }
            return static_cast<T>(traits::get(acc, 0));
        }

        template <typename InIter, typename OutIter, typename Op, typename Conv>
        HPX_HOST_DEVICE HPX_FORCEINLINE static T call(InIter first,
            std::size_t count, OutIter dest, T init, Op& op, Conv& conv,
            T const& identity)
        {
            if constexpr (ByElement)
            {
                return call_elements(
                    first, count, dest, init, op, conv, identity);
            }
            else
            {
                return call_packs(first, count, dest, init, op, conv, identity);
            }
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // How the datapar kernel of the scans applies the conversion of a scan,
    // if it runs (see datapar_scan_conversion).
    HPX_CXX_CORE_EXPORT enum class datapar_scan_conversion_kind {
        none,       // the kernel doesn't run
        packs,      // conv is called with packs (or is the identity)
        elements    // conv is called with each element
    };

    // How a scan with ExPolicy of a range of InIter into a range of OutIter,
    // starting with a value of type T, combining with Op the elements
    // converted by Conv, runs the datapar kernel, if it does:
    //
    //  - a contiguous, datapar compatible (not volatile) range of elements of
    //    type T for the results, a type the backend puts into packs;
    //  - an operation the kernel knows for T (datapar_scan_operation);
    //  - the vectorpack policies: for every such T, floating point included
    //    (the kernel combines the elements in another order, which changes
    //    the rounding). An identity conversion, or one that takes and returns
    //    packs of T (as the other datapar algorithms call the user's
    //    functions), gets packs loaded from a contiguous range of elements of
    //    type T; another conversion that returns T is called with each
    //    element of any range, and its results are scanned as packs;
    //  - the other policies, where the backend has fast pack operations
    //    (datapar_policy_takes_kernel_v): only for integers (their operations
    //    give the same bits in any order: they wrap modulo 2^n), so the
    //    result can't differ from the scalar loop's. The identity conversion
    //    and conversions marked with hpx::simd_safe (which promises that they
    //    may be called with packs) get packs, as above; any other conversion
    //    that returns T is called with each element, as in the scalar loop.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename OutIter, typename T, typename Op, typename Conv>
    constexpr datapar_scan_conversion_kind datapar_scan_conversion() noexcept
    {
        using policy_type = std::decay_t<ExPolicy>;
        constexpr bool is_vectorpack =
            hpx::is_vectorpack_execution_policy_v<policy_type>;

        if constexpr ((is_vectorpack ||
                          datapar_policy_takes_kernel_v<policy_type>) &&
            hpx::traits::is_contiguous_iterator_v<OutIter> &&
            !std::is_volatile_v<T>)
        {
            using in_type = std::remove_cv_t<std::iter_value_t<InIter>>;
            using out_type = std::remove_cv_t<std::iter_value_t<OutIter>>;
            constexpr bool loads_packs = std::is_same_v<in_type, T> &&
                hpx::traits::is_contiguous_iterator_v<InIter> &&
                util::detail::iterator_datapar_compatible_v<InIter,
                    traits::policy_datapar_backend_t<policy_type>>;

            if constexpr (std::is_same_v<out_type, T> &&
                datapar_kernel_value_type_v<T,
                    traits::policy_datapar_backend_t<policy_type>> &&
                datapar_scan_operation<std::decay_t<Op>, T>::value &&
                util::detail::iterator_datapar_compatible_v<OutIter,
                    traits::policy_datapar_backend_t<policy_type>> &&
                (is_vectorpack || std::is_integral_v<T>) )
            {
                // (nested, the packs are named only for value types the
                // backend puts into packs)
                if constexpr (traits::is_vector_pack_v<traits::datapar_pack_t<
                                  datapar_native_packs_t<policy_type>, T>>)
                {
                    using packs = datapar_kernel_packs_t<policy_type>;
                    using V = traits::datapar_pack_t<packs, T>;
                    using V1 = traits::datapar_pack_t<packs, T, 1>;

                    // integers in packs of fewer than 4 lanes stay with the
                    // scalar loop: the carry adds one pack per step, which
                    // takes 2 elements no faster than the scalar adds (x86)
                    // or slower (Arm, whose vector adds take 2 cycles)
                    if constexpr (std::is_integral_v<T> &&
                        traits::vector_pack_size_v<V> < 4)
                    {
                        return datapar_scan_conversion_kind::none;
                    }
                    else if constexpr (datapar_identity_v<Conv>)
                    {
                        if constexpr (loads_packs)
                        {
                            return datapar_scan_conversion_kind::packs;
                        }
                    }
                    else
                    {
                        // (asks whether conv takes packs only where it may be
                        // called with them: deducing the result of a generic
                        // function for packs can fail to compile)
                        constexpr bool takes_packs = [] {
                            if constexpr ((is_vectorpack ||
                                              hpx::traits::is_simd_safe_v<Conv,
                                                  in_type>) &&
                                loads_packs)
                            {
                                return std::is_invocable_r_v<V, Conv&, V> &&
                                    std::is_invocable_r_v<V1, Conv&, V1>;
                            }
                            else
                            {
                                return false;
                            }
                        }();

                        if constexpr (takes_packs)
                        {
                            return datapar_scan_conversion_kind::packs;
                        }
                        else if constexpr (std::is_invocable_v<Conv&,
                                               std::iter_reference_t<InIter>>)
                        {
                            if constexpr (
                                std::is_same_v<
                                    std::remove_cvref_t<std::invoke_result_t<
                                        Conv&, std::iter_reference_t<InIter>>>,
                                    T>)
                            {
                                return datapar_scan_conversion_kind::elements;
                            }
                        }
                    }
                }
            }
        }
        return datapar_scan_conversion_kind::none;
    }

    // Whether a scan runs the datapar kernel (see datapar_scan_conversion).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename OutIter, typename T, typename Op, typename Conv>
    constexpr bool datapar_scan_applies() noexcept
    {
        return datapar_scan_conversion<ExPolicy, InIter, OutIter, T, Op,
                   Conv>() != datapar_scan_conversion_kind::none;
    }

    // The scans that datapar_scan_applies accepts run the kernel with the
    // lanes of datapar_kernel_policy_t<ExPolicy> (the policy itself for the
    // vectorpack policies) and the pack operation of Op.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, bool Inclusive,
        typename InIter, typename OutIter, typename T, typename Op,
        typename Conv>
    HPX_HOST_DEVICE HPX_FORCEINLINE T datapar_scan_kernel(InIter first,
        std::size_t count, OutIter dest, T init, Op&&, Conv&& conv)
    {
        using operation = datapar_scan_operation<std::decay_t<Op>, T>;
        using packs = datapar_kernel_packs_t<ExPolicy>;

        constexpr bool by_element =
            datapar_scan_conversion<ExPolicy, InIter, OutIter, T, Op,
                std::decay_t<Conv>>() == datapar_scan_conversion_kind::elements;

        typename operation::pack_operation pack_op{};
        return datapar_scan_n<Inclusive, T, packs,
            typename operation::inverse_operation, by_element>::call(first,
            count, dest, init, pack_op, conv, operation::identity());
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename OutIter, typename T, typename Op>
        requires(datapar_scan_applies<ExPolicy, InIter, OutIter, T, Op,
            hpx::identity>())
    HPX_HOST_DEVICE HPX_FORCEINLINE T hpx_invoke(
        sequential_inclusive_scan_n_t<ExPolicy>, InIter first,
        std::size_t count, OutIter dest, T init, Op&& op)
    {
        return datapar_scan_kernel<ExPolicy, true>(
            first, count, dest, init, op, hpx::identity{});
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename OutIter, typename T, typename Op>
        requires(datapar_scan_applies<ExPolicy, InIter, OutIter, T, Op,
            hpx::identity>())
    HPX_HOST_DEVICE HPX_FORCEINLINE T hpx_invoke(
        sequential_exclusive_scan_n_t<ExPolicy>, InIter first,
        std::size_t count, OutIter dest, T init, Op&& op)
    {
        return datapar_scan_kernel<ExPolicy, false>(
            first, count, dest, init, op, hpx::identity{});
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename OutIter, typename Conv, typename T, typename Op>
        requires(datapar_scan_applies<ExPolicy, InIter, OutIter, T, Op,
            std::decay_t<Conv>>())
    HPX_HOST_DEVICE HPX_FORCEINLINE T hpx_invoke(
        sequential_transform_inclusive_scan_n_t<ExPolicy>, InIter first,
        std::size_t count, OutIter dest, Conv&& conv, T init, Op&& op)
    {
        return datapar_scan_kernel<ExPolicy, true>(first, count, dest, init, op,
            hpx::traits::identity_projection_for(conv));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename OutIter, typename Conv, typename T, typename Op>
        requires(datapar_scan_applies<ExPolicy, InIter, OutIter, T, Op,
            std::decay_t<Conv>>())
    HPX_HOST_DEVICE HPX_FORCEINLINE T hpx_invoke(
        sequential_transform_exclusive_scan_n_t<ExPolicy>, InIter first,
        std::size_t count, OutIter dest, Conv&& conv, T init, Op&& op)
    {
        return datapar_scan_kernel<ExPolicy, false>(first, count, dest, init,
            op, hpx::traits::identity_projection_for(conv));
    }

    // (see parts_call_with_packs) The operation of a scan is one HPX knows,
    // only the conversion can be a function of the user. The kernel may call it
    // with the elements (see datapar_scan_conversion_kind).
    template <typename ExPolicy, typename InIter, typename OutIter, typename T,
        typename Op, typename Conv>
        requires(
            datapar_scan_conversion<ExPolicy, InIter, OutIter, T, Op, Conv>() ==
            datapar_scan_conversion_kind::packs)
    struct parts_call_with_packs<
        sequential_transform_inclusive_scan_n_t<ExPolicy>, InIter, OutIter, T,
        Op, Conv> : std::true_type
    {
    };

    template <typename ExPolicy, typename InIter, typename OutIter, typename T,
        typename Op, typename Conv>
        requires(
            datapar_scan_conversion<ExPolicy, InIter, OutIter, T, Op, Conv>() ==
            datapar_scan_conversion_kind::packs)
    struct parts_call_with_packs<
        sequential_transform_exclusive_scan_n_t<ExPolicy>, InIter, OutIter, T,
        Op, Conv> : std::true_type
    {
    };

    ///////////////////////////////////////////////////////////////////////////
    // Step 3 of the parallel scans: combines val with each of count elements
    // from dest (*dest = op(val, *dest)), whole packs of Packs, then the
    // remaining elements as packs of one lane.
    HPX_CXX_CORE_EXPORT template <typename T, typename Packs>
    struct datapar_scan_update_n
    {
        using V = traits::datapar_pack_t<Packs, T>;
        using V1 = traits::datapar_pack_t<Packs, T, 1>;

        // (flattened, as datapar_scan_n::call_packs)
        template <typename Iter, typename Op>
        HPX_HOST_DEVICE HPX_FLATTEN static void call(
            Iter dest, std::size_t count, T const& val, Op& op)
        {
            constexpr std::size_t size = traits::vector_pack_size_v<V>;
            if constexpr (size != 1)
            {
                if (count >= size)
                {
                    V const v(val);
                    for (/* */; count >= size; count -= size)
                    {
                        V result(HPX_INVOKE(op, v,
                            V(traits::vector_pack_load<V, T>::unaligned(
                                dest))));
                        traits::vector_pack_store<V, T>::unaligned(
                            result, dest);
                        std::advance(dest, size);
                    }
                }
            }

            V1 const v1(val);
            for (/* */; count != 0; --count)
            {
                V1 result(HPX_INVOKE(op, v1,
                    V1(traits::vector_pack_load<V1, T>::unaligned(dest))));
                traits::vector_pack_store<V1, T>::unaligned(result, dest);
                ++dest;
            }
        }
    };

    // Whether step 3 with ExPolicy of a range of Iter, combining with Op a
    // value of type T, runs the datapar kernel: as datapar_scan_applies, but
    // for floating point too with every policy that takes the kernel (each
    // element is combined with the value once, as in the scalar loop: the
    // results are the same).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename T,
        typename Op>
    constexpr bool datapar_scan_update_applies() noexcept
    {
        using policy_type = std::decay_t<ExPolicy>;
        if constexpr ((hpx::is_vectorpack_execution_policy_v<policy_type> ||
                          datapar_policy_takes_kernel_v<policy_type>) &&
            hpx::traits::is_contiguous_iterator_v<Iter> &&
            !std::is_volatile_v<T>)
        {
            using value_type = std::remove_cv_t<std::iter_value_t<Iter>>;
            if constexpr (std::is_same_v<value_type, T> &&
                datapar_kernel_value_type_v<T,
                    traits::policy_datapar_backend_t<policy_type>> &&
                datapar_scan_operation<std::decay_t<Op>, T>::value &&
                util::detail::iterator_datapar_compatible_v<Iter,
                    traits::policy_datapar_backend_t<policy_type>>)
            {
                return traits::is_vector_pack_v<traits::datapar_pack_t<
                    datapar_native_packs_t<policy_type>, T>>;
            }
        }
        return false;
    }

    // The vectorpack policies run the default implementation without packs
    // where the kernel doesn't apply (its loop's body takes elements).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename T,
        typename Op>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_scan_update_applies<ExPolicy, Iter, T, Op>())
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_scan_update_n_t<ExPolicy>, Iter dest, std::size_t count,
        T const& val, Op&& op)
    {
        if constexpr (datapar_scan_update_applies<ExPolicy, Iter, T, Op>())
        {
            using operation = datapar_scan_operation<std::decay_t<Op>, T>;
            typename operation::pack_operation pack_op{};
            datapar_scan_update_n<T, datapar_kernel_packs_t<ExPolicy>>::call(
                dest, count, val, pack_op);
        }
        else
        {
            sequential_scan_update_n<decltype(ExPolicy::to_non_simd())>(
                dest, count, val, HPX_FORWARD(Op, op));
        }
    }
}    // namespace hpx::parallel::detail

#endif
