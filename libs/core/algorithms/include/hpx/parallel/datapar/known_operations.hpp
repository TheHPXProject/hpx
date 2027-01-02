//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file known_operations.hpp
/// Comparators, projections and the operations of the scans whose effect on
/// packs the datapar algorithms know, and the policies that take their vector
/// kernels.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/predicates.hpp>
#include <hpx/parallel/util/invoke_projected.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // Comparisons known to compare values of type T with ==, !=, <, >, <= or
    // >= (see hpx::traits::comparison_of): type is the operation of
    // hpx::parallel::detail (equal_to, not_equal_to, less, greater,
    // less_equal, greater_equal) that compares as they do, so that a kernel
    // can compare packs of T lane-wise with it instead of calling them; void
    // for other comparisons. converts_value says that the comparison converts
    // a value compared with the elements to T, as std::op<T> does (see
    // datapar_bound_comparison).
    template <hpx::traits::comparison_kind Kind>
    struct datapar_comparison_operation
    {
        using type = void;
    };

#define HPX_DATAPAR_COMPARISON(op)                                             \
    template <>                                                                \
    struct datapar_comparison_operation<hpx::traits::comparison_kind::op>      \
    {                                                                          \
        using type = hpx::parallel::detail::op;                                \
    } /**/

    HPX_DATAPAR_COMPARISON(equal_to);
    HPX_DATAPAR_COMPARISON(not_equal_to);
    HPX_DATAPAR_COMPARISON(less);
    HPX_DATAPAR_COMPARISON(greater);
    HPX_DATAPAR_COMPARISON(less_equal);
    HPX_DATAPAR_COMPARISON(greater_equal);

