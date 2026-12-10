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

#include <cstddef>
#include <iterator>
#include <type_traits>

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // The datapar kernel of the scans: scans count elements from first into
    // dest, starting with init, and returns init combined with all of them
    // (what the scalar_*_scan_n functions return, the carry for
    // the next part of a parallel scan). Inclusive stores at each position
    // the combination up to and including its element, exclusive the one
    // before it.
    //
    // Whole packs of N lanes, then the remaining elements one by one as packs
    // of one lane (as the datapar loops call the functions). conv is applied
    // to each pack (or element) before it is combined. op is called with
    // packs: it must be associative and commutative (the lanes are combined
    // in another order than the scalar loop's), identity its neutral value.
    // The elements, the packs conv returns and init have the same type T.
    // Inverse is the operation that undoes op exactly (void if there is
    // none).
    //
    // Per pack, the prefix of its lanes p and their combination total don't
    // depend on the carry; the carry goes into the stored values with one op
    // and into the next carry with another, so the chain from one pack to
    // the next is a single op. A pack is loaded before it is stored, so dest
    // may be first (in place).
    HPX_CXX_CORE_EXPORT template <bool Inclusive, typename T, std::size_t N,
        typename Inverse = void>
    struct datapar_scan_n
    {
        using V = traits::vector_pack_type_t<T, N>;
        using V1 = traits::vector_pack_type_t<T, 1>;

        template <typename InIter, typename OutIter, typename Op, typename Conv>
        HPX_HOST_DEVICE HPX_FORCEINLINE static T call(InIter first,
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

                        // the prefix of the lanes and their combination.
                        // Exclusive: the inclusive prefix with each lane
                        // taken out again where the operation has an exact
                        // inverse, else the prefix of the lanes shifted up
                        // by one (one shift more, and the combination needs
                        // the last lane again).
                        constexpr bool from_inclusive =
                            Inclusive || !std::is_void_v<Inverse>;
                        V const q = [&] {
                            if constexpr (from_inclusive)
                            {
                                return traits::vector_pack_inclusive_scan(
                                    v, op, identity);
                            }
                            else
                            {
                                return traits::vector_pack_exclusive_scan(
                                    v, op, identity);
                            }
                        }();
                        V const p = [&] {
                            if constexpr (Inclusive || !from_inclusive)
                            {
                                return q;
                            }
                            else
                            {
                                return V(HPX_INVOKE(Inverse{}, q, v));
                            }
                        }();
                        V const total = [&] {
                            if constexpr (from_inclusive)
                            {
                                return traits::vector_pack_broadcast_last(q);
                            }
                            else
                            {
                                return traits::vector_pack_broadcast_last(
                                    V(HPX_INVOKE(op, q, v)));
                            }
                        }();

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
    };

    ///////////////////////////////////////////////////////////////////////////
    // Whether a scan with ExPolicy of a range of InIter into a range of
    // OutIter, starting with a value of type T, combining with Op the
    // elements converted by Conv, runs the datapar kernel:
    //
    //  - contiguous, datapar compatible (not volatile) ranges whose
    //    elements have the type T, a type the backend puts into packs;
    //  - an operation the kernel knows for T (datapar_scan_operation);
    //  - the vectorpack policies: for every such T, floating point included
    //    (the kernel combines the elements in another order, which changes
    //    the rounding), with an identity conversion or one that takes and
    //    returns packs of T (as the other datapar algorithms call the
    //    user's functions);
    //  - the other policies, where the backend has fast pack operations
    //    (datapar_policy_takes_kernel_v): only for integers (their
    //    operations give the same bits in any order: they wrap modulo 2^n)
    //    and an identity conversion, so the result can't differ from the
    //    scalar loop's.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename OutIter, typename T, typename Op, typename Conv>
    constexpr bool datapar_scan_applies() noexcept
    {
        using policy_type = std::decay_t<ExPolicy>;
        constexpr bool is_vectorpack =
            hpx::is_vectorpack_execution_policy_v<policy_type>;

        if constexpr ((is_vectorpack ||
                          datapar_policy_takes_kernel_v<policy_type>) &&
            hpx::traits::is_contiguous_iterator_v<InIter> &&
            hpx::traits::is_contiguous_iterator_v<OutIter> &&
            !std::is_volatile_v<T>)
        {
            using in_type = std::remove_cv_t<std::iter_value_t<InIter>>;
            using out_type = std::remove_cv_t<std::iter_value_t<OutIter>>;
            if constexpr (std::is_same_v<in_type, T> &&
                std::is_same_v<out_type, T> && datapar_kernel_value_type_v<T> &&
                datapar_scan_operation<std::decay_t<Op>, T>::value &&
                util::detail::iterator_datapar_compatible_v<InIter> &&
                util::detail::iterator_datapar_compatible_v<OutIter>)
            {
                // (nested, the packs are named only for value types the
                // backend puts into packs)
                if constexpr (traits::is_vector_pack_v<
                                  traits::vector_pack_type_t<T, 0>>)
                {
                    if constexpr (datapar_identity_v<Conv>)
                    {
                        return is_vectorpack || std::is_integral_v<T>;
                    }
                    else if constexpr (is_vectorpack)
                    {
                        using V = traits::vector_pack_type_t<T,
                            hpx::execution::policy_traits<
                                policy_type>::num_lanes>;
                        using V1 = traits::vector_pack_type_t<T, 1>;
                        return std::is_invocable_r_v<V, Conv&, V> &&
                            std::is_invocable_r_v<V1, Conv&, V1>;
                    }
                }
            }
        }
        return false;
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
        constexpr std::size_t num_lanes = hpx::execution::policy_traits<
            datapar_kernel_policy_t<ExPolicy>>::num_lanes;

        typename operation::pack_operation pack_op{};
        return datapar_scan_n<Inclusive, T, num_lanes,
            typename operation::inverse_operation>::call(first, count, dest,
            init, pack_op, conv, operation::identity());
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
        return datapar_scan_kernel<ExPolicy, true>(
            first, count, dest, init, op, conv);
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename OutIter, typename Conv, typename T, typename Op>
        requires(datapar_scan_applies<ExPolicy, InIter, OutIter, T, Op,
            std::decay_t<Conv>>())
    HPX_HOST_DEVICE HPX_FORCEINLINE T hpx_invoke(
        sequential_transform_exclusive_scan_n_t<ExPolicy>, InIter first,
        std::size_t count, OutIter dest, Conv&& conv, T init, Op&& op)
    {
        return datapar_scan_kernel<ExPolicy, false>(
            first, count, dest, init, op, conv);
    }

    ///////////////////////////////////////////////////////////////////////////
    // Step 3 of the parallel scans: combines val with each of count elements
    // from dest (*dest = op(val, *dest)), whole packs of N lanes, then the
    // remaining elements as packs of one lane.
    HPX_CXX_CORE_EXPORT template <typename T, std::size_t N>
    struct datapar_scan_update_n
    {
        using V = traits::vector_pack_type_t<T, N>;
        using V1 = traits::vector_pack_type_t<T, 1>;

        template <typename Iter, typename Op>
        HPX_HOST_DEVICE HPX_FORCEINLINE static void call(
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
                datapar_kernel_value_type_v<T> &&
                datapar_scan_operation<std::decay_t<Op>, T>::value &&
                util::detail::iterator_datapar_compatible_v<Iter>)
            {
                return traits::is_vector_pack_v<
                    traits::vector_pack_type_t<T, 0>>;
            }
        }
        return false;
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename T,
        typename Op>
        requires(datapar_scan_update_applies<ExPolicy, Iter, T, Op>())
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_scan_update_n_t<ExPolicy>, Iter dest, std::size_t count,
        T const& val, Op&&)
    {
        using operation = datapar_scan_operation<std::decay_t<Op>, T>;
        constexpr std::size_t num_lanes = hpx::execution::policy_traits<
            datapar_kernel_policy_t<ExPolicy>>::num_lanes;

        typename operation::pack_operation pack_op{};
        datapar_scan_update_n<T, num_lanes>::call(dest, count, val, pack_op);
    }
}    // namespace hpx::parallel::detail

#endif
