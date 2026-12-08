//  Copyright (c) 2022 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/replace.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/datapar/handle_local_exceptions.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/datapar/loop.hpp>
#include <hpx/parallel/datapar/transform_loop.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/detail/transfer_task_size.hpp>
#include <hpx/parallel/util/foreach_partitioner.hpp>
#include <hpx/parallel/util/result_types.hpp>
#include <hpx/parallel/util/zip_iterator.hpp>

#include <cstddef>
#include <iterator>
#include <type_traits>
#include <utility>

namespace hpx { namespace parallel { namespace detail {

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_replace
    {
        template <typename InIter, typename T1, typename T2, typename Proj>
        HPX_HOST_DEVICE HPX_FORCEINLINE static auto call(
            [[maybe_unused]] ExPolicy&& policy, InIter first, InIter last,
            T1 const& old_value, T2 const& new_value, Proj&& proj)
        {
            if constexpr (hpx::is_sequenced_execution_policy_v<ExPolicy>)
            {
                return util::loop_ind<ExPolicy>(
                    first, last, [old_value, new_value, &proj](auto&& v) {
                        using var_type = std::decay_t<decltype(v)>;
                        traits::mask_assign(
                            HPX_INVOKE(proj, v) == var_type(old_value), v,
                            var_type(new_value));
                    });
            }
            else
            {
                return for_each_n<InIter>().call(
                    HPX_FORWARD(ExPolicy, policy), first,
                    detail::distance(first, last),
                    [old_value, new_value, proj = HPX_FORWARD(Proj, proj)](
                        auto& v) -> void {
                        using var_type = std::decay_t<decltype(v)>;
                        traits::mask_assign(
                            HPX_INVOKE(proj, v) == var_type(old_value), v,
                            var_type(new_value));
                    },
                    hpx::identity_v);
            }
        }
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename T1, typename T2, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE auto hpx_invoke(
        sequential_replace_t<ExPolicy>, ExPolicy&& policy, InIter first,
        InIter last, T1 const& old_value, T2 const& new_value, Proj&& proj)
    {
        if constexpr (hpx::parallel::util::detail::iterator_datapar_compatible<
                          InIter>::value)
        {
            return datapar_replace<ExPolicy>::call(
                HPX_FORWARD(ExPolicy, policy), first, last, old_value,
                new_value, HPX_FORWARD(Proj, proj));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_replace<base_policy_type>(
                hpx::execution::experimental::to_non_simd(policy), first, last,
                old_value, new_value, HPX_FORWARD(Proj, proj));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    ///////////////////////////////////////////////////////////////////////////
    // The old value of the predicate replace passes to replace_if
    // (compare_to<V>, see hpx::replace and hpx::ranges::replace), void for
    // other predicates.
    template <typename F>
    struct datapar_replace_old_value_type
    {
        using type = void;
    };

    template <typename V>
    struct datapar_replace_old_value_type<compare_to<V>>
    {
        using type = V;
    };

    // The size of an element in the parallel datapar kernels of replace_if
    // and replace_copy_if. For a predicate that costs about the bytes of its
    // arguments (compare_to of replace and replace_copy, a comparison bound
    // to a value, see traits::is_memory_bound_builtin_operation) on elements
    // of builtin types, it is the run time of reading and writing the bytes
    // of an element (see memory_task_size), as for a copy: the kernels load
    // every element and store every element (whole packs), and compare
    // without a branch. replace_if writes the element it reads (InPlace),
    // so an iteration touches the bytes of one element only (its footprint,
    // see memory_task_size). Otherwise it is the size of the predicate
    // called with an element.
    template <bool InPlace, typename InIter, typename F, typename Proj>
    [[nodiscard]] hpx::threads::task_size_and_time datapar_replace_task_size(
        F const& f, InIter const& first) noexcept
    {
        using value_type = std::iter_value_t<InIter>;
        if constexpr (hpx::traits::is_memory_bound_builtin_operation<
                          std::decay_t<F>>::value &&
            datapar_identity_v<Proj> &&
            hpx::traits::detail::builtin_operand<value_type>)
        {
            return util::detail::memory_task_size(2 * sizeof(value_type),
                InPlace ? sizeof(value_type) : std::size_t(0));
        }
        else
        {
            return task_size_of_iteration<task_size_argument_t<InIter, Proj>>(
                f, first);
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_replace_if
    {
        template <typename InIter, typename Sent, typename F, typename T,
            typename Proj>
        HPX_HOST_DEVICE HPX_FORCEINLINE static auto call(
            [[maybe_unused]] ExPolicy&& policy, InIter first, Sent last, F&& f,
            T const& new_value, Proj&& proj)
        {
            if constexpr (hpx::is_sequenced_execution_policy_v<ExPolicy>)
            {
                return util::loop_ind<ExPolicy>(
                    first, last, [&f, new_value, &proj](auto&& v) {
                        using var_type = std::decay_t<decltype(v)>;
                        traits::mask_assign(HPX_INVOKE(f, HPX_INVOKE(proj, v)),
                            v, var_type(new_value));
                    });
            }
            else
            {
                // (see datapar_replace_task_size)
                auto const size =
                    datapar_replace_task_size<true, InIter, F, Proj>(f, first);

                return for_each_n<InIter>().call(HPX_FORWARD(ExPolicy, policy),
                    first, detail::distance(first, last),
                    hpx::threads::detail::with_task_size(
                        [new_value, f = HPX_FORWARD(F, f),
                            proj = HPX_FORWARD(Proj, proj)](
                            auto& v) mutable -> void {
                            using var_type = std::decay_t<decltype(v)>;
                            traits::mask_assign(
                                HPX_INVOKE(f, (HPX_INVOKE(proj, v))), v,
                                var_type(new_value));
                        },
                        size),
                    hpx::identity_v);
            }
        }
    };

    // Whether replace_if called with ExPolicy, one of the policies other
    // than the vectorpack ones, on a range of InIter runs the datapar kernel
    // with datapar_kernel_policy_t<ExPolicy>, comparing and storing packs of
    // the element type. This is the case where the backend has fast pack
    // operations (datapar_policy_takes_kernel_v), for contiguous ranges of
    // known size of value types it puts into packs
    // (datapar_kernel_value_type_v) that aren't volatile, an identity
    // projection, a new value the assignment converts as a static_cast does,
    // and a predicate known to compare the elements with a value as the
    // kernel compares the lanes:
    //  - the predicate of replace (compare_to), with an old value of the
    //    element type or, for integral elements, of an integral type
    //    (checked at run time, see datapar_replace_old_value), or
    //  - a comparison bound to a value (datapar_bound_comparison_v, for
    //    instance hpx::bind_front(std::less<>(), value) with a value of the
    //    element type or hpx::bind_back(std::equal_to<T>(), value) with the
    //    element type T) whose predicate for packs accepts them.
    // Other predicates keep the element-wise loop: what they do with packs
    // can't be known. The kernel stores whole packs, the elements that don't
    // change with their own value, as it does for the vectorpack policies.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename Sent, typename F, typename T, typename Proj>
    constexpr bool datapar_replace_applies() noexcept
    {
        if constexpr (!hpx::is_vectorpack_execution_policy_v<
                          std::decay_t<ExPolicy>> &&
            datapar_policy_takes_kernel_v<ExPolicy> &&
            hpx::traits::is_contiguous_iterator_v<InIter> &&
            std::sized_sentinel_for<Sent, InIter>)
        {
            using value_type = std::iter_value_t<InIter>;
            using old_type =
                typename datapar_replace_old_value_type<std::decay_t<F>>::type;
            using new_type = std::remove_cvref_t<T>;
            if constexpr (!std::is_volatile_v<std::remove_reference_t<
                              std::iter_reference_t<InIter>>> &&
                datapar_kernel_value_type_v<value_type> &&
                datapar_identity_v<Proj> &&
                (std::is_arithmetic_v<new_type> ||
                    std::is_same_v<new_type, value_type>) )
            {
                // (nested, the packs are named only for value types the
                // backend puts into packs)
                if constexpr (traits::is_vector_pack_v<
                                  traits::vector_pack_type_t<value_type, 0>>)
                {
                    using pack_type = traits::vector_pack_type_t<value_type,
                        hpx::execution::policy_traits<
                            datapar_kernel_policy_t<ExPolicy>>::num_lanes>;
                    if constexpr (!std::is_void_v<old_type>)
                    {
                        return (std::is_same_v<old_type, value_type> ||
                                   (std::is_integral_v<old_type> &&
                                       std::is_integral_v<value_type>) ) &&
                            util::detail::iterator_datapar_compatible_v<InIter>;
                    }
                    else if constexpr (datapar_bound_comparison_v<F,
                                           value_type>)
                    {
                        return datapar_unary_pack_predicate<
                                   datapar_bound_pack_predicate_t<F,
                                       value_type>,
                                   pack_type> &&
                            util::detail::iterator_datapar_compatible_v<InIter>;
                    }
                }
            }
        }
        return false;
    }

    // Whether the old value of a replace that datapar_replace_applies admits
    // compares with the elements of type T as its conversion to T does:
    // always for an old value of type T. An integral old value is compared
    // with integral elements in their common type, into which the elements
    // convert one to one; an element is equal to it exactly where it is
    // equal to the old value converted to T, if converting that back gives
    // the old value. Otherwise no element is equal to it.
    template <typename T, typename V>
    constexpr bool datapar_replace_old_value(V const& old_value) noexcept
    {
        if constexpr (std::is_same_v<V, T>)
        {
            return true;
        }
        else
        {
            return static_cast<V>(static_cast<T>(old_value)) == old_value;
        }
    }

    // Whether a vectorpack policy compares an old value of type V with
    // elements of type T only after converting it to T: for integral values
    // of another type, which the packs of T would convert (and truncate) on
    // their own.
    template <typename V, typename T, typename Proj>
    inline constexpr bool datapar_replace_converts_old_value_v =
        !std::is_void_v<V> && !std::is_same_v<V, T> && std::is_integral_v<V> &&
        std::is_integral_v<T> && datapar_identity_v<Proj>;

    // The vectorpack policies take the kernel where the iterator allows it,
    // the others where datapar_replace_applies accepts the call (replace),
    // with datapar_kernel_policy_t<ExPolicy> and the values converted to the
    // element type.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename Sent, typename F, typename T, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_replace_applies<ExPolicy, InIter, Sent, F, T, Proj>())
    HPX_HOST_DEVICE HPX_FORCEINLINE auto hpx_invoke(
        sequential_replace_if_t<ExPolicy>, ExPolicy&& policy, InIter first,
        Sent last, F&& f, T const& new_value, Proj&& proj)
    {
        if constexpr (!hpx::is_vectorpack_execution_policy_v<
                          std::decay_t<ExPolicy>>)
        {
            using value_type = std::iter_value_t<InIter>;
            InIter end = std::ranges::next(first, last);
            if constexpr (!std::is_void_v<
                              typename datapar_replace_old_value_type<
                                  std::decay_t<F>>::type>)
            {
                if (!datapar_replace_old_value<value_type>(f.value_))
                {
                    // no element is equal to the old value
                    return util::detail::algorithm_result<
                        datapar_kernel_policy_t<ExPolicy>,
                        InIter>::get(HPX_MOVE(end));
                }
                return datapar_replace_if<datapar_kernel_policy_t<ExPolicy>>::
                    call(hpx::execution::experimental::to_simd(policy), first,
                        end,
                        compare_to<value_type>(
                            static_cast<value_type>(f.value_)),
                        static_cast<value_type>(new_value),
                        HPX_FORWARD(Proj, proj));
            }
            else
            {
                // a comparison bound to a value (see
                // datapar_bound_comparison)
                return datapar_replace_if<datapar_kernel_policy_t<ExPolicy>>::
                    call(hpx::execution::experimental::to_simd(policy), first,
                        end,
                        datapar_bound_comparison<std::decay_t<F>,
                            value_type>::pack_predicate(HPX_FORWARD(F, f)),
                        static_cast<value_type>(new_value),
                        HPX_FORWARD(Proj, proj));
            }
        }
        else if constexpr (hpx::parallel::util::detail::
                               iterator_datapar_compatible<InIter>::value)
        {
            using value_type = std::iter_value_t<InIter>;
            if constexpr (datapar_replace_converts_old_value_v<
                              typename datapar_replace_old_value_type<
                                  std::decay_t<F>>::type,
                              value_type, Proj>)
            {
                if (!datapar_replace_old_value<value_type>(f.value_))
                {
                    // no element is equal to the old value
                    return util::detail::algorithm_result<ExPolicy,
                        InIter>::get(std::ranges::next(first, last));
                }
                return datapar_replace_if<ExPolicy>::call(
                    HPX_FORWARD(ExPolicy, policy), first, last,
                    compare_to<value_type>(static_cast<value_type>(f.value_)),
                    new_value, HPX_FORWARD(Proj, proj));
            }
            else if constexpr (datapar_bound_comparison_v<F, value_type> &&
                datapar_identity_v<Proj>)
            {
                // a comparison bound to a value (see
                // datapar_bound_comparison)
                return datapar_replace_if<ExPolicy>::call(
                    HPX_FORWARD(ExPolicy, policy), first, last,
                    datapar_bound_comparison<std::decay_t<F>,
                        value_type>::pack_predicate(HPX_FORWARD(F, f)),
                    new_value, HPX_FORWARD(Proj, proj));
            }
            else
            {
                return datapar_replace_if<ExPolicy>::call(
                    HPX_FORWARD(ExPolicy, policy), first, last,
                    HPX_FORWARD(F, f), new_value, HPX_FORWARD(Proj, proj));
            }
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_replace_if<base_policy_type>(
                hpx::execution::experimental::to_non_simd(policy), first, last,
                HPX_FORWARD(F, f), new_value, HPX_FORWARD(Proj, proj));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_replace_copy
    {
        template <typename InIter, typename Sent, typename OutIter, typename T,
            typename Proj>
        HPX_HOST_DEVICE HPX_FORCEINLINE static auto call(ExPolicy&& policy,
            InIter first, Sent sent, OutIter dest, T const& old_value,
            T const& new_value, Proj&& proj)
        {
            if constexpr (hpx::is_sequenced_execution_policy_v<ExPolicy>)
            {
                return util::detail::get_in_out_result(
                    util::loop_n_ind<ExPolicy>(
                        hpx::util::zip_iterator(first, dest),
                        detail::distance(first, sent),
                        [old_value, new_value, proj = HPX_FORWARD(Proj, proj)](
                            auto& v) {
                            using var_type = std::decay_t<decltype(get<0>(v))>;
                            get<1>(v) =
                                traits::choose(HPX_INVOKE(proj, get<0>(v)) ==
                                        var_type(old_value),
                                    var_type(new_value), get<0>(v));
                        }));
            }
            else
            {
                typedef hpx::util::zip_iterator<InIter, OutIter> zip_iterator;

                return util::detail::get_in_out_result(
                    for_each_n<zip_iterator>().call(
                        HPX_FORWARD(ExPolicy, policy),
                        hpx::util::zip_iterator(first, dest),
                        detail::distance(first, sent),
                        [old_value, new_value, proj = HPX_FORWARD(Proj, proj)](
                            auto& v) -> void {
                            using hpx::get;
                            using var_type = std::decay_t<decltype(get<0>(v))>;
                            get<1>(v) =
                                traits::choose(HPX_INVOKE(proj, get<0>(v)) ==
                                        var_type(old_value),
                                    var_type(new_value), get<0>(v));
                        },
                        hpx::identity_v));
            }
        }
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename Sent, typename OutIter, typename T, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE auto hpx_invoke(
        sequential_replace_copy_t<ExPolicy>, ExPolicy&& policy, InIter first,
        Sent sent, OutIter dest, T const& old_value, T const& new_value,
        Proj&& proj)
    {
        if constexpr (hpx::parallel::util::detail::iterator_datapar_compatible<
                          InIter>::value)
        {
            return datapar_replace_copy<ExPolicy>::call(
                HPX_FORWARD(ExPolicy, policy), first, sent, dest, old_value,
                new_value, HPX_FORWARD(Proj, proj));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_replace_copy<base_policy_type>(
                hpx::execution::experimental::to_non_simd(policy), first, sent,
                dest, old_value, new_value, HPX_FORWARD(Proj, proj));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // The packs of the input are loaded and the replaced packs stored to the
    // output only (util::transform_loop_n_ind): a zipped loop would store
    // the input packs back as well where the input can be assigned to.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_replace_copy_if
    {
        template <typename F, typename T, typename Proj>
        static auto replacement(F&& f, T const& new_value, Proj&& proj)
        {
            return [new_value, f = HPX_FORWARD(F, f),
                       proj = HPX_FORWARD(Proj, proj)](auto const& v) mutable {
                using var_type = std::decay_t<decltype(v)>;
                return traits::choose(
                    HPX_INVOKE(f, HPX_INVOKE(proj, v)), var_type(new_value), v);
            };
        }

        template <typename InIter, typename Sent, typename OutIter, typename F,
            typename T, typename Proj>
        HPX_HOST_DEVICE HPX_FORCEINLINE static auto call(ExPolicy&& policy,
            InIter first, Sent last, OutIter dest, F&& f, T const& new_value,
            Proj&& proj)
        {
            using policy_type = std::decay_t<ExPolicy>;

            if constexpr (hpx::is_sequenced_execution_policy_v<ExPolicy>)
            {
                auto [in, out] = util::transform_loop_n_ind<policy_type>(first,
                    detail::distance(first, last), dest,
                    replacement(
                        HPX_FORWARD(F, f), new_value, HPX_FORWARD(Proj, proj)));
                return util::in_out_result<InIter, OutIter>{
                    HPX_MOVE(in), HPX_MOVE(out)};
            }
            else
            {
                using zip_iterator = hpx::util::zip_iterator<InIter, OutIter>;

                // (see datapar_replace_task_size)
                auto const size =
                    datapar_replace_task_size<false, InIter, F, Proj>(f, first);

                return util::detail::get_in_out_result(
                    util::foreach_partitioner<ExPolicy>::call(
                        HPX_FORWARD(ExPolicy, policy),
                        zip_iterator(first, dest),
                        detail::distance(first, last),
                        hpx::threads::detail::with_task_size(
                            [op = replacement(HPX_FORWARD(F, f), new_value,
                                 HPX_FORWARD(Proj, proj))](
                                zip_iterator part_begin, std::size_t part_size,
                                std::size_t) mutable {
                                auto iters = part_begin.get_iterator_tuple();
                                return util::transform_loop_n_ind<policy_type>(
                                    hpx::get<0>(iters), part_size,
                                    hpx::get<1>(iters), op);
                            },
                            size),
                        hpx::identity_v));
            }
        }
    };

    // Whether replace_copy_if called by replace_copy with ExPolicy, one of
    // the policies other than the vectorpack ones, from a range of InIter to
    // one of OutIter runs the datapar kernel with
    // datapar_kernel_policy_t<ExPolicy>: as for replace (see
    // datapar_replace_applies), where the output range is contiguous as
    // well, of the same value type and not volatile.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename Sent, typename OutIter, typename F, typename T, typename Proj>
    constexpr bool datapar_replace_copy_applies() noexcept
    {
        if constexpr (datapar_replace_applies<ExPolicy, InIter, Sent, F, T,
                          Proj>() &&
            hpx::traits::is_contiguous_iterator_v<OutIter>)
        {
            if constexpr (std::is_same_v<std::iter_value_t<InIter>,
                              std::iter_value_t<OutIter>> &&
                !std::is_volatile_v<
                    std::remove_reference_t<std::iter_reference_t<OutIter>>>)
            {
                return util::detail::iterator_datapar_compatible_v<
                    hpx::util::zip_iterator<InIter, OutIter>>;
            }
        }
        return false;
    }

    // The vectorpack policies take the kernel where the iterator allows it,
    // the others where datapar_replace_copy_applies accepts the call
    // (replace_copy), with datapar_kernel_policy_t<ExPolicy> and the values
    // converted to the element type.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename Sent, typename OutIter, typename F, typename T, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_replace_copy_applies<ExPolicy, InIter, Sent, OutIter, F, T,
                Proj>())
    HPX_HOST_DEVICE HPX_FORCEINLINE auto hpx_invoke(
        sequential_replace_copy_if_t<ExPolicy>, ExPolicy&& policy, InIter first,
        Sent last, OutIter dest, F&& f, T const& new_value, Proj&& proj)
    {
        if constexpr (!hpx::is_vectorpack_execution_policy_v<
                          std::decay_t<ExPolicy>>)
        {
            using value_type = std::iter_value_t<InIter>;
            if constexpr (!std::is_void_v<
                              typename datapar_replace_old_value_type<
                                  std::decay_t<F>>::type>)
            {
                auto const old_value = static_cast<value_type>(f.value_);

                // where no element can be equal to the old value, the
                // elements equal to its conversion are copied as they are
                auto const replacement =
                    datapar_replace_old_value<value_type>(f.value_) ?
                    static_cast<value_type>(new_value) :
                    old_value;

                return datapar_replace_copy_if<
                    datapar_kernel_policy_t<ExPolicy>>::
                    call(hpx::execution::experimental::to_simd(policy), first,
                        last, dest, compare_to<value_type>(old_value),
                        replacement, HPX_FORWARD(Proj, proj));
            }
            else
            {
                // a comparison bound to a value (see
                // datapar_bound_comparison)
                return datapar_replace_copy_if<
                    datapar_kernel_policy_t<ExPolicy>>::
                    call(hpx::execution::experimental::to_simd(policy), first,
                        last, dest,
                        datapar_bound_comparison<std::decay_t<F>,
                            value_type>::pack_predicate(HPX_FORWARD(F, f)),
                        static_cast<value_type>(new_value),
                        HPX_FORWARD(Proj, proj));
            }
        }
        else if constexpr (hpx::parallel::util::detail::
                               iterator_datapar_compatible<InIter>::value)
        {
            using value_type = std::iter_value_t<InIter>;
            if constexpr (datapar_replace_converts_old_value_v<
                              typename datapar_replace_old_value_type<
                                  std::decay_t<F>>::type,
                              value_type, Proj>)
            {
                auto const old_value = static_cast<value_type>(f.value_);

                // where no element can be equal to the old value, the
                // elements equal to its conversion are copied as they are
                auto const replacement =
                    datapar_replace_old_value<value_type>(f.value_) ?
                    static_cast<value_type>(new_value) :
                    old_value;

                return datapar_replace_copy_if<ExPolicy>::call(
                    HPX_FORWARD(ExPolicy, policy), first, last, dest,
                    compare_to<value_type>(old_value), replacement,
                    HPX_FORWARD(Proj, proj));
            }
            else if constexpr (datapar_bound_comparison_v<F, value_type> &&
                datapar_identity_v<Proj>)
            {
                // a comparison bound to a value (see
                // datapar_bound_comparison)
                return datapar_replace_copy_if<ExPolicy>::call(
                    HPX_FORWARD(ExPolicy, policy), first, last, dest,
                    datapar_bound_comparison<std::decay_t<F>,
                        value_type>::pack_predicate(HPX_FORWARD(F, f)),
                    new_value, HPX_FORWARD(Proj, proj));
            }
            else
            {
                return datapar_replace_copy_if<ExPolicy>::call(
                    HPX_FORWARD(ExPolicy, policy), first, last, dest,
                    HPX_FORWARD(F, f), new_value, HPX_FORWARD(Proj, proj));
            }
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_replace_copy_if<base_policy_type>(
                hpx::execution::experimental::to_non_simd(policy), first, last,
                dest, HPX_FORWARD(F, f), new_value, HPX_FORWARD(Proj, proj));
        }
    }
}}}    // namespace hpx::parallel::detail

#endif