#undef HPX_DATAPAR_COMPARISON

    template <typename Comp>
    inline constexpr bool datapar_converting_comparison_v = false;

    template <template <typename> typename Op, typename U>
        requires(!std::is_void_v<U>)
    inline constexpr bool datapar_converting_comparison_v<Op<U>> =
        std::is_same_v<Op<U>, std::equal_to<U>> ||
        std::is_same_v<Op<U>, std::not_equal_to<U>> ||
        std::is_same_v<Op<U>, std::less<U>> ||
        std::is_same_v<Op<U>, std::greater<U>> ||
        std::is_same_v<Op<U>, std::less_equal<U>> ||
        std::is_same_v<Op<U>, std::greater_equal<U>>;

    template <typename Comp, typename T>
    struct datapar_comparison_of
    {
        using type = typename datapar_comparison_operation<
            hpx::traits::comparison_of_v<Comp, T>>::type;
        static constexpr bool converts_value =
            datapar_converting_comparison_v<Comp>;
    };

    template <typename Comp, typename T>
    using datapar_comparison_t =
        typename datapar_comparison_of<std::decay_t<Comp>, T>::type;

    ///////////////////////////////////////////////////////////////////////////
    // The order a comparator gives on values of type T (see
    // hpx::traits::comparator_order): comparators known to compare values of
    // type T with < (ascending) or > (descending), so that a kernel can
    // compare packs of T lane-wise instead of calling them.
    using datapar_order = hpx::traits::comparison_order;

    template <typename Comp, typename T>
    struct datapar_order_of : hpx::traits::comparator_order<Comp, T>
    {
    };

    template <typename Comp, typename T>
    inline constexpr datapar_order datapar_order_v =
        datapar_order_of<std::decay_t<Comp>, T>::value;

    // The comparator to call a kernel with: a comparator with a known order
    // on values of type T is replaced by hpx::parallel::detail::less or
    // greater, which compare packs lane-wise; others are called as they are.
    HPX_CXX_CORE_EXPORT template <typename T, typename Comp>
    constexpr decltype(auto) datapar_order_comparator_of(Comp&& comp) noexcept
    {
        if constexpr (datapar_order_v<Comp, T> == datapar_order::ascending)
        {
            return hpx::parallel::detail::less{};
        }
        else if constexpr (datapar_order_v<Comp, T> ==
            datapar_order::descending)
        {
            return hpx::parallel::detail::greater{};
        }
        else
        {
            return HPX_FORWARD(Comp, comp);
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // Predicates known to compare values of type T with == (see
    // hpx::traits::is_equality_predicate), so that a kernel can compare packs
    // of T lane-wise (with hpx::parallel::detail::equal_to) instead of
    // calling them.
    template <typename Pred, typename T>
    struct datapar_equality_of : hpx::traits::is_equality_predicate<Pred, T>
    {
    };

    // util::invoke_projected (adjacent_find) compares with == if its
    // predicate does and its projection is an identity.
    template <typename Pred, typename Proj, typename T>
    struct datapar_equality_of<util::invoke_projected<Pred, Proj>, T>
      : std::bool_constant<datapar_equality_of<std::decay_t<Pred>, T>::value &&
            hpx::traits::is_identity_projection_v<Proj>>
    {
    };

    template <typename Pred, typename T>
    inline constexpr bool datapar_equality_v =
        datapar_equality_of<std::decay_t<Pred>, T>::value;

    ///////////////////////////////////////////////////////////////////////////
    // Operations known to subtract values of type T (see
    // hpx::traits::binary_operation_of), so that a kernel can subtract packs
    // of T lane-wise (with hpx::parallel::detail::minus) instead of calling
    // them.
    template <typename Op, typename T>
    inline constexpr bool datapar_minus_v =
        hpx::traits::binary_operation_of_v<Op, T> ==
        hpx::traits::binary_operation::minus;

    ///////////////////////////////////////////////////////////////////////////
    // Whether a kernel run with ExPolicy may give a function packs of T, what
    // an algorithm needs to know of it can be asked separately (see
    // hpx::traits::binary_operation_of, hpx::traits::unary_operation_of and
    // hpx::traits::comparison_of): the vectorpack policies say so for all
    // functions they are used with, for the other policies the function has to
    // (see hpx::traits::is_simd_safe).
    template <typename ExPolicy, typename F, typename T>
    inline constexpr bool datapar_may_call_with_packs_v =
        hpx::is_vectorpack_execution_policy_v<std::decay_t<ExPolicy>> ||
        hpx::traits::is_simd_safe_v<F, T>;

    // The function that applies a known operation to values and to packs; void
    // for the operations the kernels have none for.
    template <hpx::traits::binary_operation Operation>
    struct datapar_operation
    {
        using type = void;
    };

#define HPX_DATAPAR_OPERATION(operation, function)                             \
    template <>                                                                \
    struct datapar_operation<hpx::traits::binary_operation::operation>         \
    {                                                                          \
        using type = function;                                                 \
    } /**/

    HPX_DATAPAR_OPERATION(plus, hpx::parallel::detail::plus);
    HPX_DATAPAR_OPERATION(minus, hpx::parallel::detail::minus);
    HPX_DATAPAR_OPERATION(multiplies, hpx::parallel::detail::multiplies);
    HPX_DATAPAR_OPERATION(bit_and, std::bit_and<>);
    HPX_DATAPAR_OPERATION(bit_or, std::bit_or<>);
    HPX_DATAPAR_OPERATION(bit_xor, std::bit_xor<>);
    HPX_DATAPAR_OPERATION(minimum, datapar_minimum);
    HPX_DATAPAR_OPERATION(maximum, datapar_maximum);

#undef HPX_DATAPAR_OPERATION

    // The same for the operations on one value.
    template <hpx::traits::unary_operation Operation>
    struct datapar_unary_operation
    {
        using type = void;
    };

    template <>
    struct datapar_unary_operation<hpx::traits::unary_operation::negate>
    {
        using type = std::negate<>;
    };

    template <>
    struct datapar_unary_operation<hpx::traits::unary_operation::bit_not>
    {
        using type = datapar_complement;
    };

    template <>
    struct datapar_unary_operation<hpx::traits::unary_operation::square>
    {
        using type = hpx::parallel::detail::square;
    };

    // The function a kernel calls with packs of T in place of F: the one that
    // applies the operation where it is known (std::plus<int> takes no packs),
    // an identity for a known identity, otherwise the function inside all
    // wrappers (an annotated function would set its name for each pack).
    template <typename T, typename F>
    HPX_HOST_DEVICE constexpr auto datapar_pack_function(F const& f)
    {
        using operation = typename datapar_operation<
            hpx::traits::binary_operation_of_v<F, T>>::type;
        using unary_operation = typename datapar_unary_operation<
            hpx::traits::unary_operation_of_v<F, T>>::type;
        if constexpr (!std::is_void_v<operation>)
            return operation{};
        else if constexpr (!std::is_void_v<unary_operation>)
            return unary_operation{};
        else if constexpr (hpx::traits::is_identity_projection_v<F>)
            return hpx::identity{};
        else if constexpr (hpx::traits::has_underlying_function<F>)
            return datapar_pack_function<T>(
                hpx::traits::get_underlying_function(f));
        else
            return f;
    }

    template <typename F, typename T>
    using datapar_pack_function_t =
        decltype(datapar_pack_function<T>(std::declval<F const&>()));

    // Whether the backend applies the operation of F to packs of T with vector
    // instructions (see traits::vector_pack_has_fast_operation).
    template <typename F, typename T, typename Backend>
    constexpr bool datapar_has_fast_operation() noexcept
    {
        using pack =
            traits::datapar_pack_t<traits::datapar_packs<0, Backend>, T>;
        if constexpr (hpx::traits::unary_operation_of_v<F, T> ==
            hpx::traits::unary_operation::square)
        {
            return traits::vector_pack_has_fast_operation_v<pack,
                hpx::traits::binary_operation::multiplies>;
        }
        else
        {
            return traits::vector_pack_has_fast_operation_v<pack,
                hpx::traits::binary_operation_of_v<F, T>>;
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // Projections known to leave the values unchanged (see
    // hpx::traits::is_identity_projection).
    template <typename Proj>
    inline constexpr bool datapar_identity_v =
        hpx::traits::is_identity_projection_v<Proj>;

    ///////////////////////////////////////////////////////////////////////////
    // Unary predicates known to compare their argument of type T with a
    // value: a comparison of T (see datapar_comparison_of) bound to its
    // first (hpx::bind_front) or its second argument (hpx::bind_back), with
    // a value of type T or, for a comparison that converts its arguments to
    // T, an arithmetic value that converts to T. A class type might convert
    // differently with the implicit conversion the comparison applies and
    // the static_cast below, and a floating point value for integral T is
    // converted before the kernel knows whether it compares any element
    // (undefined where the value doesn't fit). pack_predicate gives the
    // operation of the comparison bound to the value converted to T, which
    // compares each lane of a pack of T as the predicate compares an
    // element: a kernel can call it with packs instead of calling the
    // predicate with elements.
    template <typename Op, typename V, typename T>
    inline constexpr bool datapar_comparison_with_value_v =
        !std::is_void_v<datapar_comparison_t<Op, T>> &&
        (std::is_same_v<V, T> ||
            (datapar_comparison_of<Op, T>::converts_value &&
                std::is_arithmetic_v<V> &&
                !(std::is_floating_point_v<V> && std::is_integral_v<T>) &&
                std::is_convertible_v<V const&, T>) );

    template <typename F, typename T>
    struct datapar_bound_comparison : std::false_type
    {
    };

    template <typename Op, std::size_t I, typename V, typename T>
    struct datapar_bound_comparison<
        hpx::detail::bound_front<Op, hpx::util::index_pack<I>, V>, T>
      : std::bool_constant<datapar_comparison_with_value_v<Op, V, T>>
    {
        template <typename F>
        static constexpr auto pack_predicate(F const& f)
        {
            return hpx::bind_front(datapar_comparison_t<Op, T>(),
                static_cast<T>(f.template get_bound_argument<0>()));
        }
    };

    template <typename Op, std::size_t I, typename V, typename T>
    struct datapar_bound_comparison<
        hpx::detail::bound_back<Op, hpx::util::index_pack<I>, V>, T>
      : std::bool_constant<datapar_comparison_with_value_v<Op, V, T>>
    {
        template <typename F>
        static constexpr auto pack_predicate(F const& f)
        {
            return hpx::bind_back(datapar_comparison_t<Op, T>(),
                static_cast<T>(f.template get_bound_argument<0>()));
        }
    };

    // compare_to (remove compares the elements with its value) compares its
    // value with an element as equal_to does
    template <typename V, typename T>
    struct datapar_bound_comparison<compare_to<V>, T>
      : std::bool_constant<datapar_comparison_with_value_v<
            hpx::parallel::detail::equal_to, V, T>>
    {
        template <typename F>
        static constexpr auto pack_predicate(F const& f)
        {
            return hpx::bind_front(
                datapar_comparison_t<hpx::parallel::detail::equal_to, T>(),
                static_cast<T>(f.value_));
        }
    };

    HPX_CXX_CORE_EXPORT template <typename F, typename T>
    inline constexpr bool datapar_bound_comparison_v =
        datapar_bound_comparison<std::decay_t<F>, T>::value;

    // The predicate of datapar_bound_comparison<F, T>::pack_predicate
    template <typename F, typename T>
    using datapar_bound_pack_predicate_t =
        std::decay_t<decltype(datapar_bound_comparison<std::decay_t<F>,
            T>::pack_predicate(std::declval<F>()))>;

    // Whether F is a comparison bound to a value (see
    // datapar_bound_comparison), inside any wrappers that give it a size, a run
    // time or a name (see hpx::traits::underlying_function).
    template <typename F, typename T>
    constexpr bool datapar_wrapped_bound_comparison() noexcept
    {
        if constexpr (datapar_bound_comparison_v<F, T>)
            return true;
        else if constexpr (hpx::traits::has_underlying_function<F>)
            return datapar_wrapped_bound_comparison<
                hpx::traits::underlying_function_t<F>, T>();
        else
            return false;
    }

    // The predicate a kernel calls with packs of T in place of f: the one of
    // datapar_bound_comparison for a comparison bound to a value, inside any
    // wrappers, otherwise f itself.
    template <typename T, typename F>
    constexpr auto datapar_unary_pack_function(F const& f)
    {
        if constexpr (datapar_bound_comparison_v<F, T>)
            return datapar_bound_comparison<F, T>::pack_predicate(f);
        else if constexpr (datapar_wrapped_bound_comparison<F, T>())
            return datapar_unary_pack_function<T>(
                hpx::traits::get_underlying_function(f));
        else
            return f;
    }

    ///////////////////////////////////////////////////////////////////////////
    // The value of compare_to<V>, the predicate replace and count pass on
    // (see hpx::replace, hpx::count and their ranges versions), void for other
    // predicates.
    template <typename F>
    struct datapar_compare_to_value_type
    {
        using type = void;
    };

    template <typename V>
    struct datapar_compare_to_value_type<compare_to<V>>
    {
        using type = V;
    };

    // Whether the value of a compare_to the kernels convert to the element
    // type T compares with the elements of type T as its conversion to T
    // does: always for a value of type T. An integral value is compared with
    // integral elements in their common type (as == compares them), into
    // which the elements convert one to one; an element is equal to it
    // exactly where it is equal to the value converted to T, if that compares
    // equal to the value in the common type (it doesn't for a value of 255
    // and std::int8_t elements: -1 isn't 255 in int). Otherwise no element is
    // equal to it.
    template <typename T, typename V>
    constexpr bool datapar_compare_to_converts(V const& value) noexcept
    {
        if constexpr (std::is_same_v<V, T>)
        {
            return true;
        }
        else
        {
            using common_type = std::common_type_t<T, V>;
            return static_cast<common_type>(static_cast<T>(value)) ==
                static_cast<common_type>(value);
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // The projection the datapar kernels call in place of Proj: hpx::identity
    // for a projection known to be an identity, Proj otherwise (see
    // hpx::traits::identity_projection_for). The checks of the predicates
    // below call it, so that they test the calls the kernels make.
    template <typename Proj>
    using datapar_kernel_projection_t =
        std::decay_t<decltype(hpx::traits::identity_projection_for(
            std::declval<Proj>()))>;

    // Whether Pred, called with the results of Proj1 and Proj2 for packs of
    // types V1 and V2, gives a mask (not a plain bool).
    template <typename Pred, typename Proj1, typename Proj2, typename V1,
        typename V2>
    concept datapar_pack_predicate = requires(Pred& pred,
        datapar_kernel_projection_t<Proj1>& proj1,
        datapar_kernel_projection_t<Proj2>& proj2, V1 const& a, V2 const& b) {
        requires(!std::is_arithmetic_v<std::decay_t<decltype(HPX_INVOKE(
                pred, HPX_INVOKE(proj1, a), HPX_INVOKE(proj2, b)))>>);
        hpx::parallel::traits::all_of(
            HPX_INVOKE(pred, HPX_INVOKE(proj1, a), HPX_INVOKE(proj2, b)));
    };

    // Whether Pred, called with a pack of type V, gives a mask (not a plain
    // bool).
    template <typename Pred, typename V>
    concept datapar_unary_pack_predicate = requires(Pred& pred, V const& v) {
        requires(!std::is_arithmetic_v<std::decay_t<decltype(pred(v))>>);
        hpx::parallel::traits::all_of(pred(v));
    };

    // The vectorpack policy whose datapar kernels a policy runs: the policy
    // itself for the vectorpack policies, to_simd(policy) for the others.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    using datapar_kernel_policy_t =
        std::decay_t<decltype(hpx::execution::experimental::to_simd(
            std::declval<ExPolicy>()))>;

    // The packs of these kernels.
    template <typename ExPolicy>
    using datapar_kernel_packs_t =
        traits::policy_datapar_packs_t<datapar_kernel_policy_t<ExPolicy>>;

    // The native packs of the policy's backend, whatever number of lanes the
    // policy asks for.
    template <typename ExPolicy>
    using datapar_native_packs_t =
        traits::datapar_packs<0, traits::policy_datapar_backend_t<ExPolicy>>;

    // Whether R, the result of a predicate called with packs of type V, is one
    // the reductions of the backends (all_of, any_of, find_first_of, ...) take:
    // bool or the mask of V. Other results (a type with an explicit
    // conversion to bool, say) are accepted by some backends' unconstrained
    // reductions but fail to compile in them.
    template <typename R, typename V>
    concept datapar_mask_result =
        std::is_same_v<std::remove_cvref_t<R>, bool> ||
        std::is_same_v<std::remove_cvref_t<R>,
            hpx::parallel::traits::vector_pack_mask_type_t<V>>;

    // Whether Pred can be called with the results of Proj1 and Proj2 for
    // packs of one lane of types S1 and S2 (the elements themselves with the
    // current backends), as the kernels call it at the ends of the ranges,
    // and gives a result the backend reduces (see datapar_mask_result).
    template <typename Pred, typename Proj1, typename Proj2, typename S1,
        typename S2>
    concept datapar_lane_predicate = requires(Pred& pred,
        datapar_kernel_projection_t<Proj1>& proj1,
        datapar_kernel_projection_t<Proj2>& proj2, S1 const& a, S2 const& b) {
        requires(
            datapar_mask_result<decltype(HPX_INVOKE(pred, HPX_INVOKE(proj1, a),
                                    HPX_INVOKE(proj2, b))),
                S1> ||
            datapar_mask_result<decltype(HPX_INVOKE(pred, HPX_INVOKE(proj1, a),
                                    HPX_INVOKE(proj2, b))),
                S2>);
    };

    // Whether the kernels may call Pred with packs V1 and V2, and with the
    // packs of one lane S1 and S2 at the ends of the ranges; not asked for
    // a known comparison, which is replaced (a wrapper of a typed one, such
    // as std::equal_to<int>, would instantiate its call operator with
    // packs).
    template <bool IsKnown, typename Pred, typename Proj1, typename Proj2,
        typename V1, typename V2, typename S1, typename S2>
    constexpr bool datapar_zip_accepts_packs() noexcept
    {
        if constexpr (IsKnown)
        {
            return false;
        }
        else
        {
            return datapar_pack_predicate<Pred, Proj1, Proj2, V1, V2> &&
                datapar_lane_predicate<Pred, Proj1, Proj2, S1, S2>;
        }
    }

    // The predicate the datapar kernels of the algorithms comparing two
    // ranges element by element (equal, mismatch, find_end, adjacent_find)
    // call with the packs of a zip_iterator of the ranges. A known comparison
    // (see datapar_comparison_of; with identity projections, on ranges of
    // the same value type) is replaced by the operation of
    // hpx::parallel::detail that compares packs lane-wise as it compares
    // elements (comparison). Other predicates are called with the packs
    // of Packs, the ones the kernels run with, if they accept them and the
    // packs of one lane the single elements at the ends of the ranges are
    // passed as, otherwise the kernels take the scalar loop.
    // util::invoke_projected (adjacent_find) is unwrapped, its operator()
    // can't be checked.
    template <typename ZipIterator, typename Pred, typename Proj1,
        typename Proj2, typename Packs = traits::datapar_packs<>>
    struct datapar_zip_predicate
    {
        using comparison = void;
        static constexpr bool is_known = false;
        static constexpr bool accepts_packs = false;
    };

    template <typename Iter1, typename Iter2, typename Pred, typename Proj1,
        typename Proj2, typename Packs>
    struct datapar_zip_predicate<hpx::util::zip_iterator<Iter1, Iter2>, Pred,
        Proj1, Proj2, Packs>
    {
        using value_type1 = std::iter_value_t<Iter1>;
        using value_type2 = std::iter_value_t<Iter2>;

        static constexpr bool identity_projections =
            datapar_identity_v<Proj1> && datapar_identity_v<Proj2>;

        using comparison =
            std::conditional_t<std::is_same_v<value_type1, value_type2> &&
                    identity_projections,
                datapar_comparison_t<Pred, value_type1>, void>;

        static constexpr bool is_known = !std::is_void_v<comparison>;

        static constexpr bool accepts_packs =
            datapar_zip_accepts_packs<is_known, Pred, Proj1, Proj2,
                traits::datapar_pack_t<Packs, value_type1>,
                traits::datapar_pack_t<Packs, value_type2>,
                traits::datapar_pack_t<Packs, value_type1, 1>,
                traits::datapar_pack_t<Packs, value_type2, 1>>();
    };

    template <typename Iter1, typename Iter2, typename Pred, typename Proj,
        typename Packs>
    struct datapar_zip_predicate<hpx::util::zip_iterator<Iter1, Iter2>,
        util::invoke_projected<Pred, Proj>, hpx::identity, hpx::identity, Packs>
      : datapar_zip_predicate<hpx::util::zip_iterator<Iter1, Iter2>,
            std::decay_t<Pred>, std::decay_t<Proj>, std::decay_t<Proj>, Packs>
    {
    };

    // Whether the datapar kernels ExPolicy runs (datapar_kernel_policy_t)
    // can be called for ZipIterator and Pred.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename ZipIterator,
        typename Pred, typename Proj1 = hpx::identity,
        typename Proj2 = hpx::identity>
    constexpr bool datapar_zip_predicate_applies() noexcept
    {
        // (nested, the pack types are named only for datapar compatible
        // ranges)
        if constexpr (util::detail::iterator_datapar_compatible_v<
                          std::decay_t<ZipIterator>,
                          traits::policy_datapar_backend_t<ExPolicy>>)
        {
            using predicate = datapar_zip_predicate<std::decay_t<ZipIterator>,
                std::decay_t<Pred>, std::decay_t<Proj1>, std::decay_t<Proj2>,
                datapar_kernel_packs_t<ExPolicy>>;
            return predicate::is_known || predicate::accepts_packs;
        }
        else
        {
            return false;
        }
    }

    // Whether Pred is a util::invoke_projected whose projection is known to
    // be an identity but isn't hpx::identity.
    template <typename Pred>
    inline constexpr bool datapar_identity_projected_v = false;

    template <typename Pred, typename Proj>
    inline constexpr bool
        datapar_identity_projected_v<util::invoke_projected<Pred, Proj>> =
            !std::is_same_v<std::decay_t<Proj>, hpx::identity> &&
        hpx::traits::is_identity_projection_v<Proj>;

    // The predicate to call the datapar kernels with (see above). A
    // util::invoke_projected (adjacent_find) whose projection is known to be
    // an identity calls hpx::identity instead (as datapar_zip_predicate
    // checks it), so that the projection isn't called with packs. Not
    // noexcept: that copies the predicate, which may throw.
    template <typename ZipIterator, typename Proj1 = hpx::identity,
        typename Proj2 = hpx::identity, typename Pred>
    constexpr decltype(auto) datapar_zip_predicate_of(Pred&& pred)
    {
        using predicate = datapar_zip_predicate<std::decay_t<ZipIterator>,
            std::decay_t<Pred>, std::decay_t<Proj1>, std::decay_t<Proj2>>;
        if constexpr (predicate::is_known)
        {
            return typename predicate::comparison{};
        }
        else if constexpr (datapar_identity_projected_v<std::decay_t<Pred>>)
        {
            return util::invoke_projected<
                typename std::decay_t<Pred>::pred_type, hpx::identity>(
                HPX_FORWARD(Pred, pred).pred_, hpx::identity{});
        }
        else
        {
            return HPX_FORWARD(Pred, pred);
        }
    }

    // Whether pred doesn't hold for the elements (or packs) of two zipped
    // ranges, each after its projection: what the kernels of equal and mismatch
    // look for. A type of its own, not a lambda, as its call has to be inlined
    // always: GCC 13 otherwise calls it for each pack in some programs, which
    // passes the packs through memory (14 instead of 3 times as long as copy
    // for doubles on a Cortex-X925).
    HPX_CXX_CORE_EXPORT template <typename Pred, typename Proj1, typename Proj2>
    struct datapar_zip_differs
    {
        Pred& pred;
        Proj1& proj1;
        Proj2& proj2;

        template <typename Tuple>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr auto operator()(
            Tuple const& t) const
        {
            return !(HPX_INVOKE(pred, HPX_INVOKE(proj1, hpx::get<0>(t)),
                HPX_INVOKE(proj2, hpx::get<1>(t))));
        }
    };

    // (a deduction guide declares no name, so it isn't exported)
    template <typename Pred, typename Proj1, typename Proj2>
    datapar_zip_differs(Pred&, Proj1&, Proj2&)
        -> datapar_zip_differs<Pred, Proj1, Proj2>;

    ///////////////////////////////////////////////////////////////////////////
    // Whether the policies other than the vectorpack ones may call Pred, the
    // predicate of the algorithms comparing two ranges element by element,
    // with packs of T (see hpx::traits::is_simd_safe); asked before
    // datapar_zip_predicate, which would try an unmarked predicate with packs.
    // A util::invoke_projected (adjacent_find) may if its predicate may and
    // its projection is known to be an identity.
    template <typename Pred, typename T>
    inline constexpr bool datapar_zip_simd_safe_v =
        hpx::traits::is_simd_safe_v<Pred, T>;

    template <typename Pred, typename Proj, typename T>
    inline constexpr bool
        datapar_zip_simd_safe_v<util::invoke_projected<Pred, Proj>, T> =
            datapar_identity_v<Proj> && hpx::traits::is_simd_safe_v<Pred, T>;

    ///////////////////////////////////////////////////////////////////////////
    // Whether a policy takes a vector kernel whose result can't differ from
    // the scalar algorithm's. The vectorpack policies (simd, par_simd, ...)
    // always do. The other policies (seq, par, ...) do where the policy's
    // backend (policy_datapar_backend_t: the one given with .with(), the one
    // of the executor, or the configured one) has fast pack operations
    // (has_fast_pack_operations): the emulation runs each pack operation as a
    // loop over the lanes, which is slower than the scalar algorithm.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr bool datapar_policy_takes_kernel_v =
        hpx::is_vectorpack_execution_policy_v<std::decay_t<ExPolicy>> ||
        traits::datapar_backend_traits<traits::policy_datapar_backend_t<
            ExPolicy>>::has_fast_pack_operations;

    ///////////////////////////////////////////////////////////////////////////
    // The value types whose ranges the policies other than the vectorpack
    // ones run through the vector kernels: the vectorizable types the policy's
    // backend loads (loads_value_type; EVE loads plain char only on x86, so
    // other architectures keep the scalar loop for ranges of char with EVE).
    template <typename T, typename Backend>
    inline constexpr bool datapar_kernel_value_type_v =
        is_vectorizable_value_type_v<T, Backend> &&
        traits::datapar_backend_traits<Backend>::template loads_value_type<
            std::remove_cv_t<T>>;

    ///////////////////////////////////////////////////////////////////////////
    // The operations the scan kernel knows for elements of type T: the
    // operation it calls with packs (pack_operation), its neutral value
    // (identity()) and the operation that undoes it exactly
    // (inverse_operation, void if there is none). Addition and, for
    // integers, the bitwise and, or and xor, as hpx::traits::
    // binary_operation_of recognizes them for T: std::plus<T>, std::plus<>,
    // detail::plus, std::bit_and<T>, ..., and wrappers of them. Only the
    // operation for T itself: std::plus<long> on int elements computes in
    // long, which a pack of int doesn't.
    template <hpx::traits::binary_operation Operation, typename T>
    struct datapar_scan_operation_of : std::false_type
    {
    };

    template <typename T>
    struct datapar_scan_operation_of<hpx::traits::binary_operation::plus, T>
      : std::true_type
    {
        using pack_operation = std::plus<>;

        // the operation that takes an element out of a combination again
        // (void where there is none the kernel may use: floating point
        // subtraction rounds)
        using inverse_operation =
            std::conditional_t<std::is_integral_v<T>, std::minus<>, void>;

        // -0.0 for floating point: -0.0 + x is x for every x, +0.0 + -0.0
        // is +0.0
        static constexpr T identity() noexcept
        {
            if constexpr (std::is_floating_point_v<T>)
            {
                return -T(0);
            }
            else
            {
                return T(0);
            }
        }
    };

    // (AllOnes: the identity has all bits set, as for the bitwise and;
    // Inverse: as for addition, xor is its own inverse)
    template <typename PackOp, typename T, bool AllOnes,
        typename Inverse = void>
    struct datapar_scan_bitwise : std::bool_constant<std::is_integral_v<T>>
    {
        using pack_operation = PackOp;
        using inverse_operation = Inverse;

        static constexpr T identity() noexcept
        {
            if constexpr (AllOnes && std::is_integral_v<T>)
            {
                return static_cast<T>(~T(0));
            }
            else
            {
                return T(0);
            }
        }
    };

    template <typename T>
    struct datapar_scan_operation_of<hpx::traits::binary_operation::bit_and, T>
      : datapar_scan_bitwise<std::bit_and<>, T, true>
    {
    };

    template <typename T>
    struct datapar_scan_operation_of<hpx::traits::binary_operation::bit_or, T>
      : datapar_scan_bitwise<std::bit_or<>, T, false>
    {
    };

    template <typename T>
    struct datapar_scan_operation_of<hpx::traits::binary_operation::bit_xor, T>
      : datapar_scan_bitwise<std::bit_xor<>, T, false, std::bit_xor<>>
    {
    };

    HPX_CXX_CORE_EXPORT template <typename Op, typename T>
    struct datapar_scan_operation
      : datapar_scan_operation_of<hpx::traits::binary_operation_of_v<Op, T>, T>
    {
    };

    ///////////////////////////////////////////////////////////////////////////
    // Whether comparing ranges of Iter1 and Iter2 with Pred (after Proj1 and
    // Proj2) element by element can be done with packs compared lane-wise,
    // with the same result: contiguous, non-volatile ranges of the same
    // vectorizable value type, identity projections, and a predicate that
    // may be called with packs (see hpx::traits::is_simd_safe). A known
    // comparison is replaced by the operation of hpx::parallel::detail that
    // compares packs as it compares elements (see datapar_zip_predicate), a
    // marked predicate is called with packs. Floating point qualifies: a
    // comparison gives the same answer per lane as per element (NaN is never
    // equal, -0.0 equals +0.0), and a marked predicate promises the same.
    // The kernels must accept the zipped ranges (datapar_zip_predicate_applies
    // then holds): an admitted call that doesn't run them would select the
    // same overload again for the policies to_non_simd leaves unchanged. A
    // marked predicate that takes no packs is an error: falling back to the
    // scalar loop would hide that the mark is wrong.
    HPX_CXX_CORE_EXPORT template <typename Backend, typename Iter1,
        typename Iter2, typename Pred, typename Proj1 = hpx::identity,
        typename Proj2 = hpx::identity>
    constexpr bool datapar_equality_ranges() noexcept
    {
        // (nested, since the hpx_invoke overloads of the chunks of a
        // partitioned call ask this for an index as Iter1 as well)
        if constexpr (hpx::traits::is_contiguous_iterator_v<Iter1> &&
            hpx::traits::is_contiguous_iterator_v<Iter2>)
        {
            using T = std::iter_value_t<Iter1>;
            if constexpr (std::is_same_v<T, std::iter_value_t<Iter2>> &&
                datapar_kernel_value_type_v<T, Backend> &&
                datapar_identity_v<Proj1> && datapar_identity_v<Proj2> &&
                datapar_zip_simd_safe_v<std::decay_t<Pred>, T>)
            {
                // (nested, the packs of the zipped iterators are named only
                // for value types the backend puts into packs)
                using zip_iterator = hpx::util::zip_iterator<Iter1, Iter2>;
                if constexpr (traits::is_vector_pack_v<traits::datapar_pack_t<
                                  traits::datapar_packs<0, Backend>, T>>)
                {
                    if constexpr (util::detail::iterator_datapar_compatible_v<
                                      zip_iterator, Backend>)
                    {
                        using predicate = datapar_zip_predicate<zip_iterator,
                            std::decay_t<Pred>, std::decay_t<Proj1>,
                            std::decay_t<Proj2>,
                            traits::datapar_packs<0, Backend>>;
                        static_assert(
                            predicate::is_known || predicate::accepts_packs,
                            "a predicate marked with hpx::simd_safe must "
                            "accept packs of the elements");
                        return true;
                    }
                }
            }
        }
        return false;
    }

    // Whether the algorithms comparing two ranges element by element (equal,
    // mismatch, adjacent_find, search, find_end, find_first_of) called with
    // ExPolicy on ranges of Iter1 and Iter2 run the datapar kernels with
    // datapar_kernel_policy_t<ExPolicy>. This is the case for the policies
    // other than the vectorpack ones (which take the kernels where
    // datapar_zip_predicate_applies allows it) where the result can't differ
    // from the scalar algorithm (datapar_equality_ranges); these algorithms
    // only report a position.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Iter2, typename Pred, typename Proj1 = hpx::identity,
        typename Proj2 = hpx::identity>
    constexpr bool datapar_equality_applies() noexcept
    {
        // (nested, datapar_equality_ranges rejects a marked predicate that
        // takes no packs, which the scalar loop runs here)
        if constexpr (!hpx::is_vectorpack_execution_policy_v<
                          std::decay_t<ExPolicy>> &&
            datapar_policy_takes_kernel_v<ExPolicy>)
        {
            return datapar_equality_ranges<
                traits::policy_datapar_backend_t<ExPolicy>, Iter1, Iter2, Pred,
                Proj1, Proj2>();
        }
        else
        {
            return false;
        }
    }

    // The same for the zip_iterator the parallel algorithms partition.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename ZipIterator,
        typename Pred, typename Proj1 = hpx::identity,
        typename Proj2 = hpx::identity>
    struct datapar_equality_applies_zip : std::false_type
    {
    };

    template <typename ExPolicy, typename Iter1, typename Iter2, typename Pred,
        typename Proj1, typename Proj2>
    struct datapar_equality_applies_zip<ExPolicy,
        hpx::util::zip_iterator<Iter1, Iter2>, Pred, Proj1, Proj2>
      : std::bool_constant<datapar_equality_applies<ExPolicy, Iter1, Iter2,
            Pred, Proj1, Proj2>()>
    {
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename ZipIterator,
        typename Pred, typename Proj1 = hpx::identity,
        typename Proj2 = hpx::identity>
    inline constexpr bool datapar_equality_applies_zip_v =
        datapar_equality_applies_zip<ExPolicy, std::decay_t<ZipIterator>, Pred,
            Proj1, Proj2>::value;

    ///////////////////////////////////////////////////////////////////////////
    // Whether ordering the elements of a range of Iter with Comp (after Proj)
    // can be done with packs compared lane-wise by
    // hpx::parallel::detail::less or greater, with the same result: a
    // contiguous, non-volatile range of a vectorizable value type the
    // backend puts into packs, a comparator known to compare with < or >
    // (datapar_order_v) and an identity projection. Floating point
    // qualifies: < gives the same answer per lane as per element (false
    // for NaN, -0.0 isn't less than +0.0).
    HPX_CXX_CORE_EXPORT template <typename Backend, typename Iter,
        typename Comp, typename Proj = hpx::identity>
    constexpr bool datapar_order_range() noexcept
    {
        // (nested, the value type is named only for contiguous iterators)
        if constexpr (hpx::traits::is_contiguous_iterator_v<Iter>)
        {
            using T = std::iter_value_t<Iter>;
            if constexpr (datapar_kernel_value_type_v<T, Backend> &&
                datapar_order_v<Comp, T> != datapar_order::none &&
                datapar_identity_v<Proj>)
            {
                // (nested, the packs are named only for value types the
                // backend puts into packs)
                if constexpr (traits::is_vector_pack_v<traits::datapar_pack_t<
                                  traits::datapar_packs<0, Backend>, T>>)
                {
                    return util::detail::iterator_datapar_compatible_v<Iter,
                        Backend>;
                }
            }
        }
        return false;
    }

    // The same for two ranges of Iter1 and Iter2 compared with each other
    // (lexicographical_compare): both qualify and have the same value type.
    HPX_CXX_CORE_EXPORT template <typename Backend, typename Iter1,
        typename Iter2, typename Comp, typename Proj1 = hpx::identity,
        typename Proj2 = hpx::identity>
    constexpr bool datapar_order_ranges() noexcept
    {
        if constexpr (datapar_order_range<Backend, Iter1, Comp, Proj1>() &&
            datapar_order_range<Backend, Iter2, Comp, Proj2>())
        {
            if constexpr (std::is_same_v<std::iter_value_t<Iter1>,
                              std::iter_value_t<Iter2>>)
            {
                return util::detail::iterator_datapar_compatible_v<
                    hpx::util::zip_iterator<Iter1, Iter2>, Backend>;
            }
        }
        return false;
    }

    // Whether an algorithm ordering elements, called with ExPolicy on a range
    // of Iter, runs its datapar kernel with datapar_kernel_policy_t<ExPolicy>,
    // comparing with hpx::parallel::detail::less or greater instead of
    // calling the comparator: for the policies other than the vectorpack
    // ones, where the result can't differ from the scalar algorithm
    // (datapar_order_range). As for datapar_equality_applies, the kernel
    // must take every call admitted here.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Comp, typename Proj = hpx::identity>
    constexpr bool datapar_order_applies() noexcept
    {
        return !hpx::is_vectorpack_execution_policy_v<std::decay_t<ExPolicy>> &&
            datapar_policy_takes_kernel_v<ExPolicy> &&
            datapar_order_range<traits::policy_datapar_backend_t<ExPolicy>,
                Iter, Comp, Proj>();
    }

    // The same for two ranges of Iter1 and Iter2 (datapar_order_ranges).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Iter2, typename Comp, typename Proj1 = hpx::identity,
        typename Proj2 = hpx::identity>
    constexpr bool datapar_order_applies2() noexcept
    {
        return !hpx::is_vectorpack_execution_policy_v<std::decay_t<ExPolicy>> &&
            datapar_policy_takes_kernel_v<ExPolicy> &&
            datapar_order_ranges<traits::policy_datapar_backend_t<ExPolicy>,
                Iter1, Iter2, Comp, Proj1, Proj2>();
    }

    // The same for the zip_iterator the parallel algorithms partition.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename ZipIterator,
        typename Comp, typename Proj1 = hpx::identity,
        typename Proj2 = hpx::identity>
    struct datapar_order_applies_zip : std::false_type
    {
    };

    template <typename ExPolicy, typename Iter1, typename Iter2, typename Comp,
        typename Proj1, typename Proj2>
    struct datapar_order_applies_zip<ExPolicy,
        hpx::util::zip_iterator<Iter1, Iter2>, Comp, Proj1, Proj2>
      : std::bool_constant<datapar_order_applies2<ExPolicy, Iter1, Iter2, Comp,
            Proj1, Proj2>()>
    {
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename ZipIterator,
        typename Comp, typename Proj1 = hpx::identity,
        typename Proj2 = hpx::identity>
    inline constexpr bool datapar_order_applies_zip_v =
        datapar_order_applies_zip<ExPolicy, std::decay_t<ZipIterator>, Comp,
            Proj1, Proj2>::value;
}    // namespace hpx::parallel::detail

#endif
