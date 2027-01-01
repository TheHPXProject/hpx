//  Copyright (c) 2021 Srinivas Yadav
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
#include <hpx/parallel/algorithms/detail/advance_to_sentinel.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/find.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/datapar/equal.hpp>
#include <hpx/parallel/datapar/handle_local_exceptions.hpp>
#include <hpx/parallel/datapar/iteration_factors.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/datapar/loop.hpp>
#include <hpx/parallel/datapar/zip_iterator.hpp>
#include <hpx/parallel/util/cancellation_token.hpp>
#include <hpx/parallel/util/result_types.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <array>
#include <bit>
#include <concepts>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // The first element of [first, last) for which f, called with packs,
    // gives a true lane: with util::const_loop_find_n, which only reads the
    // elements (a search mustn't write to the range another thread may read
    // at the same time) and looks up the lane once, after the loop.
    template <typename ExPolicy, typename Iterator, typename Sentinel,
        typename F>
    HPX_HOST_DEVICE HPX_FORCEINLINE Iterator datapar_find_position(
        Iterator first, Sentinel last, F&& f)
    {
        auto const count = hpx::parallel::detail::distance(first, last);
        std::size_t const pos = util::const_loop_find_n<std::decay_t<ExPolicy>>(
            first, static_cast<std::size_t>(count), HPX_FORWARD(F, f));
        return std::next(
            first, static_cast<std::iter_difference_t<Iterator>>(pos));
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_find
    {
        template <typename Iterator, typename Sentinel, typename T,
            typename Proj>
        static inline Iterator call(
            Iterator first, Sentinel last, T const& val, Proj proj)
        {
            return datapar_find_position<ExPolicy>(
                first, last, [&val, &proj](auto const& v) {
                    return HPX_INVOKE(proj, v) == val;
                });
        }

        template <typename FwdIter, typename Token, typename T, typename Proj>
        static inline constexpr void call(std::size_t base_idx,
            FwdIter part_begin, std::size_t part_count, Token& tok,
            T const& val, Proj&& proj)
        {
            if (tok.was_cancelled(base_idx))
                return;

            // stops at the first element equal to the value
            std::size_t const pos =
                util::const_loop_find_n<std::decay_t<ExPolicy>>(
                    part_begin, part_count, [&val, &proj](auto const& v) {
                        return HPX_INVOKE(proj, v) == val;
                    });
            if (pos != part_count)
                tok.cancel(base_idx + pos);
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // Whether find called with ExPolicy on a range of Iter for a value of type
    // T compares packs with the value (datapar_find with the native pack)
    // instead of running the scalar loop. This is the case for the policies
    // other than the vectorpack ones (which always do, see below)
    // where the result can't differ from the scalar algorithm: a contiguous,
    // non-volatile range of a value type V the kernels load
    // (datapar_kernel_value_type_v), an identity
    // projection, and an arithmetic T that the scalar comparison
    // *it == value converts to V (the common type of V and T is V). The packs
    // are then compared with the value converted to V, as the scalar
    // comparison does. Other types of the value (an int searched in a range
    // of std::uint8_t, a double in a range of float) are compared in a wider
    // type by the scalar loop and keep it.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename T,
        typename Proj = hpx::identity>
    constexpr bool datapar_find_applies() noexcept
    {
        // (nested, the value type is named only for contiguous iterators)
        if constexpr (!hpx::is_vectorpack_execution_policy_v<
                          std::decay_t<ExPolicy>> &&
            datapar_policy_takes_kernel_v<ExPolicy> &&
            hpx::traits::is_contiguous_iterator_v<Iter>)
        {
            // (a volatile value is read only where the scalar loop reads it)
            using V = std::iter_value_t<Iter>;
            using U = std::remove_cvref_t<T>;
            if constexpr (util::detail::iterator_datapar_compatible_v<Iter,
                              traits::policy_datapar_backend_t<ExPolicy>> &&
                !std::is_volatile_v<std::remove_reference_t<T>> &&
                datapar_kernel_value_type_v<V,
                    traits::policy_datapar_backend_t<ExPolicy>> &&
                std::is_arithmetic_v<U> && datapar_identity_v<Proj>)
            {
                if constexpr (std::is_same_v<std::common_type_t<V, U>, V>)
                {
                    return traits::is_vector_pack_v<traits::datapar_pack_t<
                        datapar_native_packs_t<ExPolicy>, V>>;
                }
            }
        }
        return false;
    }

    // The vectorpack policies compare packs with the value where the
    // iterator allows it. The other policies do the same, with the native
    // pack, where datapar_find_applies accepts the call (see
    // above); they compare with the value converted to the
    // value type, as the scalar comparison does. Both need a sentinel that is
    // an iterator of the same type (the loop computes with it).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iterator,
        typename Sentinel, typename T, typename Proj = hpx::identity>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            (std::is_same_v<Iterator, Sentinel> &&
                datapar_find_applies<ExPolicy, Iterator, T, Proj>()))
    HPX_HOST_DEVICE HPX_FORCEINLINE Iterator hpx_invoke(
        sequential_find_t<ExPolicy>, Iterator first, Sentinel last,
        T const& val, Proj proj = Proj())
    {
        if constexpr (std::is_same_v<Iterator, Sentinel> &&
            datapar_find_applies<ExPolicy, Iterator, T, Proj>())
        {
            return datapar_find<datapar_kernel_policy_t<ExPolicy>>::call(first,
                last, static_cast<std::iter_value_t<Iterator>>(val),
                hpx::traits::identity_projection_for(proj));
        }
        else if constexpr (std::is_same_v<Iterator, Sentinel> &&
            hpx::parallel::util::detail::iterator_datapar_compatible<Iterator,
                traits::policy_datapar_backend_t<ExPolicy>>::value)
        {
            return datapar_find<ExPolicy>::call(first, last, val, proj);
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_find<base_policy_type>(first, last, val, proj);
        }
    }

    // Whether find called with ExPolicy loads packs from the range: where
    // datapar_find_applies accepts the call, and with the vectorpack policies
    // where const_loop_find_n does (it compares the elements of other ranges,
    // for instance of a std::deque, one by one).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename T,
        typename Proj = hpx::identity>
    constexpr bool datapar_find_loads_packs() noexcept
    {
        if constexpr (hpx::is_vectorpack_execution_policy_v<ExPolicy>)
        {
            return util::detail::const_loop_find_n_uses_packs<Iter,
                traits::policy_datapar_packs_t<ExPolicy>>();
        }
        else
        {
            return datapar_find_applies<ExPolicy, Iter, T, Proj>();
        }
    }

    // Where the parts load packs, an iteration has the kernel's cost
    // (iteration_factors::find_kernel) instead of that of the element-wise
    // loop (iteration_factors::find; see parts_iteration_cost).
    template <typename ExPolicy, typename Iter, typename T, typename Proj>
        requires(datapar_find_loads_packs<ExPolicy, Iter, T, Proj>())
    struct parts_iteration_cost<sequential_find_t<ExPolicy>, Iter, T, Proj>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::find_kernel;
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename Token, typename T, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_find_applies<ExPolicy, FwdIter, T, Proj>())
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(sequential_find_t<ExPolicy>,
        std::size_t base_idx, FwdIter part_begin, std::size_t part_count,
        Token& tok, T const& val, Proj&& proj)
    {
        if constexpr (datapar_find_applies<ExPolicy, FwdIter, T, Proj>())
        {
            return datapar_find<datapar_kernel_policy_t<ExPolicy>>::call(
                base_idx, part_begin, part_count, tok,
                static_cast<std::iter_value_t<FwdIter>>(val),
                hpx::traits::identity_projection_for(HPX_FORWARD(Proj, proj)));
        }
        else
        {
            return datapar_find<ExPolicy>::call(base_idx, part_begin,
                part_count, tok, val, HPX_FORWARD(Proj, proj));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // The predicate the kernels call in place of pred where
    // datapar_find_if_applies accepts the call: for a comparison bound to a
    // value the one datapar_unary_pack_function gives, a predicate marked
    // with hpx::simd_safe as it is (in a std::reference_wrapper it keeps
    // referring to the caller's predicate, which needn't be copyable then).
    template <typename T, typename Pred>
    constexpr auto datapar_find_if_predicate(Pred const& pred)
    {
        using pred_type = std::unwrap_ref_decay_t<Pred>;
        if constexpr (datapar_wrapped_bound_comparison<pred_type, T>())
        {
            pred_type const& p = pred;
            return datapar_unary_pack_function<T>(p);
        }
        else
        {
            return pred;
        }
    }

    // Whether find_if and find_if_not called with ExPolicy, one of the
    // policies other than the vectorpack ones, on a range of Iter run the
    // kernels below with datapar_kernel_policy_t<ExPolicy>, where the result
    // can't differ from the element-wise loop: where the backend has fast
    // pack operations (datapar_policy_takes_kernel_v), for contiguous,
    // non-volatile ranges of value types the kernels load
    // (datapar_kernel_value_type_v), an identity projection and a predicate
    // known to give the same results for packs, a comparison bound to a value
    // (inside any wrappers, called with packs as datapar_unary_pack_function
    // gives it) or one marked with hpx::simd_safe, that gives the mask of a
    // pack. Each element is tested on its own, so a lane gives the answer of
    // the element-wise loop; the kernels stop at the first pack with a match.
    // The predicate and the projection may come in a std::reference_wrapper
    // (is_partitioned passes them so); a predicate marked with
    // hpx::simd_safe is called as it is passed, so it must be copyable or
    // come in a std::reference_wrapper. For these policies an admitted call
    // must run the kernel: to_non_simd leaves them unchanged, so a fallback
    // would select the same overload again.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Pred, typename Proj>
    constexpr bool datapar_find_if_applies() noexcept
    {
        // (nested, the value type is named only for contiguous iterators)
        if constexpr (!hpx::is_vectorpack_execution_policy_v<
                          std::decay_t<ExPolicy>> &&
            datapar_policy_takes_kernel_v<ExPolicy> &&
            hpx::traits::is_contiguous_iterator_v<Iter>)
        {
            using value_type = std::iter_value_t<Iter>;
            using pred_type = std::unwrap_ref_decay_t<Pred>;
            if constexpr (util::detail::iterator_datapar_compatible_v<Iter,
                              traits::policy_datapar_backend_t<ExPolicy>> &&
                datapar_kernel_value_type_v<value_type,
                    traits::policy_datapar_backend_t<ExPolicy>> &&
                datapar_identity_v<std::unwrap_ref_decay_t<Proj>> &&
                (datapar_wrapped_bound_comparison<pred_type, value_type>() ||
                    (hpx::traits::is_simd_safe_v<pred_type, value_type> &&
                        std::copy_constructible<std::decay_t<Pred>>) ))
            {
                using pack =
                    traits::datapar_pack_t<datapar_kernel_packs_t<ExPolicy>,
                        value_type>;
                if constexpr (traits::is_vector_pack_v<pack>)
                {
                    using predicate =
                        decltype(datapar_find_if_predicate<value_type>(
                            std::declval<std::decay_t<Pred> const&>()));
                    return requires(predicate& pred, pack const& v) {
                        requires std::is_same_v<
                            std::remove_cvref_t<decltype(pred(v))>,
                            traits::vector_pack_mask_type_t<pack>>;
                    };
                }
            }
        }
        return false;
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_find_if
    {
        template <typename Iterator, typename Sentinel, typename Pred,
            typename Proj>
        static inline Iterator call(
            Iterator first, Sentinel last, Pred pred, Proj proj)
        {
            return datapar_find_position<ExPolicy>(
                first, last, [&pred, &proj](auto const& v) {
                    return HPX_INVOKE(pred, HPX_INVOKE(proj, v));
                });
        }

        template <typename FwdIter, typename Token, typename F, typename Proj>
        static inline constexpr void call(FwdIter part_begin,
            std::size_t part_count, Token& tok, F&& op, Proj&& proj)
        {
            bool cancelled = false;
            util::const_loop_n<std::decay_t<ExPolicy>>(part_begin, part_count,
                tok, [&op, &cancelled, &proj](auto const& curr) {
                    if (!cancelled)
                    {
                        auto msk = HPX_INVOKE(op, HPX_INVOKE(proj, *curr));
                        if (hpx::parallel::traits::any_of(msk))
                        {
                            cancelled = true;
                        }
                    }
                });
            if (cancelled)
                tok.cancel();
        }

        template <typename FwdIter, typename Token, typename F, typename Proj>
        static inline constexpr void call(std::size_t base_idx,
            FwdIter part_begin, std::size_t part_count, Token& tok, F&& f,
            Proj&& proj)
        {
            if (tok.was_cancelled(base_idx))
                return;

            // stops at the first element satisfying f
            std::size_t const pos =
                util::const_loop_find_n<std::decay_t<ExPolicy>>(
                    part_begin, part_count, [&f, &proj](auto const& v) {
                        return HPX_INVOKE(f, HPX_INVOKE(proj, v));
                    });
            if (pos != part_count)
                tok.cancel(base_idx + pos);
        }
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iterator,
        typename Sentinel, typename Pred, typename Proj = hpx::identity>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            (std::is_same_v<Iterator, Sentinel> &&
                datapar_find_if_applies<ExPolicy, Iterator, Pred, Proj>()))
    HPX_HOST_DEVICE HPX_FORCEINLINE Iterator hpx_invoke(
        sequential_find_if_t<ExPolicy>, Iterator first, Sentinel last,
        Pred pred, Proj proj = Proj())
    {
        if constexpr (datapar_find_if_applies<ExPolicy, Iterator, Pred, Proj>())
        {
            return datapar_find_if<datapar_kernel_policy_t<ExPolicy>>::call(
                first, last,
                datapar_find_if_predicate<std::iter_value_t<Iterator>>(pred),
                hpx::identity{});
        }
        else if constexpr (
            hpx::parallel::util::detail::iterator_datapar_compatible<Iterator,
                traits::policy_datapar_backend_t<ExPolicy>>::value)
        {
            return datapar_find_if<ExPolicy>::call(first, last, pred, proj);
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_find_if<base_policy_type>(
                first, last, pred, proj);
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename Token, typename F, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_find_if_applies<ExPolicy, FwdIter, F, Proj>())
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_find_if_t<ExPolicy>, FwdIter part_begin,
        std::size_t part_count, Token& tok, F&& op, Proj&& proj)
    {
        if constexpr (datapar_find_if_applies<ExPolicy, FwdIter, F, Proj>())
        {
            return datapar_find_if<datapar_kernel_policy_t<ExPolicy>>::call(
                part_begin, part_count, tok,
                datapar_find_if_predicate<std::iter_value_t<FwdIter>>(op),
                hpx::identity{});
        }
        else
        {
            return datapar_find_if<ExPolicy>::call(part_begin, part_count, tok,
                HPX_FORWARD(F, op), HPX_FORWARD(Proj, proj));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename Token, typename F, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_find_if_applies<ExPolicy, FwdIter, F, Proj>())
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_find_if_t<ExPolicy>, std::size_t base_idx,
        FwdIter part_begin, std::size_t part_count, Token& tok, F&& op,
        Proj&& proj)
    {
        if constexpr (datapar_find_if_applies<ExPolicy, FwdIter, F, Proj>())
        {
            return datapar_find_if<datapar_kernel_policy_t<ExPolicy>>::call(
                base_idx, part_begin, part_count, tok,
                datapar_find_if_predicate<std::iter_value_t<FwdIter>>(op),
                hpx::identity{});
        }
        else
        {
            return datapar_find_if<ExPolicy>::call(base_idx, part_begin,
                part_count, tok, HPX_FORWARD(F, op), HPX_FORWARD(Proj, proj));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // Whether all lanes of r, a predicate's result for packs of type V, are
    // true. Results the backends' reductions don't take (see
    // datapar_mask_result) are negated first, which converts them to bool.
    template <typename V, typename R>
    [[nodiscard]] HPX_HOST_DEVICE HPX_FORCEINLINE bool datapar_all_true(
        R const& r) noexcept
    {
        if constexpr (datapar_mask_result<R, V>)
        {
            return hpx::parallel::traits::all_of(r);
        }
        else
        {
            return !hpx::parallel::traits::any_of(!r);
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_find_if_not
    {
        template <typename Iterator, typename Sentinel, typename Pred,
            typename Proj>
        static inline Iterator call(
            Iterator first, Sentinel last, Pred pred, Proj proj)
        {
            return datapar_find_position<ExPolicy>(first, last,
                util::detail::datapar_find_false{[&pred, &proj](auto const& v) {
                    return HPX_INVOKE(pred, HPX_INVOKE(proj, v));
                }});
        }

        template <typename FwdIter, typename Token, typename F, typename Proj>
        static inline constexpr void call(FwdIter part_begin,
            std::size_t part_count, Token& tok, F&& op, Proj&& proj)
        {
            bool cancelled = false;
            util::const_loop_n<std::decay_t<ExPolicy>>(part_begin, part_count,
                tok, [&op, &cancelled, &proj](auto const& curr) {
                    if (!cancelled)
                    {
                        using pack_type =
                            std::decay_t<decltype(HPX_INVOKE(proj, *curr))>;
                        if (!datapar_all_true<pack_type>(
                                HPX_INVOKE(op, HPX_INVOKE(proj, *curr))))
                        {
                            cancelled = true;
                        }
                    }
                });
            if (cancelled)
                tok.cancel();
        }

        template <typename FwdIter, typename Token, typename F, typename Proj>
        static inline constexpr void call(std::size_t base_idx,
            FwdIter part_begin, std::size_t part_count, Token& tok, F&& f,
            Proj&& proj)
        {
            if (tok.was_cancelled(base_idx))
                return;

            // stops at the first element not satisfying f
            std::size_t const pos =
                util::const_loop_find_n<std::decay_t<ExPolicy>>(part_begin,
                    part_count,
                    util::detail::datapar_find_false{
                        [&f, &proj](auto const& v) {
                            return HPX_INVOKE(f, HPX_INVOKE(proj, v));
                        }});
            if (pos != part_count)
                tok.cancel(base_idx + pos);
        }
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iterator,
        typename Sentinel, typename Pred, typename Proj = hpx::identity>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            (std::is_same_v<Iterator, Sentinel> &&
                datapar_find_if_applies<ExPolicy, Iterator, Pred, Proj>()))
    HPX_HOST_DEVICE HPX_FORCEINLINE Iterator hpx_invoke(
        sequential_find_if_not_t<ExPolicy>, Iterator first, Sentinel last,
        Pred pred, Proj proj = Proj())
    {
        if constexpr (datapar_find_if_applies<ExPolicy, Iterator, Pred, Proj>())
        {
            return datapar_find_if_not<datapar_kernel_policy_t<ExPolicy>>::call(
                first, last,
                datapar_find_if_predicate<std::iter_value_t<Iterator>>(pred),
                hpx::identity{});
        }
        else if constexpr (
            hpx::parallel::util::detail::iterator_datapar_compatible<Iterator,
                traits::policy_datapar_backend_t<ExPolicy>>::value)
        {
            return datapar_find_if_not<ExPolicy>::call(first, last, pred, proj);
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_find_if_not<base_policy_type>(
                first, last, pred, proj);
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename Token, typename F, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_find_if_applies<ExPolicy, FwdIter, F, Proj>())
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_find_if_not_t<ExPolicy>, FwdIter part_begin,
        std::size_t part_count, Token& tok, F&& op, Proj&& proj)
    {
        if constexpr (datapar_find_if_applies<ExPolicy, FwdIter, F, Proj>())
        {
            return datapar_find_if_not<datapar_kernel_policy_t<ExPolicy>>::call(
                part_begin, part_count, tok,
                datapar_find_if_predicate<std::iter_value_t<FwdIter>>(op),
                hpx::identity{});
        }
        else
        {
            return datapar_find_if_not<ExPolicy>::call(part_begin, part_count,
                tok, HPX_FORWARD(F, op), HPX_FORWARD(Proj, proj));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename Token, typename F, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_find_if_applies<ExPolicy, FwdIter, F, Proj>())
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_find_if_not_t<ExPolicy>, std::size_t base_idx,
        FwdIter part_begin, std::size_t part_count, Token& tok, F&& op,
        Proj&& proj)
    {
        if constexpr (datapar_find_if_applies<ExPolicy, FwdIter, F, Proj>())
        {
            return datapar_find_if_not<datapar_kernel_policy_t<ExPolicy>>::call(
                base_idx, part_begin, part_count, tok,
                datapar_find_if_predicate<std::iter_value_t<FwdIter>>(op),
                hpx::identity{});
        }
        else
        {
            return datapar_find_if_not<ExPolicy>::call(base_idx, part_begin,
                part_count, tok, HPX_FORWARD(F, op), HPX_FORWARD(Proj, proj));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // Whether find_end called with ExPolicy searches with
    // datapar_find_end_kernel (below): for the vectorpack policies where the
    // iterators and the predicate allow it (see datapar_zip_predicate; they
    // call the predicate with packs), for the others where
    // datapar_equality_applies does (they replace a known comparison by the
    // operation of hpx::parallel::detail that compares packs, and call a
    // predicate marked with hpx::simd_safe with packs). The
    // kernel calls the predicate with packs of the lane count the policy asks
    // for, so the predicate is checked with those. Volatile ranges keep the
    // scalar loop: the kernel reads the elements through pointers to const.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Iter2, typename Pred, typename Proj1 = hpx::identity,
        typename Proj2 = hpx::identity>
    constexpr bool datapar_find_end_kernel_applies() noexcept
    {
        using zip_iterator = hpx::util::zip_iterator<Iter1, Iter2>;
        if constexpr (hpx::is_vectorpack_execution_policy_v<
                          std::decay_t<ExPolicy>>)
        {
            // (nested, the pack types are named only for datapar compatible
            // ranges)
            if constexpr (util::detail::iterator_datapar_compatible_v<
                              zip_iterator,
                              traits::policy_datapar_backend_t<ExPolicy>>)
            {
                using predicate = datapar_zip_predicate<zip_iterator,
                    std::decay_t<Pred>, std::decay_t<Proj1>,
                    std::decay_t<Proj2>, datapar_kernel_packs_t<ExPolicy>>;
                return predicate::is_known || predicate::accepts_packs;
            }
            else
            {
                return false;
            }
        }
        else
        {
            return datapar_equality_applies<ExPolicy, Iter1, Iter2, Pred, Proj1,
                Proj2>();
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // The last position p < candidates where the n elements starting at
    // first + p match [needle, needle + n), or candidates (1 <= n, and the
    // range holds candidates + n - 1 elements). Elements match if the
    // predicate, called with the projected elements, gives true; it is called
    // with packs of the lane count ExPolicy asks for (single elements in
    // packs of one lane at the ends). Walks the positions from the back in
    // such packs: the positions of a pack whose first element matches the
    // first one of the needle and whose last element matches its last one
    // (a mask, candidates_at) are checked further, from the back, the
    // elements between the first and the last with datapar_equal_binary.
    // The predicate is thus called at most n times per position, counting a
    // call with packs once. The packs are walked in a loop of their own
    // (skip_back), which calls nothing for the positions. stop is asked
    // before every run of at most 64 packs with the highest position not yet
    // checked; it returns true if a match after it has been found elsewhere.
    // first_match does the same from the front (skip_forward), for search: it
    // returns the first matching position, and stop is asked with the lowest
    // position not yet checked and returns true if a match before it has
    // been found.
    HPX_CXX_CORE_EXPORT template <typename T1, typename T2 = T1,
        typename ExPolicy = hpx::execution::simd_policy>
    struct datapar_find_end_kernel
    {
        using packs = traits::policy_datapar_packs_t<ExPolicy>;

        using V1 = traits::datapar_pack_t<packs, T1>;
        using V2 = traits::datapar_pack_t<packs, T2>;
        using S1 = traits::datapar_pack_t<packs, T1, 1>;
        using S2 = traits::datapar_pack_t<packs, T2, 1>;

        static constexpr std::size_t size = traits::vector_pack_size_v<V1>;
        static_assert(size == traits::vector_pack_size_v<V2>,
            "the packs of both ranges need the same number of lanes");

        template <typename Pred, typename Proj1, typename Proj2>
        [[nodiscard]] static bool element_matches(
            T1 const* a, T2 const* b, Pred& pred, Proj1& proj1, Proj2& proj2)
        {
            S1 const x(traits::vector_pack_load<S1, T1>::unaligned(a));
            S2 const y(traits::vector_pack_load<S2, T2>::unaligned(b));
            return traits::all_of(
                HPX_INVOKE(pred, HPX_INVOKE(proj1, x), HPX_INVOKE(proj2, y)));
        }

        template <typename Pred, typename Proj1, typename Proj2>
        [[nodiscard]] static bool matches_at(T1 const* first,
            std::size_t const p, T2 const* needle, std::size_t const n,
            Pred& pred, Proj1& proj1, Proj2& proj2)
        {
            if (!element_matches(first + p, needle, pred, proj1, proj2))
            {
                return false;
            }
            if (n == 1)
            {
                return true;
            }
            if (!element_matches(
                    first + p + n - 1, needle + n - 1, pred, proj1, proj2))
            {
                return false;
            }
            return interior_matches(first, p, needle, n, pred, proj1, proj2);
        }

        // Whether the elements between the first and the last of the n
        // starting at first + p match those of the needle.
        template <typename Pred, typename Proj1, typename Proj2>
        [[nodiscard]] static bool interior_matches(T1 const* first,
            std::size_t const p, T2 const* needle, std::size_t const n,
            Pred& pred, Proj1& proj1, Proj2& proj2)
        {
            return n <= 2 ||
                datapar_equal_binary<ExPolicy>::call(first + p + 1,
                    first + p + n - 1, needle + 1, needle + n - 1, pred, proj1,
                    proj2);
        }

        // The mask of the positions [q, q + size) that start with an element
        // matching the first one of the needle and end with an element
        // matching its last one (for n == 1 both are the same element).
        template <typename Pred, typename Proj1, typename Proj2>
        [[nodiscard]] static auto candidates_at(T1 const* first,
            std::size_t const q, std::size_t const n, V2 const& front,
            V2 const& back, Pred& pred, Proj1& proj1, Proj2& proj2)
        {
            T1 const* p1 = first + q;
            V1 const a(traits::vector_pack_load<V1, T1>::unaligned(p1));
            auto const starts = HPX_INVOKE(
                pred, HPX_INVOKE(proj1, a), HPX_INVOKE(proj2, front));
            using mask_type = std::decay_t<decltype(starts)>;
            if (n == 1 || !traits::any_of(starts))
            {
                return starts;
            }
            T1 const* p2 = first + q + n - 1;
            V1 const b(traits::vector_pack_load<V1, T1>::unaligned(p2));
            return mask_type(starts &&
                HPX_INVOKE(
                    pred, HPX_INVOKE(proj1, b), HPX_INVOKE(proj2, back)));
        }

        // Walks the packs of positions below top down to lowest (top - lowest
        // is a multiple of size) until one has candidates (candidates_at):
        // returns the end of that pack and stores its candidates in found,
        // returns lowest if none has. The candidates are checked by the
        // caller, outside this loop.
        template <typename Mask, typename Pred, typename Proj1, typename Proj2>
        [[nodiscard]] static std::size_t skip_back(T1 const* first,
            std::size_t top, std::size_t const lowest, std::size_t const n,
            V2 const& front, V2 const& back, Mask& found, Pred& pred,
            Proj1& proj1, Proj2& proj2)
        {
            while (top != lowest)
            {
                top -= size;
                found = candidates_at(
                    first, top, n, front, back, pred, proj1, proj2);
                if (traits::any_of(found))
                {
                    return top + size;
                }
            }
            return lowest;
        }

        // Walks the packs of positions from q up to highest (highest - q is
        // a multiple of size) until one has candidates (candidates_at):
        // returns the start of that pack and stores its candidates in found,
        // returns highest if none has. The candidates are checked by the
        // caller, outside this loop.
        template <typename Mask, typename Pred, typename Proj1, typename Proj2>
        [[nodiscard]] static std::size_t skip_forward(T1 const* first,
            std::size_t q, std::size_t const highest, std::size_t const n,
            V2 const& front, V2 const& back, Mask& found, Pred& pred,
            Proj1& proj1, Proj2& proj2)
        {
            for (/* */; q != highest; q += size)
            {
                found =
                    candidates_at(first, q, n, front, back, pred, proj1, proj2);
                if (traits::any_of(found))
                {
                    return q;
                }
            }
            return highest;
        }

        template <typename Stop, typename Pred, typename Proj1, typename Proj2>
        [[nodiscard]] static std::size_t call(T1 const* first,
            std::size_t const candidates, T2 const* needle, std::size_t const n,
            Stop&& stop, Pred& pred, Proj1& proj1, Proj2& proj2)
        {
            // (projected in each call, the predicate gets what
            // datapar_pack_predicate checks)
            V2 const front(needle[0]);
            V2 const back(needle[n - 1]);

            using mask_type = decltype(candidates_at(
                first, 0, n, front, back, pred, proj1, proj2));
            mask_type found{};

            std::size_t q = candidates;
            while (q >= size)
            {
                if (stop(q - 1))
                {
                    return candidates;
                }

                // at most 64 packs between the questions to stop
                std::size_t const run = q / size < 64 ? q / size : 64;
                std::size_t const lowest = q - run * size;
                std::size_t const top = skip_back(first, q, lowest, n, front,
                    back, found, pred, proj1, proj2);
                if (top == lowest)
                {
                    q = lowest;
                    continue;
                }

                // the candidates, from the back; their first and last
                // elements match
                q = top - size;
                for (std::size_t lane = size; lane != 0; --lane)
                {
                    if (traits::test_lane(found, lane - 1) &&
                        interior_matches(
                            first, q + lane - 1, needle, n, pred, proj1, proj2))
                    {
                        return q + lane - 1;
                    }
                }
            }

            if (q != 0 && stop(q - 1))
            {
                return candidates;
            }
            while (q != 0)
            {
                --q;
                if (matches_at(first, q, needle, n, pred, proj1, proj2))
                {
                    return q;
                }
            }
            return candidates;
        }

        template <typename Stop, typename Pred, typename Proj1, typename Proj2>
        [[nodiscard]] static std::size_t first_match(T1 const* first,
            std::size_t const candidates, T2 const* needle, std::size_t const n,
            Stop&& stop, Pred& pred, Proj1& proj1, Proj2& proj2)
        {
            V2 const front(needle[0]);
            V2 const back(needle[n - 1]);

            using mask_type = decltype(candidates_at(
                first, 0, n, front, back, pred, proj1, proj2));
            mask_type found{};

            std::size_t q = 0;
            while (candidates - q >= size)
            {
                if (stop(q))
                {
                    return candidates;
                }

                // at most 64 packs between the questions to stop
                std::size_t const left = (candidates - q) / size;
                std::size_t const highest = q + (left < 64 ? left : 64) * size;
                std::size_t const start = skip_forward(first, q, highest, n,
                    front, back, found, pred, proj1, proj2);
                if (start == highest)
                {
                    q = highest;
                    continue;
                }

                // the candidates, from the front; their first and last
                // elements match
                for (std::size_t lane = 0; lane != size; ++lane)
                {
                    if (traits::test_lane(found, lane) &&
                        interior_matches(
                            first, start + lane, needle, n, pred, proj1, proj2))
                    {
                        return start + lane;
                    }
                }
                q = start + size;
            }

            if (q != candidates && stop(q))
            {
                return candidates;
            }
            for (; q != candidates; ++q)
            {
                if (matches_at(first, q, needle, n, pred, proj1, proj2))
                {
                    return q;
                }
            }
            return candidates;
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // find_end with datapar_find_end_kernel (see above), on
    // contiguous ranges.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_find_end_t
    {
        template <typename Iter1, typename Iter2, typename Stop, typename Pred,
            typename Proj1, typename Proj2>
        [[nodiscard]] static std::size_t position(Iter1 first,
            std::size_t const candidates, Iter2 needle, std::size_t const n,
            Stop&& stop, Pred& op, Proj1& proj1, Proj2& proj2)
        {
            using kernel_type =
                datapar_find_end_kernel<std::iter_value_t<Iter1>,
                    std::iter_value_t<Iter2>, std::decay_t<ExPolicy>>;
            return kernel_type::call(hpx::util::get_unwrapped(first),
                candidates, hpx::util::get_unwrapped(needle), n, stop, op,
                proj1, proj2);
        }

        template <typename Iter1, typename Sent1, typename Iter2,
            typename Sent2, typename Pred, typename Proj1, typename Proj2>
        static Iter1 call(Iter1 first1, Sent1 last1, Iter2 first2, Sent2 last2,
            Pred&& op, Proj1&& proj1, Proj2&& proj2)
        {
            auto const count = static_cast<std::size_t>(
                hpx::parallel::detail::distance(first1, last1));
            auto const diff = static_cast<std::size_t>(
                hpx::parallel::detail::distance(first2, last2));

            // an empty or a too long sequence is not found
            if (diff == 0 || diff > count)
            {
                return detail::advance_to_sentinel(first1, last1);
            }

            std::size_t const candidates = count - diff + 1;
            std::size_t const pos = position(
                first1, candidates, first2, diff,
                [](std::size_t) noexcept { return false; }, op, proj1, proj2);
            if (pos == candidates)
            {
                return detail::advance_to_sentinel(first1, last1);
            }
            return std::next(first1, static_cast<std::ptrdiff_t>(pos));
        }

        // A part of a partitioned find_end: it searches its positions from
        // the back, stops once a part after it has found a match, and records
        // the position of its own last match.
        template <typename Iter1, typename Iter2, typename Token, typename Pred,
            typename Proj1, typename Proj2>
        static void call(Iter1 it, Iter2 first2, std::size_t const base_idx,
            std::size_t const part_size, std::size_t const diff, Token& tok,
            Pred&& op, Proj1&& proj1, Proj2&& proj2)
        {
            if (diff == 0)
            {
                return;
            }

            using data_type = decltype(tok.get_data());
            std::size_t const pos = position(
                it, part_size, first2, diff,
                [&tok, base_idx](std::size_t const top) {
                    return tok.was_cancelled(
                        static_cast<data_type>(base_idx + top));
                },
                op, proj1, proj2);
            if (pos != part_size)
            {
                tok.cancel(static_cast<data_type>(base_idx + pos));
            }
        }
    };

    // The vectorpack policies call the predicate with packs where the
    // iterators and the predicate allow it (datapar_zip_predicate_applies).
    // The other policies run the same kernel with to_simd(policy) where
    // datapar_equality_applies accepts the call and both ranges are sized
    // (the kernel measures them before searching); a known comparison is then
    // replaced by the operation of hpx::parallel::detail that compares packs,
    // a predicate marked with hpx::simd_safe is called with packs (see
    // datapar/known_operations.hpp).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Sent1, typename Iter2, typename Sent2, typename Pred,
        typename Proj1, typename Proj2>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            (datapar_equality_applies<ExPolicy, Iter1, Iter2, Pred, Proj1,
                 Proj2>() &&
                std::sized_sentinel_for<Sent1, Iter1> &&
                std::sized_sentinel_for<Sent2, Iter2>) )
    HPX_HOST_DEVICE HPX_FORCEINLINE Iter1 hpx_invoke(
        sequential_find_end_t<ExPolicy>, Iter1 first1, Sent1 last1,
        Iter2 first2, Sent2 last2, Pred&& op, Proj1&& proj1, Proj2&& proj2)
    {
        using zip_iterator = hpx::util::zip_iterator<Iter1, Iter2>;
        if constexpr (datapar_find_end_kernel_applies<ExPolicy, Iter1, Iter2,
                          Pred, Proj1, Proj2>())
        {
            return datapar_find_end_t<datapar_kernel_policy_t<ExPolicy>>::call(
                first1, last1, first2, last2,
                datapar_zip_predicate_of<zip_iterator, Proj1, Proj2>(
                    HPX_FORWARD(Pred, op)),
                hpx::traits::identity_projection_for(HPX_FORWARD(Proj1, proj1)),
                hpx::traits::identity_projection_for(
                    HPX_FORWARD(Proj2, proj2)));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_find_end<base_policy_type>(first1, last1, first2,
                last2, HPX_FORWARD(Pred, op), HPX_FORWARD(Proj1, proj1),
                HPX_FORWARD(Proj2, proj2));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Iter2, typename Token, typename Pred, typename Proj1,
        typename Proj2>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_equality_applies<ExPolicy, Iter1, Iter2, Pred, Proj1,
                Proj2>())
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_find_end_t<ExPolicy>, Iter1 it, Iter2 first2,
        std::size_t base_idx, std::size_t part_size, std::size_t diff,
        Token& tok, Pred&& op, Proj1&& proj1, Proj2&& proj2)
    {
        using zip_iterator = hpx::util::zip_iterator<Iter1, Iter2>;
        if constexpr (datapar_find_end_kernel_applies<ExPolicy, Iter1, Iter2,
                          Pred, Proj1, Proj2>())
        {
            datapar_find_end_t<datapar_kernel_policy_t<ExPolicy>>::call(it,
                first2, base_idx, part_size, diff, tok,
                datapar_zip_predicate_of<zip_iterator, Proj1, Proj2>(
                    HPX_FORWARD(Pred, op)),
                hpx::traits::identity_projection_for(HPX_FORWARD(Proj1, proj1)),
                hpx::traits::identity_projection_for(
                    HPX_FORWARD(Proj2, proj2)));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_find_end<base_policy_type>(it, first2, base_idx,
                part_size, diff, tok, HPX_FORWARD(Pred, op),
                HPX_FORWARD(Proj1, proj1), HPX_FORWARD(Proj2, proj2));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // Whether find_first_of called with ExPolicy on ranges of Iter1 and Iter2
    // takes datapar_find_first_of: for the vectorpack policies, a predicate
    // that accepts the packs of the policy's lanes (the kernel calls it with
    // those, not with native packs), for the other policies the known
    // comparisons and marked predicates datapar_equality_applies admits.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Iter2, typename Pred, typename Proj1, typename Proj2>
    constexpr bool datapar_find_first_of_applies() noexcept
    {
        if constexpr (hpx::is_vectorpack_execution_policy_v<
                          std::decay_t<ExPolicy>>)
        {
            return datapar_zip_predicate_applies<ExPolicy,
                hpx::util::zip_iterator<Iter1, Iter2>, Pred, Proj1, Proj2>();
        }
        else
        {
            return datapar_equality_applies<ExPolicy, Iter1, Iter2, Pred, Proj1,
                Proj2>();
        }
    }

    // find_first_of with packs of the range: each pack is compared with every
    // element of [s_first, s_last) (broadcast to a pack), and the first lane
    // that matches one of them is the result. The predicate is called with
    // the projected pack and the projected broadcast element (packs of one
    // lane at the ends of the range).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_find_first_of
    {
        // The function const_loop_find_n calls with each pack of the range:
        // the mask of the needle element whose first match comes first, the
        // lane of that match is the first lane that matches any of them.
        // The packs of the needle elements are of the kind of v: those of
        // the policy's lanes (native packs for 0), or packs of one lane at
        // the ends. [s_first, s_last) must not be empty.
        template <typename FwdIter2, typename Sent2, typename Pred,
            typename Proj1, typename Proj2>
        static auto first_match(FwdIter2 s_first, Sent2 s_last, Pred& op,
            Proj1& proj1, Proj2& proj2)
        {
            using T2 = std::iter_value_t<FwdIter2>;
            return [=, &op, &proj1, &proj2](auto const& v) {
                constexpr std::size_t lanes =
                    traits::vector_pack_size_v<std::decay_t<decltype(v)>>;
                using packs = traits::policy_datapar_packs_t<ExPolicy>;
                using V2 = traits::datapar_pack_t<packs, T2,
                    lanes == 1 ? 1 : packs::lanes>;

                auto&& pv = HPX_INVOKE(proj1, v);
                FwdIter2 s = s_first;
                auto best = HPX_INVOKE(op, pv, HPX_INVOKE(proj2, V2(*s)));
                int match = traits::find_first_of(best);
                for (++s; match != 0 && s != s_last; ++s)
                {
                    auto found = HPX_INVOKE(op, pv, HPX_INVOKE(proj2, V2(*s)));
                    int const offset = traits::find_first_of(found);
                    if (offset != -1 && (match == -1 || offset < match))
                    {
                        match = offset;
                        best = HPX_MOVE(found);
                    }
                }
                return best;
            };
        }

        template <std::size_t Count, typename Iter, typename Needle>
        static std::size_t scan_short(
            Iter first, std::size_t count, Needle needles)
        {
            using value_type = std::iter_value_t<Iter>;
            using packs = traits::policy_datapar_packs_t<ExPolicy>;
            using pack = traits::datapar_pack_t<packs, value_type>;
            std::array<pack, Count> broadcasts;
            std::array<value_type, Count> keys;
            for (std::size_t i = 0; i != Count; ++i)
            {
                keys[i] = needles[i];
                broadcasts[i] = pack(keys[i]);
            }

            return util::const_loop_find_n<ExPolicy>(
                first, count, [&](auto const& values) {
                    using current_pack = std::decay_t<decltype(values)>;
                    if constexpr (std::is_same_v<current_pack, pack>)
                    {
                        auto mask = values == broadcasts[0];
                        for (std::size_t i = 1; i != Count; ++i)
                            mask = mask || (values == broadcasts[i]);
                        return mask;
                    }
                    else
                    {
                        auto mask = values == current_pack(keys[0]);
                        for (std::size_t i = 1; i != Count; ++i)
                            mask = mask || (values == current_pack(keys[i]));
                        return mask;
                    }
                });
        }

        template <typename Iter, typename Needle, typename Sent, typename Pred,
            typename Proj1, typename Proj2>
        static std::size_t scan(Iter first, std::size_t count, Needle needles,
            Sent end, Pred& pred, Proj1& proj1, Proj2& proj2)
        {
            using value_type = std::iter_value_t<Iter>;
            // Measurements favored combined masks for 2- and 4-byte keys
            // and scans of at least 64 elements.
            if constexpr (std::contiguous_iterator<Iter> &&
                std::contiguous_iterator<Needle> &&
                std::sized_sentinel_for<Sent, Needle> &&
                std::is_integral_v<value_type> &&
                (sizeof(value_type) == 2 || sizeof(value_type) == 4) &&
                std::is_same_v<value_type, std::iter_value_t<Needle>> &&
                !std::is_volatile_v<
                    std::remove_reference_t<std::iter_reference_t<Needle>>> &&
                !std::is_volatile_v<
                    std::remove_reference_t<std::iter_reference_t<Iter>>> &&
                datapar_equality_v<Pred, value_type> &&
                datapar_identity_v<Proj1> && datapar_identity_v<Proj2>)
            {
                if (count >= 64)
                {
                    auto const length = end - needles;
                    // Keep immediate hits on the first needle cheap.
                    if (length >= 2 && length <= 4 && *first == *needles)
                        return 0;

                    switch (length)
                    {
                    case 2:
                        return scan_short<2>(first, count, needles);
                    case 3:
                        return scan_short<3>(first, count, needles);
                    case 4:
                        return scan_short<4>(first, count, needles);
                    }
                }
            }
            return util::const_loop_find_n<ExPolicy>(
                first, count, first_match(needles, end, pred, proj1, proj2));
        }

        template <typename InIter1, typename Sent1, typename InIter2,
            typename Sent2, typename Pred, typename Proj1, typename Proj2>
        static InIter1 call(InIter1 first, Sent1 last, InIter2 s_first,
            Sent2 s_last, Pred&& op, Proj1&& proj1, Proj2&& proj2)
        {
            auto const count = static_cast<std::size_t>(
                hpx::parallel::detail::distance(first, last));
            if (count != 0 && s_first != s_last)
            {
                // stops at the first pack with a match
                std::advance(first,
                    scan(first, count, s_first, s_last, op, proj1, proj2));
            }
            else
            {
                std::advance(first, count);
            }
            return first;
        }

        template <typename FwdIter, typename FwdIter2, typename Sent2,
            typename Token, typename Pred, typename Proj1, typename Proj2>
        static void call(FwdIter it, FwdIter2 s_first, Sent2 s_last,
            std::size_t base_idx, std::size_t part_size, Token& tok, Pred&& op,
            Proj1&& proj1, Proj2&& proj2)
        {
            if (s_first == s_last || tok.was_cancelled(base_idx))
            {
                return;
            }

            // stops at the first pack with a match
            std::size_t const pos =
                scan(it, part_size, s_first, s_last, op, proj1, proj2);
            if (pos != part_size)
            {
                tok.cancel(base_idx + pos);
            }
        }
    };

    // The vectorpack policies take datapar_find_first_of where the iterators
    // and the predicate allow it (datapar_zip_predicate_applies); the other
    // policies where datapar_equality_applies accepts the call (see
    // datapar/known_operations.hpp).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter1,
        typename Sent1, typename InIter2, typename Sent2, typename Pred,
        typename Proj1, typename Proj2>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_equality_applies<ExPolicy, InIter1, InIter2, Pred, Proj1,
                Proj2>())
    HPX_HOST_DEVICE HPX_FORCEINLINE InIter1 hpx_invoke(
        sequential_find_first_of_t<ExPolicy>, InIter1 first, Sent1 last,
        InIter2 s_first, Sent2 s_last, Pred&& op, Proj1&& proj1, Proj2&& proj2)
    {
        if constexpr (datapar_find_first_of_applies<ExPolicy, InIter1, InIter2,
                          Pred, Proj1, Proj2>())
        {
            using zip_iterator = hpx::util::zip_iterator<InIter1, InIter2>;
            return datapar_find_first_of<
                datapar_kernel_policy_t<ExPolicy>>::call(first, last, s_first,
                s_last,
                datapar_zip_predicate_of<zip_iterator, Proj1, Proj2>(
                    HPX_FORWARD(Pred, op)),
                hpx::traits::identity_projection_for(HPX_FORWARD(Proj1, proj1)),
                hpx::traits::identity_projection_for(
                    HPX_FORWARD(Proj2, proj2)));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_find_first_of<base_policy_type>(first, last,
                s_first, s_last, HPX_FORWARD(Pred, op),
                HPX_FORWARD(Proj1, proj1), HPX_FORWARD(Proj2, proj2));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename FwdIter2, typename Sent2, typename Token, typename Pred,
        typename Proj1, typename Proj2>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_equality_applies<ExPolicy, FwdIter, FwdIter2, Pred, Proj1,
                Proj2>())
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_find_first_of_t<ExPolicy>, FwdIter it, FwdIter2 s_first,
        Sent2 s_last, std::size_t base_idx, std::size_t part_size, Token& tok,
        Pred&& op, Proj1&& proj1, Proj2&& proj2)
    {
        if constexpr (datapar_find_first_of_applies<ExPolicy, FwdIter, FwdIter2,
                          Pred, Proj1, Proj2>())
        {
            using zip_iterator = hpx::util::zip_iterator<FwdIter, FwdIter2>;
            return datapar_find_first_of<
                datapar_kernel_policy_t<ExPolicy>>::call(it, s_first, s_last,
                base_idx, part_size, tok,
                datapar_zip_predicate_of<zip_iterator, Proj1, Proj2>(
                    HPX_FORWARD(Pred, op)),
                hpx::traits::identity_projection_for(HPX_FORWARD(Proj1, proj1)),
                hpx::traits::identity_projection_for(
                    HPX_FORWARD(Proj2, proj2)));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_find_first_of<base_policy_type>(it, s_first,
                s_last, base_idx, part_size, tok, HPX_FORWARD(Pred, op),
                HPX_FORWARD(Proj1, proj1), HPX_FORWARD(Proj2, proj2));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // find_last, find_last_if and find_last_if_not

    // The packs of elements of Iter the kernel runs with for ExPolicy.
    template <typename ExPolicy, typename Iter>
    using datapar_find_last_pack_t =
        traits::datapar_pack_t<datapar_kernel_packs_t<ExPolicy>,
            std::iter_value_t<Iter>>;

    // Whether the kernel can run with ExPolicy on a range of Iter: for
    // contiguous, non-volatile ranges of value types the backend puts into
    // packs of 2 to 64 lanes (the last lane is found in the bits of the mask).
    template <typename ExPolicy, typename Iter>
    constexpr bool datapar_find_last_range_applies() noexcept
    {
        // (nested, the value type is named only for contiguous iterators)
        if constexpr (datapar_policy_takes_kernel_v<ExPolicy> &&
            hpx::traits::is_contiguous_iterator_v<Iter>)
        {
            using value_type = std::iter_value_t<Iter>;
            if constexpr (!std::is_volatile_v<std::remove_reference_t<
                              std::iter_reference_t<Iter>>> &&
                datapar_kernel_value_type_v<value_type,
                    traits::policy_datapar_backend_t<ExPolicy>> &&
                util::detail::iterator_datapar_compatible_v<Iter,
                    traits::policy_datapar_backend_t<ExPolicy>>)
            {
                using pack = datapar_find_last_pack_t<ExPolicy, Iter>;
                if constexpr (traits::is_vector_pack_v<pack>)
                {
                    return traits::vector_pack_size_v<pack> > 1 &&
                        traits::vector_pack_size_v<pack> <= 64;
                }
            }
        }
        return false;
    }

    // Whether find_last compares packs with a value of type T: an arithmetic
    // one that the comparison with an element converts to the element type,
    // without projection (see datapar_find_applies).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename T,
        typename Proj>
    constexpr bool datapar_find_last_applies() noexcept
    {
        if constexpr (datapar_find_last_range_applies<ExPolicy, Iter>())
        {
            using value_type = std::iter_value_t<Iter>;
            using U = std::remove_cvref_t<T>;
            if constexpr (!std::is_volatile_v<std::remove_reference_t<T>> &&
                std::is_arithmetic_v<U> && datapar_identity_v<Proj>)
            {
                return std::is_same_v<std::common_type_t<value_type, U>,
                    value_type>;
            }
        }
        return false;
    }

    // The predicate the kernel calls (see datapar_find_if_predicate), which
    // compares packs for a comparison bound to a value if the elements reach
    // the predicate unchanged.
    template <typename T, typename Proj, typename Pred>
    constexpr decltype(auto) datapar_find_last_predicate(Pred const& pred)
    {
        if constexpr (datapar_identity_v<Proj>)
        {
            return datapar_find_if_predicate<T>(pred);
        }
        else
        {
            return Pred(pred);
        }
    }

    // Whether find_last_if and find_last_if_not run the kernel: for the
    // vectorpack policies with all predicates that give the mask of a pack, for
    // the others as datapar_find_if_applies says.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Pred, typename Proj>
    constexpr bool datapar_find_last_if_applies() noexcept
    {
        if constexpr (datapar_find_last_range_applies<ExPolicy, Iter>())
        {
            if constexpr (!hpx::is_vectorpack_execution_policy_v<ExPolicy>)
            {
                return datapar_find_if_applies<ExPolicy, Iter, Pred, Proj>();
            }
            else if constexpr (std::copy_constructible<Pred> &&
                std::copy_constructible<Proj>)
            {
                using pack = datapar_find_last_pack_t<ExPolicy, Iter>;
                using predicate =
                    std::decay_t<decltype(datapar_find_last_predicate<
                        std::iter_value_t<Iter>, Proj>(
                        std::declval<Pred const&>()))>;
                return requires(predicate& pred,
                    datapar_kernel_projection_t<Proj>& proj, pack const& v) {
                    requires std::is_same_v<
                        std::remove_cvref_t<decltype(HPX_INVOKE(
                            pred, HPX_INVOKE(proj, v)))>,
                        traits::vector_pack_mask_type_t<pack>>;
                };
            }
        }
        return false;
    }

    // The position of the last element of [first, first + count) for which f
    // gives true, count if there is none. f gets packs, starting with the last
    // one, then the elements in front of them one by one. The elements are only
    // read.
    template <typename Pack, typename T, typename F>
    HPX_HOST_DEVICE HPX_FORCEINLINE std::size_t datapar_find_last_n(
        T* first, std::size_t const count, F&& f)
    {
        constexpr std::size_t lanes = traits::vector_pack_size_v<Pack>;

        std::size_t pos = count;
        for (/**/; pos >= lanes; pos -= lanes)
        {
            T* it = first + (pos - lanes);
            auto const found = f(traits::vector_pack_load<Pack,
                std::remove_const_t<T>>::unaligned(it));
            if (HPX_UNLIKELY(traits::any_of(found)))
            {
                // the highest bit that is set is the last lane
                return pos - lanes +
                    static_cast<std::size_t>(std::bit_width(
                        traits::vector_pack_mask_to_bits(found))) -
                    1;
            }
        }

        while (pos != 0)
        {
            --pos;
            if (f(first[pos]))
            {
                return pos;
            }
        }
        return count;
    }

    // f is called with the elements of [first, last), the position found is
    // returned as an iterator.
    template <typename ExPolicy, typename Iterator, typename Sentinel,
        typename F>
    HPX_HOST_DEVICE HPX_FORCEINLINE Iterator datapar_find_last(
        Iterator first, Sentinel last, F&& f)
    {
        std::size_t const pos =
            datapar_find_last_n<datapar_find_last_pack_t<ExPolicy, Iterator>>(
                std::to_address(first), static_cast<std::size_t>(last - first),
                f);
        return std::next(
            first, static_cast<std::iter_difference_t<Iterator>>(pos));
    }

    // The same for a part of the parallel algorithms, the position goes into
    // the token.
    template <typename ExPolicy, typename FwdIter, typename Token, typename F>
    HPX_HOST_DEVICE HPX_FORCEINLINE void datapar_find_last_part(
        std::size_t const base_idx, FwdIter part_begin,
        std::size_t const part_count, Token& tok, F&& f)
    {
        // a later part has found a match already
        if (tok.was_cancelled(base_idx))
            return;

        std::size_t const pos =
            datapar_find_last_n<datapar_find_last_pack_t<ExPolicy, FwdIter>>(
                std::to_address(part_begin), part_count, f);
        if (pos != part_count)
            tok.cancel(base_idx + pos);
    }

    // What the kernels call with the packs and the elements: whether they are
    // equal to a value, or whether a predicate gives Expected for them.
    template <typename Iter, typename T>
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr auto datapar_find_last_equal(
        T const& val)
    {
        return [value = static_cast<std::iter_value_t<Iter>>(val)](
                   auto const& v) { return v == value; };
    }

    template <bool Expected, typename Iter, typename Pred, typename Proj>
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr auto datapar_find_last_test(
        Pred const& pred, Proj const& proj)
    {
        return [p = datapar_find_last_predicate<std::iter_value_t<Iter>, Proj>(
                    pred),
                   q = datapar_kernel_projection_t<Proj>(
                       hpx::traits::identity_projection_for(proj))](
                   auto const& v) mutable {
            if constexpr (Expected)
            {
                return HPX_INVOKE(p, HPX_INVOKE(q, v));
            }
            else
            {
                return !HPX_INVOKE(p, HPX_INVOKE(q, v));
            }
        };
    }

    // All policies take the kernel where it applies, and otherwise search
    // element by element.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iterator,
        typename Sentinel, typename T, typename Proj = hpx::identity>
        requires(std::sized_sentinel_for<Sentinel, Iterator> &&
            datapar_find_last_applies<ExPolicy, Iterator, T,
                std::decay_t<Proj>>())
    HPX_HOST_DEVICE HPX_FORCEINLINE Iterator hpx_invoke(
        sequential_find_last_t<ExPolicy>, Iterator first, Sentinel last,
        T const& val, Proj&& = Proj())
    {
        return datapar_find_last<ExPolicy>(
            first, last, datapar_find_last_equal<Iterator>(val));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename Token, typename T, typename Proj>
        requires(datapar_find_last_applies<ExPolicy, FwdIter, T,
            std::decay_t<Proj>>())
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_find_last_t<ExPolicy>, std::size_t base_idx,
        FwdIter part_begin, std::size_t part_count, Token& tok, T const& val,
        Proj&&)
    {
        datapar_find_last_part<ExPolicy>(base_idx, part_begin, part_count, tok,
            datapar_find_last_equal<FwdIter>(val));
    }

    // (see parts_iteration_cost of sequential_find_t)
    template <typename ExPolicy, typename Iter, typename T, typename Proj>
        requires(datapar_find_last_applies<ExPolicy, Iter, T, Proj>())
    struct parts_iteration_cost<sequential_find_last_t<ExPolicy>, Iter, T, Proj>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::find_kernel;
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iterator,
        typename Sentinel, typename Pred, typename Proj = hpx::identity>
        requires(std::sized_sentinel_for<Sentinel, Iterator> &&
            datapar_find_last_if_applies<ExPolicy, Iterator, std::decay_t<Pred>,
                std::decay_t<Proj>>())
    HPX_HOST_DEVICE HPX_FORCEINLINE Iterator hpx_invoke(
        sequential_find_last_if_t<ExPolicy>, Iterator first, Sentinel last,
        Pred&& pred, Proj&& proj = Proj())
    {
        return datapar_find_last<ExPolicy>(first, last,
            datapar_find_last_test<true, Iterator, std::decay_t<Pred>,
                std::decay_t<Proj>>(pred, proj));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename Token, typename Pred, typename Proj>
        requires(datapar_find_last_if_applies<ExPolicy, FwdIter,
            std::decay_t<Pred>, std::decay_t<Proj>>())
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_find_last_if_t<ExPolicy>, std::size_t base_idx,
        FwdIter part_begin, std::size_t part_count, Token& tok, Pred&& pred,
        Proj&& proj)
    {
        datapar_find_last_part<ExPolicy>(base_idx, part_begin, part_count, tok,
            datapar_find_last_test<true, FwdIter, std::decay_t<Pred>,
                std::decay_t<Proj>>(pred, proj));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iterator,
        typename Sentinel, typename Pred, typename Proj = hpx::identity>
        requires(std::sized_sentinel_for<Sentinel, Iterator> &&
            datapar_find_last_if_applies<ExPolicy, Iterator, std::decay_t<Pred>,
                std::decay_t<Proj>>())
    HPX_HOST_DEVICE HPX_FORCEINLINE Iterator hpx_invoke(
        sequential_find_last_if_not_t<ExPolicy>, Iterator first, Sentinel last,
        Pred&& pred, Proj&& proj = Proj())
    {
        return datapar_find_last<ExPolicy>(first, last,
            datapar_find_last_test<false, Iterator, std::decay_t<Pred>,
                std::decay_t<Proj>>(pred, proj));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename Token, typename Pred, typename Proj>
        requires(datapar_find_last_if_applies<ExPolicy, FwdIter,
            std::decay_t<Pred>, std::decay_t<Proj>>())
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_find_last_if_not_t<ExPolicy>, std::size_t base_idx,
        FwdIter part_begin, std::size_t part_count, Token& tok, Pred&& pred,
        Proj&& proj)
    {
        datapar_find_last_part<ExPolicy>(base_idx, part_begin, part_count, tok,
            datapar_find_last_test<false, FwdIter, std::decay_t<Pred>,
                std::decay_t<Proj>>(pred, proj));
    }
}    // namespace hpx::parallel::detail

#endif
