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
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/replace.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/datapar/loop.hpp>
#include <hpx/parallel/datapar/transform_loop.hpp>
#include <hpx/parallel/util/detail/elements_per_task_size.hpp>
#include <hpx/parallel/util/detail/transfer_task_size.hpp>
#include <hpx/parallel/util/result_types.hpp>
#include <hpx/parallel/util/zip_iterator.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>
#endif

namespace hpx { namespace parallel { namespace detail {

    ///////////////////////////////////////////////////////////////////////////
    // The datapar kernels run with the kind of a vectorpack policy (see
    // policy_kind_t), on a part of the range of the parallel algorithms.
    HPX_CXX_CORE_EXPORT struct datapar_replace
    {
        template <typename ExPolicy, typename InIter, typename T1, typename T2,
            typename Proj>
        HPX_HOST_DEVICE HPX_FORCEINLINE static InIter call(InIter first,
            InIter last, T1 const& old_value, T2 const& new_value, Proj&& proj)
        {
            return util::loop_ind<ExPolicy>(
                first, last, [&old_value, &new_value, &proj](auto&& v) {
                    using var_type = std::decay_t<decltype(v)>;
                    traits::mask_assign(
                        HPX_INVOKE(proj, v) == var_type(old_value), v,
                        var_type(new_value));
                });
        }
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename T1, typename T2, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE InIter hpx_invoke(
        sequential_replace_t<ExPolicy>, InIter first, InIter last,
        T1 const& old_value, T2 const& new_value, Proj&& proj)
    {
        if constexpr (hpx::parallel::util::detail::iterator_datapar_compatible<
                          InIter,
                          traits::policy_datapar_backend_t<ExPolicy>>::value)
        {
            return datapar_replace::call<ExPolicy>(
                first, last, old_value, new_value, HPX_FORWARD(Proj, proj));
        }
        else
        {
            return sequential_replace<decltype(ExPolicy::to_non_simd())>(
                first, last, old_value, new_value, HPX_FORWARD(Proj, proj));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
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
    template <typename ExPolicy, bool InPlace, typename InIter, typename F,
        typename Proj>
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
            return task_size_of_iteration<ExPolicy,
                task_size_argument_t<InIter, Proj>>(
                iteration_factors::memory_bound, f, first);
        }
    }

    HPX_CXX_CORE_EXPORT struct datapar_replace_if
    {
        template <typename ExPolicy, typename InIter, typename Sent, typename F,
            typename T, typename Proj>
        HPX_HOST_DEVICE HPX_FORCEINLINE static InIter call(
            InIter first, Sent last, F&& f, T const& new_value, Proj&& proj)
        {
            return util::loop_ind<ExPolicy>(
                first, last, [&f, &new_value, &proj](auto&& v) {
                    using var_type = std::decay_t<decltype(v)>;
                    traits::mask_assign(HPX_INVOKE(f, HPX_INVOKE(proj, v)), v,
                        var_type(new_value));
                });
        }
    };

    // The predicate the kernels call in place of f with the policies other than
    // the vectorpack ones: for a comparison bound to a value the one for packs
    // (see datapar_bound_comparison), a predicate marked with hpx::simd_safe as
    // it is.
    template <typename T, typename F>
    constexpr decltype(auto) datapar_replace_pack_predicate(F&& f)
    {
        if constexpr (datapar_bound_comparison_v<F, T>)
        {
            return datapar_bound_comparison<std::decay_t<F>, T>::pack_predicate(
                HPX_FORWARD(F, f));
        }
        else
        {
            return HPX_FORWARD(F, f);
        }
    }

    // Whether Pred, called with a pack of type Pack, gives the mask of that
    // pack, which the kernels need. (It may give one for elements of another
    // type.)
    template <typename Pred, typename Pack>
    concept datapar_replace_predicate = requires(Pred& pred, Pack const& pack) {
        requires std::is_same_v<
            std::remove_cvref_t<decltype(HPX_INVOKE(pred, pack))>,
            traits::vector_pack_mask_type_t<Pack>>;
    };

    // Whether replace_if called with ExPolicy, one of the policies other
    // than the vectorpack ones, on a range of InIter runs the datapar kernel
    // with datapar_kernel_policy_t<ExPolicy>, comparing and storing packs of
    // the element type. This is the case where the backend has fast pack
    // operations (datapar_policy_takes_kernel_v), for contiguous ranges of
    // known size of value types it puts into packs
    // (datapar_kernel_value_type_v) that aren't volatile, an identity
    // projection, a new value the assignment converts as a static_cast does
    // (not a floating point value for integral elements: the kernel converts
    // it before it knows whether an element matches, and the conversion is
    // undefined where the value doesn't fit), and a predicate known to
    // compare the elements with a value as the kernel compares the lanes:
    //  - the predicate of replace (compare_to), with an old value of the
    //    element type or, for integral elements, of an integral type
    //    (checked at run time, see datapar_compare_to_converts), or
    //  - a comparison bound to a value (datapar_bound_comparison_v, for
    //    instance hpx::bind_front(std::less<>(), value) with a value of the
    //    element type or hpx::bind_back(std::equal_to<T>(), value) with the
    //    element type T) whose predicate for packs accepts them, or
    //  - a predicate marked with hpx::simd_safe that gives the mask of a pack,
    //    which is called as it is passed.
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
                typename datapar_compare_to_value_type<std::decay_t<F>>::type;
            using new_type = std::remove_cvref_t<T>;
            if constexpr (util::detail::iterator_datapar_compatible_v<InIter,
                              traits::policy_datapar_backend_t<ExPolicy>> &&
                datapar_kernel_value_type_v<value_type,
                    traits::policy_datapar_backend_t<ExPolicy>> &&
                datapar_identity_v<Proj> &&
                ((std::is_arithmetic_v<new_type> &&
                     !(std::is_floating_point_v<new_type> &&
                         std::is_integral_v<value_type>) ) ||
                    std::is_same_v<new_type, value_type>) )
            {
                // (nested, the packs are named only for value types the
                // backend puts into packs)
                if constexpr (traits::is_vector_pack_v<traits::datapar_pack_t<
                                  datapar_native_packs_t<ExPolicy>,
                                  value_type>>)
                {
                    using pack_type =
                        traits::datapar_pack_t<datapar_kernel_packs_t<ExPolicy>,
                            value_type>;
                    if constexpr (!std::is_void_v<old_type>)
                    {
                        return (std::is_same_v<old_type, value_type> ||
                                   (std::is_integral_v<old_type> &&
                                       std::is_integral_v<value_type>) ) &&
                            util::detail::iterator_datapar_compatible_v<InIter,
                                traits::policy_datapar_backend_t<ExPolicy>>;
                    }
                    else if constexpr (datapar_bound_comparison_v<F,
                                           value_type>)
                    {
                        return datapar_unary_pack_predicate<
                                   datapar_bound_pack_predicate_t<F,
                                       value_type>,
                                   pack_type> &&
                            util::detail::iterator_datapar_compatible_v<InIter,
                                traits::policy_datapar_backend_t<ExPolicy>>;
                    }
                    else if constexpr (hpx::traits::is_simd_safe_v<
                                           std::unwrap_ref_decay_t<F>,
                                           value_type>)
                    {
                        // (called with the elements after the last pack, too,
                        // where the kernels need a bool)
                        return datapar_replace_predicate<
                                   std::remove_reference_t<F>, pack_type> &&
                            hpx::is_invocable_r_v<bool,
                                std::remove_reference_t<F>&, value_type&>;
                    }
                }
            }
        }
        return false;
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
    HPX_HOST_DEVICE HPX_FORCEINLINE InIter hpx_invoke(
        sequential_replace_if_t<ExPolicy>, InIter first, Sent last, F&& f,
        T const& new_value, Proj&& proj)
    {
        if constexpr (!hpx::is_vectorpack_execution_policy_v<ExPolicy>)
        {
            using kernel_policy = datapar_kernel_policy_t<ExPolicy>;
            using value_type = std::iter_value_t<InIter>;
            InIter end = std::ranges::next(first, last);
            if constexpr (!std::is_void_v<
                              typename datapar_compare_to_value_type<
                                  std::decay_t<F>>::type>)
            {
                if (!datapar_compare_to_converts<value_type>(f.value_))
                {
                    // no element is equal to the old value
                    return end;
                }
                return datapar_replace_if::call<kernel_policy>(first, end,
                    compare_to<value_type>(static_cast<value_type>(f.value_)),
                    static_cast<value_type>(new_value),
                    hpx::traits::identity_projection_for(
                        HPX_FORWARD(Proj, proj)));
            }
            else
            {
                return datapar_replace_if::call<kernel_policy>(first, end,
                    datapar_replace_pack_predicate<value_type>(
                        HPX_FORWARD(F, f)),
                    static_cast<value_type>(new_value),
                    hpx::traits::identity_projection_for(
                        HPX_FORWARD(Proj, proj)));
            }
        }
        else if constexpr (
            hpx::parallel::util::detail::iterator_datapar_compatible<InIter,
                traits::policy_datapar_backend_t<ExPolicy>>::value)
        {
            using value_type = std::iter_value_t<InIter>;
            if constexpr (datapar_replace_converts_old_value_v<
                              typename datapar_compare_to_value_type<
                                  std::decay_t<F>>::type,
                              value_type, Proj>)
            {
                if (!datapar_compare_to_converts<value_type>(f.value_))
                {
                    // no element is equal to the old value
                    return std::ranges::next(first, last);
                }
                return datapar_replace_if::call<ExPolicy>(first, last,
                    compare_to<value_type>(static_cast<value_type>(f.value_)),
                    new_value,
                    hpx::traits::identity_projection_for(
                        HPX_FORWARD(Proj, proj)));
            }
            else if constexpr (datapar_bound_comparison_v<F, value_type> &&
                datapar_identity_v<Proj>)
            {
                // a comparison bound to a value (see
                // datapar_bound_comparison)
                return datapar_replace_if::call<ExPolicy>(first, last,
                    datapar_bound_comparison<std::decay_t<F>,
                        value_type>::pack_predicate(HPX_FORWARD(F, f)),
                    new_value,
                    hpx::traits::identity_projection_for(
                        HPX_FORWARD(Proj, proj)));
            }
            else
            {
                return datapar_replace_if::call<ExPolicy>(first, last,
                    HPX_FORWARD(F, f), new_value, HPX_FORWARD(Proj, proj));
            }
        }
        else
        {
            return sequential_replace_if<decltype(ExPolicy::to_non_simd())>(
                first, last, HPX_FORWARD(F, f), new_value,
                HPX_FORWARD(Proj, proj));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT struct datapar_replace_copy
    {
        template <typename ExPolicy, typename InIter, typename Sent,
            typename OutIter, typename T, typename Proj>
        HPX_HOST_DEVICE
            HPX_FORCEINLINE static util::in_out_result<InIter, OutIter>
            call(InIter first, Sent sent, OutIter dest, T const& old_value,
                T const& new_value, Proj&& proj)
        {
            return util::detail::get_in_out_result(
                util::loop_n_ind<ExPolicy>(hpx::util::zip_iterator(first, dest),
                    detail::distance(first, sent),
                    [&old_value, &new_value, &proj](auto& v) {
                        using hpx::get;
                        using var_type = std::decay_t<decltype(get<0>(v))>;
                        get<1>(v) = traits::choose(
                            HPX_INVOKE(proj, get<0>(v)) == var_type(old_value),
                            var_type(new_value), get<0>(v));
                    }));
        }
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename Sent, typename OutIter, typename T, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE util::in_out_result<InIter, OutIter>
    hpx_invoke(sequential_replace_copy_t<ExPolicy>, InIter first, Sent sent,
        OutIter dest, T const& old_value, T const& new_value, Proj&& proj)
    {
        if constexpr (hpx::parallel::util::detail::iterator_datapar_compatible<
                          InIter,
                          traits::policy_datapar_backend_t<ExPolicy>>::value)
        {
            return datapar_replace_copy::call<ExPolicy>(first, sent, dest,
                old_value, new_value, HPX_FORWARD(Proj, proj));
        }
        else
        {
            return sequential_replace_copy<decltype(ExPolicy::to_non_simd())>(
                first, sent, dest, old_value, new_value,
                HPX_FORWARD(Proj, proj));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // The packs of the input are loaded and the replaced packs stored to the
    // output only (util::transform_loop_n_ind): a zipped loop would store
    // the input packs back as well where the input can be assigned to.
    HPX_CXX_CORE_EXPORT struct datapar_replace_copy_if
    {
        template <typename ExPolicy, typename InIter, typename Sent,
            typename OutIter, typename F, typename T, typename Proj>
        HPX_HOST_DEVICE
            HPX_FORCEINLINE static util::in_out_result<InIter, OutIter>
            call(InIter first, Sent last, OutIter dest, F&& f,
                T const& new_value, Proj&& proj)
        {
            auto [in, out] = util::transform_loop_n_ind<ExPolicy>(first,
                detail::distance(first, last), dest,
                [&f, &new_value, &proj](auto& v) {
                    using var_type = std::decay_t<decltype(v)>;
                    return traits::choose(HPX_INVOKE(f, HPX_INVOKE(proj, v)),
                        var_type(new_value), v);
                });
            return util::in_out_result<InIter, OutIter>{
                HPX_MOVE(in), HPX_MOVE(out)};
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
                              std::iter_value_t<OutIter>>)
            {
                return util::detail::iterator_datapar_compatible_v<
                    hpx::util::zip_iterator<InIter, OutIter>,
                    traits::policy_datapar_backend_t<ExPolicy>>;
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
    HPX_HOST_DEVICE HPX_FORCEINLINE util::in_out_result<InIter, OutIter>
    hpx_invoke(sequential_replace_copy_if_t<ExPolicy>, InIter first, Sent last,
        OutIter dest, F&& f, T const& new_value, Proj&& proj)
    {
        if constexpr (!hpx::is_vectorpack_execution_policy_v<ExPolicy>)
        {
            using kernel_policy = datapar_kernel_policy_t<ExPolicy>;
            using value_type = std::iter_value_t<InIter>;

            if (first == last)
            {
                return {first, dest};
            }

            // A store can change the object denoted by new_value. In that
            // case the scalar loop must read it at each matching element.
            auto const* replacement = std::addressof(new_value);
            auto const* out_begin = std::to_address(dest);
            auto const* out_end = std::to_address(
                dest + hpx::parallel::detail::distance(first, last));
            std::less<void const volatile*> const less;
            if (less(replacement, out_end) && less(out_begin, replacement + 1))
            {
                return sequential_replace_copy_if_t<ExPolicy>::invoke_default(
                    first, last, dest, HPX_FORWARD(F, f), new_value,
                    HPX_FORWARD(Proj, proj));
            }

            if constexpr (!std::is_void_v<
                              typename datapar_compare_to_value_type<
                                  std::decay_t<F>>::type>)
            {
                auto const old_value = static_cast<value_type>(f.value_);

                // where no element can be equal to the old value, the
                // elements equal to its conversion are copied as they are
                auto const replacement =
                    datapar_compare_to_converts<value_type>(f.value_) ?
                    static_cast<value_type>(new_value) :
                    old_value;

                return datapar_replace_copy_if::call<kernel_policy>(first, last,
                    dest, compare_to<value_type>(old_value), replacement,
                    hpx::traits::identity_projection_for(
                        HPX_FORWARD(Proj, proj)));
            }
            else
            {
                return datapar_replace_copy_if::call<kernel_policy>(first, last,
                    dest,
                    datapar_replace_pack_predicate<value_type>(
                        HPX_FORWARD(F, f)),
                    static_cast<value_type>(new_value),
                    hpx::traits::identity_projection_for(
                        HPX_FORWARD(Proj, proj)));
            }
        }
        else if constexpr (
            hpx::parallel::util::detail::iterator_datapar_compatible<InIter,
                traits::policy_datapar_backend_t<ExPolicy>>::value &&
            hpx::traits::is_contiguous_iterator_v<OutIter>)
        {
            // (the kernel stores whole packs to the output, which has to be
            // contiguous)
            using value_type = std::iter_value_t<InIter>;
            if constexpr (datapar_replace_converts_old_value_v<
                              typename datapar_compare_to_value_type<
                                  std::decay_t<F>>::type,
                              value_type, Proj>)
            {
                auto const old_value = static_cast<value_type>(f.value_);

                // where no element can be equal to the old value, the
                // elements equal to its conversion are copied as they are
                auto const replacement =
                    datapar_compare_to_converts<value_type>(f.value_) ?
                    static_cast<value_type>(new_value) :
                    old_value;

                return datapar_replace_copy_if::call<ExPolicy>(first, last,
                    dest, compare_to<value_type>(old_value), replacement,
                    hpx::traits::identity_projection_for(
                        HPX_FORWARD(Proj, proj)));
            }
            else if constexpr (datapar_bound_comparison_v<F, value_type> &&
                datapar_identity_v<Proj>)
            {
                // a comparison bound to a value (see
                // datapar_bound_comparison)
                return datapar_replace_copy_if::call<ExPolicy>(first, last,
                    dest,
                    datapar_bound_comparison<std::decay_t<F>,
                        value_type>::pack_predicate(HPX_FORWARD(F, f)),
                    new_value,
                    hpx::traits::identity_projection_for(
                        HPX_FORWARD(Proj, proj)));
            }
            else
            {
                return datapar_replace_copy_if::call<ExPolicy>(first, last,
                    dest, HPX_FORWARD(F, f), new_value,
                    HPX_FORWARD(Proj, proj));
            }
        }
        else
        {
            return sequential_replace_copy_if<
                decltype(ExPolicy::to_non_simd())>(first, last, dest,
                HPX_FORWARD(F, f), new_value, HPX_FORWARD(Proj, proj));
        }
    }

    // (see parts_call_with_packs)
    template <typename ExPolicy, typename Iter, typename F, typename T,
        typename Proj>
        requires(datapar_replace_applies<ExPolicy, Iter, Iter, F, T, Proj>())
    struct parts_call_with_packs<sequential_replace_if_t<ExPolicy>, Iter, F, T,
        Proj> : std::true_type
    {
    };

    template <typename ExPolicy, typename Iter, typename OutIter, typename F,
        typename T, typename Proj>
        requires(datapar_replace_copy_applies<ExPolicy, Iter, Iter, OutIter, F,
            T, Proj>())
    struct parts_call_with_packs<sequential_replace_copy_if_t<ExPolicy>, Iter,
        OutIter, F, T, Proj> : std::true_type
    {
    };

    ///////////////////////////////////////////////////////////////////////////
    // Whether the parts of the parallel replace_if and replace_copy_if with
    // ExPolicy on a range of Iter (the input iterator, or a zip_iterator of
    // the input and the output iterator), Iteration their loop body (see
    // detail/replace.hpp), run the datapar kernels: with the vectorpack
    // policies where the input iterator allows it, with the others where the
    // overloads above accept the parts.
    template <typename ExPolicy, typename Iter, typename Iteration>
    inline constexpr bool datapar_replace_iteration_applies_v = false;

    template <typename ExPolicy, typename InIter, typename P, typename F,
        typename T, typename Proj>
    inline constexpr bool datapar_replace_iteration_applies_v<ExPolicy, InIter,
        replace_if_iteration<P, F, T, Proj>> =
        (hpx::is_vectorpack_execution_policy_v<ExPolicy> &&
            util::detail::iterator_datapar_compatible_v<InIter,
                traits::policy_datapar_backend_t<ExPolicy>>) ||
        datapar_replace_applies<ExPolicy, InIter, InIter, F, T, Proj>();

    template <typename ExPolicy, typename InIter, typename OutIter, typename P,
        typename F, typename T, typename Proj>
    inline constexpr bool datapar_replace_iteration_applies_v<ExPolicy,
        hpx::util::zip_iterator<InIter, OutIter>,
        replace_copy_if_iteration<P, F, T, Proj>> =
        (hpx::is_vectorpack_execution_policy_v<ExPolicy> &&
            util::detail::iterator_datapar_compatible_v<InIter,
                traits::policy_datapar_backend_t<ExPolicy>> &&
            hpx::traits::is_contiguous_iterator_v<OutIter>) ||
        datapar_replace_copy_applies<ExPolicy, InIter, InIter, OutIter, F, T,
            Proj>();

    // The size of an element in the parts that run the datapar kernels (see
    // datapar_replace_task_size), unless the cost of the loop gives its time.
    template <typename ExPolicy, typename Iter, typename Iteration>
    struct replace_if_task_size<ExPolicy, Iter, Iteration,
        std::enable_if_t<
            datapar_replace_iteration_applies_v<ExPolicy, Iter, Iteration>>>
    {
        template <typename InIter>
        [[nodiscard]] static hpx::threads::task_size_and_time call(
            Iteration const& f, InIter const& first) noexcept
        {
            return task_size_with_cost(
                replace_if_cost_v<ExPolicy, InIter, Iteration>,
                datapar_replace_task_size<ExPolicy, Iteration::in_place, InIter,
                    typename Iteration::predicate_type,
                    typename Iteration::projection_type>(f.f_, first));
        }
    };
}}}    // namespace hpx::parallel::detail

namespace hpx::parallel::util::detail {

    // A call of the loop body of the parallel replace_if and replace_copy_if
    // with a policy whose parts run the datapar kernels (see
    // datapar_replace_iteration_applies_v) handles a pack of the kernel's
    // policy, as the vectorpack policies do (see policy_elements_per_call).
    // (nvcc rejects the specialization outside of its namespace)
    template <typename ExPolicy, typename Iter, typename Iteration>
        requires(
            hpx::parallel::detail::datapar_replace_iteration_applies_v<ExPolicy,
                Iter, Iteration>)
    struct elements_per_call<ExPolicy, Iter, Iteration>
    {
        [[nodiscard]] static constexpr std::size_t call(
            Iteration const&, hpx::threads::task_size const size) noexcept
        {
            return policy_elements_per_call<
                hpx::parallel::detail::datapar_kernel_policy_t<ExPolicy>,
                Iter>::call(size);
        }
    };
}    // namespace hpx::parallel::util::detail

#endif
