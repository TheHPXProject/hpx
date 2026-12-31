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
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/reduce.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/datapar/handle_local_exceptions.hpp>
#include <hpx/parallel/datapar/iteration_factors.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/datapar/loop.hpp>
#include <hpx/parallel/util/detail/elements_per_task_size.hpp>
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

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_reduce
    {
        // The lanes of a pack are combined in its element type. When the
        // reduction on two elements gives another type (std::plus<> on char
        // or short gives int), combining them in the element type wraps
        // around where the scalar reduction doesn't. For such packs, fold the
        // lanes into the result one at a time instead.
        template <typename T, typename Reduce, typename V>
        HPX_HOST_DEVICE HPX_FORCEINLINE static void reduce_into(
            T& init, Reduce& r, V val)
        {
            if constexpr (traits::is_vector_pack_v<V>)
            {
                using element_type = typename V::value_type;
                if constexpr (std::is_invocable_v<Reduce&, element_type,
                                  element_type>)
                {
                    if constexpr (!std::is_same_v<
                                      std::decay_t<std::invoke_result_t<Reduce&,
                                          element_type, element_type>>,
                                      element_type>)
                    {
                        for (std::size_t i = 0;
                            i != traits::vector_pack_size_v<V>; ++i)
                        {
                            // (as an element: get may give a proxy)
                            init = r(init,
                                static_cast<element_type>(traits::get(val, i)));
                        }
                        return;
                    }
                }
            }
            init = r(init, hpx::parallel::traits::reduce(r, HPX_MOVE(val)));
        }

        template <typename InIterB, typename InIterE, typename T,
            typename Reduce>
        HPX_HOST_DEVICE HPX_FORCEINLINE static T call(
            InIterB first, InIterE last, T init, Reduce&& r)
        {
            util::loop_ind<ExPolicy>(
                first, last, [&init, &r](auto const& val) mutable {
                    reduce_into(init, r, val);
                });
            return init;
        }

        template <typename T, typename FwdIterB, typename Reduce>
        HPX_HOST_DEVICE HPX_FORCEINLINE static T call(
            FwdIterB part_begin, std::size_t part_size, T init, Reduce r)
        {
            util::loop_n_ind<ExPolicy>(
                part_begin, part_size, [&init, &r](auto const& val) mutable {
                    reduce_into(init, r, val);
                });
            return init;
        }

        template <typename Iter, typename Sent, typename T, typename Reduce,
            typename Convert>
        HPX_HOST_DEVICE HPX_FORCEINLINE static T call(
            Iter first, Sent last, T init, Reduce&& r, Convert&& conv)
        {
            util::loop_ind<ExPolicy>(
                first, last, [&init, &r, &conv](auto const& v) mutable {
                    reduce_into(init, r, conv(v));
                });
            return init;
        }

        template <typename T, typename Iter, typename Reduce, typename Convert>
        HPX_HOST_DEVICE HPX_FORCEINLINE static T call(Iter part_begin,
            std::size_t part_size, T init, Reduce r, Convert conv)
        {
            util::loop_n_ind<ExPolicy>(part_begin, part_size,
                [&init, &r, &conv](
                    auto const& v) mutable { reduce_into(init, r, conv(v)); });
            return init;
        }

        template <typename Iter1, typename Sent, typename Iter2, typename T,
            typename Reduce, typename Convert>
        HPX_HOST_DEVICE HPX_FORCEINLINE static T call(Iter1 first1, Sent last1,
            Iter2 first2, T init, Reduce&& r, Convert&& conv)
        {
            util::loop2<ExPolicy>(
                first1, last1, first2, [&init, &r, &conv](auto it1, auto it2) {
                    reduce_into(init, r, HPX_INVOKE(conv, it1, it2));
                });
            return init;
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // Whether F called with Args gives an R.
    template <typename R, typename F, typename... Args>
    concept datapar_gives = requires(F& f, Args&&... args) {
        requires std::is_same_v<
            std::decay_t<decltype(HPX_INVOKE(f, HPX_FORWARD(Args, args)...))>,
            R>;
    };

    // Whether the operation gives the same result (up to rounding) for any
    // order and grouping of the values. One that isn't known does: reduce and
    // transform_reduce ask that of any reduction, but the results of the known
    // ones that don't (a difference, for instance) shouldn't change.
    constexpr bool datapar_may_regroup(
        hpx::traits::binary_operation const operation) noexcept
    {
        using hpx::traits::binary_operation;
        return operation != binary_operation::minus &&
            operation != binary_operation::divides &&
            operation != binary_operation::modulus;
    }

    // The pack (one of Packs) the kernel below loads from a range of Iter; void
    // if it can't load any.
    template <typename Iter, typename Packs>
    constexpr auto datapar_reduce_pack_of() noexcept
    {
        // (nested, the value type is named only for contiguous iterators, the
        // packs only for value types the backend puts into packs)
        if constexpr (hpx::traits::is_contiguous_iterator_v<Iter>)
        {
            using V = std::iter_value_t<Iter>;
            if constexpr (!std::is_volatile_v<std::remove_reference_t<
                              std::iter_reference_t<Iter>>> &&
                datapar_kernel_value_type_v<V, typename Packs::backend> &&
                util::detail::iterator_datapar_compatible_v<Iter,
                    typename Packs::backend>)
            {
                using pack = traits::datapar_pack_t<Packs, V>;
                if constexpr (traits::is_vector_pack_v<pack>)
                {
                    return std::type_identity<pack>{};
                }
                else
                {
                    return std::type_identity<void>{};
                }
            }
            else
            {
                return std::type_identity<void>{};
            }
        }
        else
        {
            return std::type_identity<void>{};
        }
    }

    template <typename Iter, typename Packs>
    using datapar_reduce_pack_t =
        typename decltype(datapar_reduce_pack_of<Iter, Packs>())::type;

    // Pack, for each of a list of types.
    template <typename Pack, typename>
    using datapar_pack_for = Pack;

    // What Convert gives for packs (Pack for each of the Iters), void if it
    // can't be called with them.
    template <typename Convert, typename Pack, typename Iter, typename... Iters>
    constexpr auto datapar_converted_pack_of() noexcept
    {
        using function =
            datapar_pack_function_t<Convert, std::iter_value_t<Iter>>;
        if constexpr (std::is_invocable_v<function&, Pack const&,
                          datapar_pack_for<Pack, Iters> const&...>)
        {
            return std::type_identity<
                std::decay_t<std::invoke_result_t<function&, Pack const&,
                    datapar_pack_for<Pack, Iters> const&...>>>{};
        }
        else
        {
            return std::type_identity<void>{};
        }
    }

    template <typename Convert, typename Pack, typename Iter, typename... Iters>
    using datapar_converted_pack_t =
        typename decltype(datapar_converted_pack_of<Convert, Pack, Iter,
            Iters...>())::type;

    // How the scalar loops pass the elements to the conversion: as const for
    // one range, as the iterators give them for two.
    template <typename Iter, typename... Iters>
    using datapar_element_t = std::conditional_t<sizeof...(Iters) == 0,
        std::iter_value_t<Iter> const&, std::iter_reference_t<Iter>>;

    // Whether Convert, called with the elements of the Iters (one or two),
    // gives what the kernel computes for packs of them: T for elements, and a
    // pack of T with as many lanes for packs (Pack for each of the Iters). This
    // excludes x * x on std::uint8_t, an int for elements but a pack of
    // std::uint8_t for packs (datapar_wrapping_conversion_applies admits it
    // where the scalar loop wraps every step to T as the lanes do). A function
    // marked with hpx::simd_safe that takes no packs is an error (see
    // datapar_reduce_kernel), not a reason to take the scalar loop.
    template <typename ExPolicy, typename Convert, typename T, typename Pack,
        typename Iter, typename... Iters>
    constexpr bool datapar_conversion_applies() noexcept
    {
        using V = std::iter_value_t<Iter>;
        if constexpr (datapar_may_call_with_packs_v<ExPolicy, Convert, V> &&
            datapar_gives<T, Convert const, datapar_element_t<Iter, Iters...>,
                std::iter_reference_t<Iters>...>)
        {
            using result =
                datapar_converted_pack_t<Convert, Pack, Iter, Iters...>;
            if constexpr (std::is_void_v<result>)
            {
                return hpx::traits::is_simd_safe_v<Convert, V>;
            }
            else if constexpr (traits::is_vector_pack_v<result>)
            {
                return std::is_same_v<typename result::value_type, T> &&
                    traits::vector_pack_size_v<result> ==
                    traits::vector_pack_size_v<Pack>;
            }
            else
            {
                return false;
            }
        }
        else
        {
            return false;
        }
    }

    // Whether an operation on integers gives the same value modulo 2^n
    // whether its operands and its result are wrapped to n bits or not.
    constexpr bool datapar_wraps_modulo(
        hpx::traits::operation const op) noexcept
    {
        using hpx::traits::operation;
        return op == operation::plus || op == operation::minus ||
            op == operation::multiplies || op == operation::bit_and ||
            op == operation::bit_or || op == operation::bit_xor ||
            op == operation::negate || op == operation::bit_not ||
            op == operation::square;
    }

    // Whether Convert may give a wider integer than T for elements and still
    // run in a kernel whose lanes compute in T, where datapar_conversion_applies
    // says no because of that type only: x * y on std::int8_t gives an int for
    // elements, a pack of std::int8_t for packs. The scalar loops convert the
    // result to T (transform stores it into an element of type T, reduce and
    // transform_reduce convert every step back to T, see
    // datapar_wrapping_reduction), which is modulo 2^n for an integer T. With
    // the elements of type T and a conversion known to give the same value
    // modulo 2^n for wrapped operands (see datapar_wraps_modulo), lanes that
    // compute in T give the same values. A T wider than the elements (x * x
    // on std::uint8_t into an int) stays excluded: the pack the conversion
    // gives doesn't hold values of T.
    template <typename ExPolicy, typename Convert, typename T, typename Pack,
        typename Iter, typename... Iters>
    constexpr bool datapar_wrapping_conversion_applies() noexcept
    {
        using V = std::iter_value_t<Iter>;
        if constexpr (std::is_integral_v<T> && !std::is_same_v<T, bool> &&
            std::is_same_v<V, T> &&
            (std::is_same_v<std::iter_value_t<Iters>, T> && ...) &&
            datapar_may_call_with_packs_v<ExPolicy, Convert, V> &&
            std::is_invocable_v<Convert const&,
                datapar_element_t<Iter, Iters...>,
                std::iter_reference_t<Iters>...>)
        {
            using element_result =
                std::decay_t<std::invoke_result_t<Convert const&,
                    datapar_element_t<Iter, Iters...>,
                    std::iter_reference_t<Iters>...>>;
            constexpr bool known_conversion = sizeof...(Iters) == 0 ?
                datapar_wraps_modulo(
                    hpx::traits::unary_operation_of_v<Convert, V>) :
                datapar_wraps_modulo(
                    hpx::traits::binary_operation_of_v<Convert, V>);
            if constexpr (std::is_integral_v<element_result> &&
                !std::is_same_v<element_result, bool> &&
                sizeof(element_result) > sizeof(T) && known_conversion)
            {
                using result =
                    datapar_converted_pack_t<Convert, Pack, Iter, Iters...>;
                if constexpr (traits::is_vector_pack_v<result>)
                {
                    return std::is_same_v<typename result::value_type, T> &&
                        traits::vector_pack_size_v<result> ==
                        traits::vector_pack_size_v<Pack>;
                }
                else
                {
                    return false;
                }
            }
            else
            {
                return false;
            }
        }
        else
        {
            return false;
        }
    }

    // Whether the kernel can combine packs of T (Pack, void if not known) with
    // Reduce: it may call it with packs and in any grouping, and the steps are
    // computed in T. A known operation whose result is wider than T (int for
    // the sum of two values of type char) qualifies as well: the scalar loop
    // converts each step back to T, which wraps around as the lanes do. The
    // vectorpack policies may be used with a reduction that takes elements
    // only, which the loop of datapar_reduce can handle with some backends.
    template <typename ExPolicy, typename Reduce, typename T, typename Pack>
    constexpr bool datapar_reduction_applies() noexcept
    {
        constexpr auto operation =
            hpx::traits::binary_operation_of_v<Reduce, T>;
        if constexpr (!datapar_may_call_with_packs_v<ExPolicy, Reduce, T> ||
            !datapar_may_regroup(operation))
        {
            return false;
        }
        else if constexpr (operation != hpx::traits::binary_operation::none)
        {
            return !std::is_void_v<typename datapar_operation<operation>::type>;
        }
        else
        {
            using function = datapar_pack_function_t<Reduce, T>;
            if constexpr (!datapar_gives<T, function, T const&, T const&>)
            {
                return false;
            }
            else if constexpr (hpx::traits::is_simd_safe_v<Reduce, T> ||
                std::is_void_v<Pack>)
            {
                return true;
            }
            else
            {
                return std::is_invocable_r_v<Pack, function&, Pack const&,
                    Pack const&>;
            }
        }
    }

    // The reductions whose result for a value of T and a wider operand is
    // known: those of the standard library (std::plus<> and std::plus<U>, and
    // the like) and of HPX (detail::plus, detail::multiplies) that
    // datapar_wrapping_reduction accepts, also behind wrappers (see
    // hpx::traits::underlying_function). binary_operation_of tells what a
    // reduction does with two values of T only; another reduction could treat
    // a wider operand differently.
    template <typename Reduce>
    inline constexpr bool datapar_reduction_takes_wider_v = false;

    template <typename U>
    inline constexpr bool datapar_reduction_takes_wider_v<std::plus<U>> = true;

    template <typename U>
    inline constexpr bool datapar_reduction_takes_wider_v<std::multiplies<U>> =
        true;

    template <typename U>
    inline constexpr bool datapar_reduction_takes_wider_v<std::bit_and<U>> =
        true;

    template <typename U>
    inline constexpr bool datapar_reduction_takes_wider_v<std::bit_or<U>> =
        true;

    template <typename U>
    inline constexpr bool datapar_reduction_takes_wider_v<std::bit_xor<U>> =
        true;

    template <>
    inline constexpr bool datapar_reduction_takes_wider_v<plus> = true;

    template <>
    inline constexpr bool datapar_reduction_takes_wider_v<multiplies> = true;

    template <typename Reduce>
    constexpr bool datapar_reduction_takes_wider() noexcept
    {
        using function = std::remove_cvref_t<Reduce>;
        if constexpr (hpx::traits::has_underlying_function<function>)
        {
            return datapar_reduction_takes_wider<
                hpx::traits::underlying_function_t<function>>();
        }
        else
        {
            return datapar_reduction_takes_wider_v<function>;
        }
    }

    // Whether Reduce, combining a value of T with the wider result of a
    // conversion, gives the same value modulo 2^n as for wrapped operands, so
    // that a conversion admitted by datapar_wrapping_conversion_applies may
    // run in the kernel: a reduction known to take wider operands (see
    // datapar_reduction_takes_wider), not the minimum or the maximum, which
    // compare the wide values, and not minus, which the kernel can't regroup.
    template <typename Reduce, typename T>
    constexpr bool datapar_wrapping_reduction() noexcept
    {
        constexpr auto operation =
            hpx::traits::binary_operation_of_v<Reduce, T>;
        return datapar_reduction_takes_wider<Reduce>() &&
            operation != hpx::traits::binary_operation::minus &&
            datapar_wraps_modulo(operation);
    }

    // Whether reduce and transform_reduce, called with ExPolicy on one or two
    // ranges of Iters, accumulating in a T, run the kernel below. This is the
    // case for contiguous ranges of the same value type if the conversion and
    // the reduction may be called with packs, and where no step is computed in
    // another type than in the scalar loop. The kernel has copies of the
    // functions, those that can't be copied keep the loop. Floating point
    // values qualify:
    // reduce and transform_reduce may group them in any way. The other calls
    // run the loop of datapar_reduce for the vectorpack policies and the
    // scalar loop for the other ones. The unsequenced policies have loops of
    // their own (see unseq/reduce.hpp).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename T,
        typename Reduce, typename Convert, typename Iter, typename... Iters>
    constexpr bool datapar_reduce_applies() noexcept
    {
        if constexpr (!hpx::is_unsequenced_execution_policy_v<
                          std::decay_t<ExPolicy>> &&
            datapar_policy_takes_kernel_v<ExPolicy> &&
            datapar_kernel_value_type_v<T,
                traits::policy_datapar_backend_t<ExPolicy>>)
        {
            using packs = traits::policy_datapar_packs_t<ExPolicy>;
            using pack = datapar_reduce_pack_t<Iter, packs>;
            if constexpr (!std::is_void_v<pack> &&
                (std::is_same_v<pack, datapar_reduce_pack_t<Iters, packs>> &&
                    ...))
            {
                using V = std::iter_value_t<Iter>;
                using convert = std::decay_t<Convert>;
                using reduce = std::decay_t<Reduce>;
                // (nested, as the checks call the functions with packs, the
                // reduction with those the conversion gives)
                if constexpr (std::is_copy_constructible_v<convert> &&
                    std::is_copy_constructible_v<reduce>)
                {
                    if constexpr ((hpx::is_vectorpack_execution_policy_v<
                                       std::decay_t<ExPolicy>> ||
                                      (datapar_has_fast_operation<convert, V,
                                           traits::policy_datapar_backend_t<
                                               ExPolicy>>() &&
                                          datapar_has_fast_operation<reduce, T,
                                              traits::policy_datapar_backend_t<
                                                  ExPolicy>>())) &&
                        (datapar_conversion_applies<ExPolicy, convert, T, pack,
                             Iter, Iters...>() ||
                            (datapar_wrapping_conversion_applies<ExPolicy,
                                 convert, T, pack, Iter, Iters...>() &&
                                datapar_wrapping_reduction<reduce, T>())))
                    {
                        return datapar_reduction_applies<ExPolicy, reduce, T,
                            datapar_converted_pack_t<convert, pack, Iter,
                                Iters...>>();
                    }
                }
            }
        }
        return false;
    }

    // The pack of the conversions of the elements from i on. Functions of their
    // own and not lambdas in the kernel: in a large calling function a compiler
    // may stop inlining those, and the loop would call them for every pack.
    template <typename Pack, typename V>
    HPX_HOST_DEVICE HPX_FORCEINLINE Pack datapar_load_pack(V const* p)
    {
        return traits::vector_pack_load<Pack, V>::unaligned(p);
    }

    template <typename Pack, typename Convert, typename... Vs>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto datapar_converted_pack(
        Convert& conv, std::size_t const i, Vs const*... firsts)
    {
        // (as const lvalues, for which datapar_converted_pack_of checks conv)
        return HPX_INVOKE(conv,
            static_cast<Pack const&>(datapar_load_pack<Pack>(firsts + i))...);
    }

    // Combines init with the lanes of a pack. The reductions of the backends
    // are noexcept and may call the function in other ways than the kernel:
    // only the operations the kernels know are given to them. Other functions
    // are called with one lane at a time, so that their exceptions reach the
    // caller of the algorithm.
    template <bool KnownOperation, typename T, typename Reduce, typename Pack>
    HPX_HOST_DEVICE HPX_FORCEINLINE T datapar_collapse_pack(
        T init, Reduce& r, Pack pack)
    {
        if constexpr (KnownOperation)
        {
            return static_cast<T>(HPX_INVOKE(r, init, traits::reduce(r, pack)));
        }
        else
        {
            for (std::size_t i = 0; i != traits::vector_pack_size_v<Pack>; ++i)
            {
                // (as an element: get may give a proxy)
                T const lane = static_cast<T>(traits::get(pack, i));
                init = static_cast<T>(HPX_INVOKE(r, init, lane));
            }
            return init;
        }
    }

    // Combines two packs, as const lvalues: datapar_reduction_applies checks
    // the reduction for these.
    template <typename Pack, typename Reduce>
    HPX_HOST_DEVICE HPX_FORCEINLINE Pack datapar_combine_packs(
        Reduce& r, Pack const& a, Pack const& b)
    {
        return HPX_INVOKE(r, a, b);
    }

    // Reduces count elements into init. Four running packs: each step waits
    // only for the one four packs before it, so the latency of the operation
    // doesn't limit the loop. The packs are collapsed once, at the end.
    //
    // Not inlined: the parallel algorithms inline their parts into large
    // functions, where gcc then stops inlining the operations on the packs.
    // V and Vs are const where the scalar loop passes const elements to the
    // conversion (see datapar_element_t).
    HPX_CXX_CORE_EXPORT template <typename Pack, bool KnownOperation,
        typename T, typename Reduce, typename Convert, typename V,
        typename... Vs>
    HPX_HOST_DEVICE HPX_NOINLINE T datapar_reduce_kernel(
        std::size_t const count, T init, Reduce r, Convert conv, V* first,
        Vs*... firsts)
    {
        constexpr std::size_t lanes = traits::vector_pack_size_v<Pack>;

        static_assert(std::is_invocable_v<Convert&, Pack const&,
                          datapar_pack_for<Pack, Vs> const&...>,
            "a conversion called with packs (hpx::simd_safe, "
            "hpx::execution::simd) "
            "has to accept them");

        using result = std::decay_t<decltype(datapar_converted_pack<Pack>(
            conv, 0, first, firsts...))>;

        static_assert(std::is_invocable_r_v<result, Reduce&, result const&,
                          result const&>,
            "a reduction called with packs (hpx::simd_safe, "
            "hpx::execution::simd) "
            "has to accept them");

        std::size_t i = 0;
        if (count >= lanes)
        {
            result acc =
                datapar_converted_pack<Pack>(conv, 0, first, firsts...);
            i = lanes;
            if (count >= 4 * lanes)
            {
                result acc1 =
                    datapar_converted_pack<Pack>(conv, lanes, first, firsts...);
                result acc2 = datapar_converted_pack<Pack>(
                    conv, 2 * lanes, first, firsts...);
                result acc3 = datapar_converted_pack<Pack>(
                    conv, 3 * lanes, first, firsts...);
                for (i = 4 * lanes; count - i >= 4 * lanes; i += 4 * lanes)
                {
                    acc = datapar_combine_packs<result>(r, acc,
                        datapar_converted_pack<Pack>(
                            conv, i, first, firsts...));
                    acc1 = datapar_combine_packs<result>(r, acc1,
                        datapar_converted_pack<Pack>(
                            conv, i + lanes, first, firsts...));
                    acc2 = datapar_combine_packs<result>(r, acc2,
                        datapar_converted_pack<Pack>(
                            conv, i + 2 * lanes, first, firsts...));
                    acc3 = datapar_combine_packs<result>(r, acc3,
                        datapar_converted_pack<Pack>(
                            conv, i + 3 * lanes, first, firsts...));
                }
                acc = datapar_combine_packs<result>(r, acc, acc1);
                acc2 = datapar_combine_packs<result>(r, acc2, acc3);
                acc = datapar_combine_packs<result>(r, acc, acc2);
            }
            for (/**/; count - i >= lanes; i += lanes)
            {
                acc = datapar_combine_packs<result>(r, acc,
                    datapar_converted_pack<Pack>(conv, i, first, firsts...));
            }
            init =
                datapar_collapse_pack<KnownOperation>(HPX_MOVE(init), r, acc);
        }
        for (/**/; i != count; ++i)
        {
            // (an operation on two elements may give a wider type than T)
            init = static_cast<T>(HPX_INVOKE(r, init,
                static_cast<T>(HPX_INVOKE(conv, first[i], firsts[i]...))));
        }
        return init;
    }

    // Runs the kernel for the iterators of a call datapar_reduce_applies
    // accepts.
    template <typename ExPolicy, typename T, typename Reduce, typename Convert,
        typename Iter, typename... Iters>
    HPX_HOST_DEVICE HPX_FORCEINLINE T datapar_reduce_n(std::size_t const count,
        T init, Reduce const& r, Convert const& conv, Iter first,
        Iters... firsts)
    {
        using pack = datapar_reduce_pack_t<Iter,
            traits::policy_datapar_packs_t<ExPolicy>>;
        constexpr bool known_operation =
            hpx::traits::binary_operation_of_v<Reduce, T> !=
            hpx::traits::binary_operation::none;
        using element =
            std::remove_reference_t<datapar_element_t<Iter, Iters...>>;
        return datapar_reduce_kernel<pack, known_operation>(count,
            HPX_MOVE(init), datapar_pack_function<T>(r),
            datapar_pack_function<std::iter_value_t<Iter>>(conv),
            static_cast<element*>(std::to_address(first)),
            std::to_address(firsts)...);
    }

    // The same for a range given by its end.
    template <typename Iter, typename Sent, typename ExPolicy, typename T,
        typename Reduce, typename Convert, typename... Iters>
    constexpr bool datapar_reduce_range_applies() noexcept
    {
        if constexpr (std::sized_sentinel_for<Sent, Iter>)
        {
            return datapar_reduce_applies<ExPolicy, T, Reduce, Convert, Iter,
                Iters...>();
        }
        else
        {
            return false;
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // The overloads of the dispatch point: for the calls that run the kernel
    // and for all calls with the vectorpack policies.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename T, typename Reduce>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_reduce_range_applies<Iter, Sent, ExPolicy, T, Reduce,
                hpx::identity>())
    HPX_HOST_DEVICE HPX_FORCEINLINE T hpx_invoke(sequential_reduce_t<ExPolicy>,
        Iter first, Sent last, T init, Reduce&& r)
    {
        if constexpr (datapar_reduce_range_applies<Iter, Sent, ExPolicy, T,
                          Reduce, hpx::identity>())
        {
            return datapar_reduce_n<ExPolicy>(
                static_cast<std::size_t>(last - first), HPX_MOVE(init), r,
                hpx::identity{}, first);
        }
        else if constexpr (util::detail::iterator_datapar_compatible_v<Iter,
                               traits::policy_datapar_backend_t<ExPolicy>> &&
            util::detail::iterator_datapar_compatible_v<Sent,
                traits::policy_datapar_backend_t<ExPolicy>>)
        {
            return datapar_reduce<ExPolicy>::call(
                first, last, init, HPX_FORWARD(Reduce, r));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_reduce<base_policy_type>(
                first, last, init, HPX_FORWARD(Reduce, r));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename T, typename Iter,
        typename Reduce>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_reduce_applies<ExPolicy, T, Reduce, hpx::identity, Iter>())
    HPX_HOST_DEVICE HPX_FORCEINLINE T hpx_invoke(sequential_reduce_t<ExPolicy>,
        Iter part_begin, std::size_t part_size, T init, Reduce&& r)
    {
        if constexpr (datapar_reduce_applies<ExPolicy, T, Reduce, hpx::identity,
                          Iter>())
        {
            return datapar_reduce_n<ExPolicy>(
                part_size, HPX_MOVE(init), r, hpx::identity{}, part_begin);
        }
        else if constexpr (util::detail::iterator_datapar_compatible_v<Iter,
                               traits::policy_datapar_backend_t<ExPolicy>>)
        {
            return datapar_reduce<ExPolicy>::call(
                part_begin, part_size, init, r);
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_reduce<base_policy_type>(
                part_begin, part_size, init, r);
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename T, typename Reduce, typename Convert>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_reduce_range_applies<Iter, Sent, ExPolicy, T, Reduce,
                Convert>())
    HPX_HOST_DEVICE HPX_FORCEINLINE T hpx_invoke(sequential_reduce_t<ExPolicy>,
        Iter first, Sent last, T init, Reduce&& r, Convert&& conv)
    {
        if constexpr (datapar_reduce_range_applies<Iter, Sent, ExPolicy, T,
                          Reduce, Convert>())
        {
            return datapar_reduce_n<ExPolicy>(
                static_cast<std::size_t>(last - first), HPX_MOVE(init), r, conv,
                first);
        }
        else if constexpr (util::detail::iterator_datapar_compatible_v<Iter,
                               traits::policy_datapar_backend_t<ExPolicy>> &&
            util::detail::iterator_datapar_compatible_v<Sent,
                traits::policy_datapar_backend_t<ExPolicy>>)
        {
            return datapar_reduce<ExPolicy>::call(first, last, init,
                HPX_FORWARD(Reduce, r), HPX_FORWARD(Convert, conv));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_reduce<base_policy_type>(first, last, init,
                HPX_FORWARD(Reduce, r), HPX_FORWARD(Convert, conv));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename T, typename Iter,
        typename Reduce, typename Convert>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_reduce_applies<ExPolicy, T, Reduce, Convert, Iter>())
    HPX_HOST_DEVICE HPX_FORCEINLINE T hpx_invoke(sequential_reduce_t<ExPolicy>,
        Iter part_begin, std::size_t part_size, T init, Reduce&& r,
        Convert&& conv)
    {
        if constexpr (datapar_reduce_applies<ExPolicy, T, Reduce, Convert,
                          Iter>())
        {
            return datapar_reduce_n<ExPolicy>(
                part_size, HPX_MOVE(init), r, conv, part_begin);
        }
        else if constexpr (util::detail::iterator_datapar_compatible_v<Iter,
                               traits::policy_datapar_backend_t<ExPolicy>>)
        {
            return datapar_reduce<ExPolicy>::call(
                part_begin, part_size, init, r, conv);
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_reduce<base_policy_type>(
                part_begin, part_size, init, r, conv);
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Sent, typename Iter2, typename T, typename Reduce,
        typename Convert>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_reduce_range_applies<Iter1, Sent, ExPolicy, T, Reduce,
                Convert, Iter2>())
    HPX_HOST_DEVICE HPX_FORCEINLINE T hpx_invoke(sequential_reduce_t<ExPolicy>,
        Iter1 first1, Sent last1, Iter2 first2, T init, Reduce&& r,
        Convert&& conv)
    {
        if constexpr (datapar_reduce_range_applies<Iter1, Sent, ExPolicy, T,
                          Reduce, Convert, Iter2>())
        {
            return datapar_reduce_n<ExPolicy>(
                static_cast<std::size_t>(last1 - first1), HPX_MOVE(init), r,
                conv, first1, first2);
        }
        else if constexpr (util::detail::iterator_datapar_compatible_v<Iter1,
                               traits::policy_datapar_backend_t<ExPolicy>> &&
            util::detail::iterator_datapar_compatible_v<Iter2,
                traits::policy_datapar_backend_t<ExPolicy>>)
        {
            return datapar_reduce<ExPolicy>::call(first1, last1, first2, init,
                HPX_FORWARD(Reduce, r), HPX_FORWARD(Convert, conv));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_reduce<base_policy_type>(first1, last1, first2,
                init, HPX_FORWARD(Reduce, r), HPX_FORWARD(Convert, conv));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // Where the parts of reduce and transform_reduce take the kernel, an
    // iteration has the kernel's cost (iteration_factors::reduce_kernel)
    // instead of that of the scalar loop (iteration_factors::reduce
    // and transform_reduce_binary; see parts_iteration_cost).
    template <typename ExPolicy, typename Iter, typename T, typename Reduce>
        requires(
            datapar_reduce_applies<ExPolicy, T, Reduce, hpx::identity, Iter>())
    struct parts_iteration_cost<sequential_reduce_t<ExPolicy>, Iter, T, Reduce>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::reduce_kernel;
    };

    template <typename ExPolicy, typename Iter, typename T, typename Reduce,
        typename Convert>
        requires(datapar_reduce_applies<ExPolicy, T, Reduce, Convert, Iter>())
    struct parts_iteration_cost<sequential_reduce_t<ExPolicy>, Iter, T, Reduce,
        Convert>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::reduce_kernel;
    };

    template <typename ExPolicy, typename Iter1, typename Iter2, typename T,
        typename Reduce, typename Convert>
        requires(datapar_reduce_applies<ExPolicy, T, Reduce, Convert, Iter1,
            Iter2>())
    struct parts_iteration_cost<sequential_reduce_t<ExPolicy>, Iter1, Iter2, T,
        Reduce, Convert>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::reduce_kernel;
    };

    // (see parts_call_with_packs)
    template <typename ExPolicy, typename Iter, typename T, typename Reduce>
        requires(
            datapar_reduce_applies<ExPolicy, T, Reduce, hpx::identity, Iter>())
    struct parts_call_with_packs<sequential_reduce_t<ExPolicy>, Iter, T, Reduce>
      : std::true_type
    {
    };

    template <typename ExPolicy, typename Iter, typename T, typename Reduce,
        typename Convert>
        requires(datapar_reduce_applies<ExPolicy, T, Reduce, Convert, Iter>())
    struct parts_call_with_packs<sequential_reduce_t<ExPolicy>, Iter, T, Reduce,
        Convert> : std::true_type
    {
    };

    template <typename ExPolicy, typename Iter1, typename Iter2, typename T,
        typename Reduce, typename Convert>
        requires(datapar_reduce_applies<ExPolicy, T, Reduce, Convert, Iter1,
            Iter2>())
    struct parts_call_with_packs<sequential_reduce_t<ExPolicy>, Iter1, Iter2, T,
        Reduce, Convert> : std::true_type
    {
    };

    // Whether the parts of reduce and transform_reduce with ExPolicy on a
    // range of Iter (a zip_iterator of the two ranges for the binary
    // transform_reduce), Iteration their loop body (see detail/reduce.hpp),
    // run the kernel.
    template <typename ExPolicy, typename Iter, typename Iteration>
    inline constexpr bool datapar_reduce_iteration_applies_v = false;

    template <typename ExPolicy, typename Iter, typename P, typename T,
        typename Reduce, typename Convert>
    inline constexpr bool datapar_reduce_iteration_applies_v<ExPolicy, Iter,
        reduce_iteration<P, T, Reduce, Convert>> =
        datapar_reduce_applies<ExPolicy, T, Reduce, Convert, Iter>();

    template <typename ExPolicy, typename Iter1, typename Iter2, typename P,
        typename T, typename Reduce, typename Convert>
    inline constexpr bool datapar_reduce_iteration_applies_v<ExPolicy,
        hpx::util::zip_iterator<Iter1, Iter2>,
        reduce_binary_iteration<P, T, Reduce, Convert>> =
        datapar_reduce_applies<ExPolicy, T, Reduce, Convert, Iter1, Iter2>();
}    // namespace hpx::parallel::detail

// A call of the functions in a part that runs the kernel handles a pack of
// elements, as with the vectorpack policies (see policy_elements_per_call).
template <typename ExPolicy, typename Iter, typename Iteration>
    requires(hpx::parallel::detail::datapar_reduce_iteration_applies_v<ExPolicy,
        Iter, Iteration>)
struct hpx::parallel::util::detail::elements_per_call<ExPolicy, Iter, Iteration>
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
