//  Copyright (c) 2016-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/assert.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <concepts>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parallel::detail {

    // The value types the datapar backend puts into packs: the arithmetic
    // types except bool and long double (which not all backends support), of
    // which the backend has packs (has_packs_of; SVE has packs of the fixed
    // width integers only).
    HPX_CXX_CORE_EXPORT template <typename T,
        typename Backend = traits::default_datapar_backend_t>
    inline constexpr bool is_vectorizable_value_type_v =
        std::is_arithmetic_v<T> && !std::is_same_v<std::remove_cv_t<T>, bool> &&
        !std::is_same_v<std::remove_cv_t<T>, long double> &&
        traits::datapar_backend_traits<Backend>::template has_packs_of<
            std::remove_cv_t<T>>;

    // The value types that have packs: the vectorizable ones and tuples of
    // them (the value types of zip_iterators).
    HPX_CXX_CORE_EXPORT template <typename T,
        typename Backend = traits::default_datapar_backend_t>
    struct has_vector_pack
      : std::bool_constant<is_vectorizable_value_type_v<T, Backend>>
    {
    };

    template <typename... T, typename Backend>
    struct has_vector_pack<hpx::tuple<T...>, Backend>
      : std::bool_constant<(has_vector_pack<T, Backend>::value && ...)>
    {
    };

    HPX_CXX_CORE_EXPORT template <typename T,
        typename Backend = traits::default_datapar_backend_t>
    inline constexpr bool has_vector_pack_v =
        has_vector_pack<T, Backend>::value;

    // Whether the packs of both types have the same number of lanes; true if
    // one of the types has no packs (the scalar loops run).
    template <typename T1, typename T2, typename Packs>
    constexpr bool datapar_same_pack_size() noexcept
    {
        if constexpr (has_vector_pack_v<T1, typename Packs::backend> &&
            has_vector_pack_v<T2, typename Packs::backend>)
        {
            return traits::vector_pack_size_v<
                       traits::datapar_pack_t<Packs, T1>> ==
                traits::vector_pack_size_v<traits::datapar_pack_t<Packs, T2>>;
        }
        else
        {
            return true;
        }
    }
}    // namespace hpx::parallel::detail

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parallel::util::detail {

    ///////////////////////////////////////////////////////////////////////////
    // The loops store a pack back only if the iterator's reference is an
    // lvalue reference that can be assigned to (not to const). The reference
    // of a zip_iterator qualifies if one of its elements does; the stores of
    // zip_iterators skip the others (see datapar/zip_iterator.hpp).
    HPX_CXX_CORE_EXPORT template <typename T>
    struct is_lvalue_ref
      : std::bool_constant<std::is_lvalue_reference_v<T> &&
            !std::is_const_v<std::remove_reference_t<T>>>
    {
    };

    template <typename... Ts>
    struct is_lvalue_ref<hpx::tuple<Ts...>>
      : std::disjunction<is_lvalue_ref<Ts>...>
    {
    };

    HPX_CXX_CORE_EXPORT template <typename It>
    inline constexpr bool dereference_is_lvalue_ref_v =
        is_lvalue_ref<decltype(*std::declval<It&>())>::value;

    // The reference is a proxy that writes to the element if a value is
    // assigned to it. Neither a temporary value nor the reference of a
    // zip_iterator is one.
    HPX_CXX_CORE_EXPORT template <typename Ref, typename T>
    struct is_writable_proxy
      : std::bool_constant<!std::is_reference_v<Ref> &&
            !std::is_same_v<std::remove_cv_t<Ref>, T> &&
            std::is_assignable_v<Ref, T>>
    {
    };

    template <typename... Ts, typename T>
    struct is_writable_proxy<hpx::tuple<Ts...>, T> : std::false_type
    {
    };

    HPX_CXX_CORE_EXPORT template <typename It>
    inline constexpr bool dereference_is_writable_proxy_v =
        is_writable_proxy<decltype(*std::declval<It&>()),
            std::iter_value_t<It>>::value;

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename V, typename Iter>
    struct is_pack_aligned_impl
    {
        static HPX_FORCEINLINE bool call(Iter& it) noexcept
        {
            constexpr std::size_t alignment =
                parallel::traits::vector_pack_alignment_v<V>;

            static_assert(
                alignment != 0, "vector_pack_alignment<V> must be non-zero");

            // modulo instead of a bit mask: correct for any alignment, and
            // compiled to a mask when alignment is a power of two
            return (reinterpret_cast<std::uintptr_t>(std::addressof(*it)) %
                       alignment) == 0;
        }
    };

    // Alignment check for the default pack type.
    // Alignment check against an explicitly selected pack type V.
    HPX_CXX_CORE_EXPORT template <typename V, typename Iter>
    HPX_FORCEINLINE bool is_pack_aligned(Iter& it) noexcept
    {
        return is_pack_aligned_impl<V, Iter>::call(it);
    }

    ///////////////////////////////////////////////////////////////////////////
    // The native packs of both value types have the same size and alignment.
    // The packs are formed only for value types that have them (see
    // has_vector_pack; std::simd::vec<long double>, for one, is a disabled
    // type without a size), the others take the scalar loops.
    template <typename Value1, typename Value2, typename Packs>
    struct datapar_packs_compatible
    {
        using pack1_type = traits::datapar_pack_t<Packs, Value1>;
        using pack2_type = traits::datapar_pack_t<Packs, Value2>;

        using type = std::integral_constant<bool,
            traits::vector_pack_size_v<pack1_type> ==
                    traits::vector_pack_size_v<pack2_type> &&
                traits::vector_pack_alignment_v<pack1_type> ==
                    traits::vector_pack_alignment_v<pack2_type>>;
    };

    HPX_CXX_CORE_EXPORT template <typename Iter1, typename Iter2,
        typename Backend>
    struct iterators_datapar_compatible_impl
    {
        using iterator1_type = std::decay_t<Iter1>;
        using iterator2_type = std::decay_t<Iter2>;

        using value1_type = std::iterator_traits<iterator1_type>::value_type;
        using value2_type = std::iterator_traits<iterator2_type>::value_type;

        using type = std::conditional_t<
            hpx::parallel::detail::has_vector_pack_v<value1_type, Backend> &&
                hpx::parallel::detail::has_vector_pack_v<value2_type, Backend>,
            datapar_packs_compatible<value1_type, value2_type,
                traits::datapar_packs<0, Backend>>,
            std::type_identity<std::false_type>>::type;
    };

    HPX_CXX_CORE_EXPORT template <typename Iter1, typename Iter2,
        typename Backend = traits::default_datapar_backend_t>
    struct iterators_datapar_compatible
      : iterators_datapar_compatible_impl<Iter1, Iter2, Backend>::type
    {
    };

    HPX_CXX_CORE_EXPORT template <typename Iter1, typename Iter2,
        typename Backend = traits::default_datapar_backend_t>
    inline constexpr bool iterators_datapar_compatible_v =
        iterators_datapar_compatible<Iter1, Iter2, Backend>::value;

    ///////////////////////////////////////////////////////////////////////////
    // Pack loads and stores cannot access volatile elements.
    HPX_CXX_CORE_EXPORT template <typename Iter, typename Backend>
    struct iterator_datapar_compatible_impl
      : std::bool_constant<
            hpx::parallel::detail::is_vectorizable_value_type_v<
                typename std::iterator_traits<Iter>::value_type, Backend> &&
            !std::is_volatile_v<
                std::remove_reference_t<std::iter_reference_t<Iter>>>>
    {
    };

    HPX_CXX_CORE_EXPORT template <typename Iter,
        typename Backend = traits::default_datapar_backend_t,
        typename Enable = void>
    struct iterator_datapar_compatible : std::false_type
    {
    };

    // (zip_iterators are handled below)
    template <typename Iter, typename Backend>
    struct iterator_datapar_compatible<Iter, Backend,
        std::enable_if_t<std::random_access_iterator<Iter> &&
            !hpx::traits::is_zip_iterator_v<Iter>>>
      : iterator_datapar_compatible_impl<std::decay_t<Iter>, Backend>::type
    {
    };

    // The native packs of the value types of all iterators have the same
    // number of lanes (the loops advance a zip_iterator by the lanes of the
    // first pack).
    template <typename Packs, typename Iter, typename... Iters>
    struct datapar_same_lanes
    {
        template <typename It>
        static constexpr std::size_t lanes = traits::vector_pack_size_v<
            traits::datapar_pack_t<Packs, std::iter_value_t<It>>>;

        static constexpr bool value =
            (true && ... && (lanes<Iters> == lanes<Iter>) );
    };

    // The datapar loops load a pack from each of the iterators of a
    // zip_iterator (see datapar/zip_iterator.hpp). So a zip_iterator is
    // datapar compatible if each of its iterators is, if they are contiguous
    // (the loops can't assemble the tuple of packs of a zip_iterator element
    // by element), and if their packs have the same number of lanes.
    template <typename... Iter, typename Backend>
    struct iterator_datapar_compatible<hpx::util::zip_iterator<Iter...>,
        Backend>
      : std::conjunction<iterator_datapar_compatible<Iter, Backend>...,
            hpx::traits::is_contiguous_iterator<Iter>...,
            datapar_same_lanes<traits::datapar_packs<0, Backend>, Iter...>>
    {
    };

    HPX_CXX_CORE_EXPORT template <typename Iter,
        typename Backend = traits::default_datapar_backend_t>
    inline constexpr bool iterator_datapar_compatible_v =
        iterator_datapar_compatible<Iter, Backend>::value;

    template <typename InIter, typename OutIter, typename Backend>
    inline constexpr bool packed_copy_eligible_v = [] {
        if constexpr (std::is_same_v<
                          typename std::iterator_traits<InIter>::value_type,
                          typename std::iterator_traits<OutIter>::value_type>)
        {
            return iterators_datapar_compatible_v<InIter, OutIter, Backend> &&
                iterator_datapar_compatible_v<InIter, Backend> &&
                iterator_datapar_compatible_v<OutIter, Backend>;
        }
        return false;
    }();

    // Iterators the datapar loops load whole packs from (aligned or
    // unaligned): contiguous iterators, and zip_iterators of them. The loops
    // assemble the packs of other iterators element by element.
    HPX_CXX_CORE_EXPORT template <typename Iter>
    struct iterator_datapar_loadable : hpx::traits::is_contiguous_iterator<Iter>
    {
    };

    template <typename... Iter>
    struct iterator_datapar_loadable<hpx::util::zip_iterator<Iter...>>
      : std::conjunction<hpx::traits::is_contiguous_iterator<Iter>...>
    {
    };

    HPX_CXX_CORE_EXPORT template <typename Iter>
    inline constexpr bool iterator_datapar_loadable_v =
        iterator_datapar_loadable<Iter>::value;

    ///////////////////////////////////////////////////////////////////////////
    // Makes a pack of the values gen(0), gen(1), ... (in this order): they go
    // to an array, which is then loaded as a whole. That is cheaper than
    // setting the lanes one by one (traits::set), and it avoids a code
    // generation bug of MSVC 19.52 (/O2 with /arch:AVX2 or /arch:AVX512), which
    // keeps only the last of the lanes EVE's wide::set sets one after the other.
    HPX_CXX_CORE_EXPORT template <typename V, typename T, typename Gen>
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr V make_vector_pack(Gen&& gen)
    {
        constexpr std::size_t size = traits::vector_pack_size_v<V>;

        T values[size];
        for (std::size_t e = 0; e != size; ++e)
        {
            values[e] = static_cast<T>(gen(e));
        }

        T const* data = &values[0];
        return traits::vector_pack_load<V, T>::unaligned(data);
    }

    // Makes a pack of the values of the elements from it on, for iterators
    // the loops can't load whole packs from: counting iterators (see
    // hpx::traits::counting_iterator_traits) give the lane indices times the
    // stride plus the first value, the others are read element by element.
    HPX_CXX_CORE_EXPORT template <typename V, typename Iter>
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr V make_vector_pack_from(
        Iter const& it)
    {
        using value_type = std::iter_value_t<Iter>;

        if constexpr (hpx::traits::is_counting_iterator_v<Iter>)
        {
            V const first(static_cast<value_type>(*it));
            if constexpr (hpx::traits::counting_iterator_has_unit_stride_v<
                              Iter>)
            {
                return traits::vector_pack_iota<V>() + first;
            }
            else
            {
                return traits::vector_pack_iota<V>() *
                    V(hpx::traits::counting_iterator_stride(it)) +
                    first;
            }
        }
        else
        {
            Iter it1 = it;
            return make_vector_pack<V, value_type>([&](std::size_t) {
                value_type value = *it1;
                ++it1;
                return value;
            });
        }
    }

    // Loads a pack from the elements from it on and moves it past them: as a
    // whole if the iterator allows it, else assembled from the elements. The
    // iterators of a loop may differ in this.
    HPX_CXX_CORE_EXPORT template <typename V, typename Iter>
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr V load_vector_pack_from(Iter& it)
    {
        auto const load = [&]() -> V {
            if constexpr (iterator_datapar_loadable_v<Iter>)
            {
                return traits::vector_pack_load<V,
                    std::iter_value_t<Iter>>::unaligned(it);
            }
            else
            {
                return make_vector_pack_from<V>(it);
            }
        };

        V pack = load();
        std::advance(it, traits::vector_pack_size_v<V>);
        return pack;
    }

    // Stores the lanes of a pack one by one in the elements from dest on: the
    // pack goes to an array (see make_vector_pack) and from there to the
    // elements.
    HPX_CXX_CORE_EXPORT template <typename V, typename OutIter>
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr void store_vector_pack_lanes(
        V pack, OutIter dest)
    {
        if constexpr (!traits::is_vector_pack_v<V>)
        {
            *dest = pack;
        }
        else
        {
            using value_type = typename V::value_type;
            constexpr std::size_t size = traits::vector_pack_size_v<V>;

            value_type values[size];
            value_type* data = &values[0];
            traits::vector_pack_store<V, value_type>::unaligned(pack, data);

            for (std::size_t e = 0; e != size; (void) ++dest, ++e)
            {
                *dest = values[e];
            }
        }
    }

    // Stores a pack in the elements from dest on, which are contiguous unless
    // the pack has one lane only. Elements referred to by proxies are
    // assigned one by one, those that can't be written to are left alone.
    HPX_CXX_CORE_EXPORT template <typename ValueType, bool Aligned = false,
        typename V, typename OutIter>
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr void store_vector_pack(
        V& pack, OutIter& dest)
    {
        if constexpr (dereference_is_writable_proxy_v<OutIter>)
        {
            store_vector_pack_lanes(pack, dest);
        }
        else if constexpr (dereference_is_lvalue_ref_v<OutIter>)
        {
            if constexpr (Aligned)
            {
                traits::vector_pack_store<V, ValueType>::aligned(pack, dest);
            }
            else
            {
                traits::vector_pack_store<V, ValueType>::unaligned(pack, dest);
            }
        }
    }

    // Stores a pack in the elements from dest on and moves dest past them: as
    // a whole if the iterator allows it, else one by one.
    HPX_CXX_CORE_EXPORT template <typename V, typename OutIter>
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr void store_vector_pack_to(
        V pack, OutIter& dest)
    {
        if constexpr (iterator_datapar_loadable_v<OutIter> ||
            !dereference_is_lvalue_ref_v<OutIter>)
        {
            store_vector_pack<std::iter_value_t<OutIter>>(pack, dest);
        }
        else
        {
            store_vector_pack_lanes(pack, dest);
        }
        std::advance(dest, traits::vector_pack_size_v<V>);
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Iter, typename Packs,
        bool IsConst = false, typename Enable = void>
    struct datapar_loop_step
    {
        using value_type = std::iterator_traits<Iter>::value_type;

        using V1 = traits::datapar_pack_t<Packs, value_type, 1>;
        using V = traits::datapar_pack_t<Packs, value_type>;

        template <typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void call1(
            F&& f, Iter& it)
        {
            V1 tmp(traits::vector_pack_load<V1, value_type>::unaligned(it));
            if constexpr (IsConst)
            {
                HPX_INVOKE(f, static_cast<V1 const*>(&tmp));
            }
            else
            {
                HPX_INVOKE(f, &tmp);
                store_vector_pack<value_type>(tmp, it);
            }
            ++it;
        }

        template <typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void callv(
            F&& f, Iter& it)
        {
            V tmp(traits::vector_pack_load<V, value_type>::aligned(it));
            if constexpr (IsConst)
            {
                HPX_INVOKE(f, static_cast<V const*>(&tmp));
            }
            else
            {
                HPX_INVOKE(f, &tmp);
                store_vector_pack<value_type, true>(tmp, it);
            }
            std::advance(it, traits::vector_pack_size_v<V>);
        }

        // a pack from an iterator that is not pack aligned
        template <typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void callu(
            F&& f, Iter& it)
        {
            V tmp(traits::vector_pack_load<V, value_type>::unaligned(it));
            if constexpr (IsConst)
            {
                HPX_INVOKE(f, static_cast<V const*>(&tmp));
            }
            else
            {
                HPX_INVOKE(f, &tmp);
                store_vector_pack<value_type>(tmp, it);
            }
            std::advance(it, traits::vector_pack_size_v<V>);
        }

        template <typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void calls(
            F&& f, Iter& it)
        {
            V tmp = make_vector_pack_from<V>(it);

            if constexpr (IsConst)
            {
                HPX_INVOKE(f, static_cast<V const*>(&tmp));
                std::advance(it, traits::vector_pack_size_v<V>);
            }
            else
            {
                HPX_INVOKE(f, &tmp);
                store_vector_pack_to(tmp, it);
            }
        }
    };

    template <typename I, typename Packs, bool IsConst>
    struct datapar_loop_step<I, Packs, IsConst,
        std::enable_if_t<std::is_integral_v<I>>>
    {
        using V1 = traits::datapar_pack_t<Packs, I, 1>;
        using V = traits::datapar_pack_t<Packs, I>;

        template <typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void call1(F&& f, I& i)
        {
            V1 tmp(i);
            HPX_INVOKE(f, tmp);
            ++i;
        }

        template <typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void callv(F&& f, I& i)
        {
            // the lane indices plus the broadcast first index: a constant
            // and two instructions instead of setting each lane
            V tmp = traits::vector_pack_iota<V>() + V(i);
            HPX_INVOKE(f, tmp);
            i += traits::vector_pack_size_v<V>;
        }

        template <typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void calls(F&& f, I& i)
        {
            callv(HPX_FORWARD(F, f), i);
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Iter, typename Packs,
        typename Enable = void>
    struct datapar_loop_pred_step
    {
        using value_type = std::iterator_traits<Iter>::value_type;

        using V1 = traits::datapar_pack_t<Packs, value_type, 1>;
        using V = traits::datapar_pack_t<Packs, value_type>;

        // Return -1 if the element does not satisfy predicate.
        // Return 0 if predicate satisfies.
        // Note 0 is treated as index since call1() is on scalars,
        // the first element satisfying the predicate would be 0.
        template <typename Pred>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr int call1(
            Pred&& pred, Iter& it)
        {
            V1 tmp(traits::vector_pack_load<V1, value_type>::unaligned(it));
            int const idx = HPX_INVOKE(pred, &tmp);
            if constexpr (dereference_is_lvalue_ref_v<Iter>)
            {
                traits::vector_pack_store<V1, value_type>::unaligned(tmp, it);
            }
            return idx;
        }

        // Return -1 if no element of the vector register satisfies predicate.
        // Returns index to the first element that satisfies the predicate.
        template <typename Pred>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr int callv(
            Pred&& pred, Iter& it)
        {
            V tmp(traits::vector_pack_load<V, value_type>::aligned(it));
            int const idx = HPX_INVOKE(pred, &tmp);
            if constexpr (dereference_is_lvalue_ref_v<Iter>)
            {
                traits::vector_pack_store<V, value_type>::aligned(tmp, it);
            }
            return idx;
        }

        // a pack from an iterator that is not pack aligned
        template <typename Pred>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr int callu(
            Pred&& pred, Iter& it)
        {
            V tmp(traits::vector_pack_load<V, value_type>::unaligned(it));
            int const idx = HPX_INVOKE(pred, &tmp);
            if constexpr (dereference_is_lvalue_ref_v<Iter>)
            {
                traits::vector_pack_store<V, value_type>::unaligned(tmp, it);
            }
            return idx;
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Iter, typename Packs,
        typename Enable = void>
    struct datapar_loop_step_ind
    {
        using value_type = std::iterator_traits<Iter>::value_type;

        using V1 = traits::datapar_pack_t<Packs, value_type, 1>;
        using V = traits::datapar_pack_t<Packs, value_type>;

        template <typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void call1(
            F&& f, Iter& it)
        {
            V1 tmp(traits::vector_pack_load<V1, value_type>::unaligned(it));
            HPX_INVOKE(f, tmp);
            store_vector_pack<value_type>(tmp, it);
            ++it;
        }

        template <typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void callv(
            F&& f, Iter& it)
        {
            V tmp(traits::vector_pack_load<V, value_type>::aligned(it));
            HPX_INVOKE(f, tmp);
            store_vector_pack<value_type, true>(tmp, it);
            std::advance(it, traits::vector_pack_size_v<V>);
        }

        // a pack from an iterator that is not pack aligned
        template <typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void callu(
            F&& f, Iter& it)
        {
            V tmp(traits::vector_pack_load<V, value_type>::unaligned(it));
            HPX_INVOKE(f, tmp);
            store_vector_pack<value_type>(tmp, it);
            std::advance(it, traits::vector_pack_size_v<V>);
        }

        template <typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void calls(
            F&& f, Iter& it)
        {
            V tmp = make_vector_pack_from<V>(it);

            HPX_INVOKE(f, tmp);

            store_vector_pack_to(tmp, it);
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // The steps of loop_idx_n and const_loop_idx_n. Those of const_loop_idx_n
    // (IsConst) pass the packs as const and don't store them back: the
    // algorithms that only read the elements use them, so that parts of a
    // partitioned call that share elements (adjacent_find, overlapping
    // ranges) don't write to the same element concurrently.
    HPX_CXX_CORE_EXPORT template <typename Iter, typename Packs,
        bool IsConst = false>
    struct datapar_loop_idx_step
    {
        using value_type = std::iterator_traits<Iter>::value_type;

        using V1 = traits::datapar_pack_t<Packs, value_type, 1>;
        using V = traits::datapar_pack_t<Packs, value_type>;

        template <typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void call1(
            F&& f, Iter& it, std::size_t base_idx)
        {
            V1 tmp(traits::vector_pack_load<V1, value_type>::unaligned(it));
            if constexpr (IsConst)
            {
                HPX_INVOKE(f, static_cast<V1 const&>(tmp), base_idx);
            }
            else
            {
                HPX_INVOKE(f, tmp, base_idx);
                store_vector_pack<value_type>(tmp, it);
            }
        }

        template <typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void callv(
            F&& f, Iter& it, std::size_t base_idx)
        {
            V tmp(traits::vector_pack_load<V, value_type>::aligned(it));
            if constexpr (IsConst)
            {
                HPX_INVOKE(f, static_cast<V const&>(tmp), base_idx);
            }
            else
            {
                HPX_INVOKE(f, tmp, base_idx);
                store_vector_pack<value_type, true>(tmp, it);
            }
        }

        // a pack from an iterator that is not pack aligned
        template <typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void callu(
            F&& f, Iter& it, std::size_t base_idx)
        {
            V tmp(traits::vector_pack_load<V, value_type>::unaligned(it));
            if constexpr (IsConst)
            {
                HPX_INVOKE(f, static_cast<V const&>(tmp), base_idx);
            }
            else
            {
                HPX_INVOKE(f, tmp, base_idx);
                store_vector_pack<value_type>(tmp, it);
            }
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename V1, typename V2>
    struct invoke_vectorized_in2
    {
        template <typename F, typename Iter1, typename Iter2>
        static constexpr hpx::util::invoke_result_t<F, V1*, V2*> call_aligned(
            F&& f, Iter1& it1, Iter2& it2)
        {
            static_assert(traits::vector_pack_size_v<V1> ==
                    traits::vector_pack_size_v<V2>,
                "the sizes of the vector-packs should be equal");

            using value_type1 = std::iterator_traits<Iter1>::value_type;
            using value_type2 = std::iterator_traits<Iter2>::value_type;

            V1 tmp1(traits::vector_pack_load<V1, value_type1>::aligned(it1));
            V2 tmp2(traits::vector_pack_load<V2, value_type2>::aligned(it2));

            std::advance(it1, traits::vector_pack_size_v<V1>);
            std::advance(it2, traits::vector_pack_size_v<V2>);

            return HPX_INVOKE(HPX_FORWARD(F, f), &tmp1, &tmp2);
        }

        template <typename F, typename Iter1, typename Iter2>
        static constexpr hpx::util::invoke_result_t<F, V1*, V2*> call_unaligned(
            F&& f, Iter1& it1, Iter2& it2)
        {
            static_assert(traits::vector_pack_size_v<V1> ==
                    traits::vector_pack_size_v<V2>,
                "the sizes of the vector-packs should be equal");

            using value_type1 = std::iterator_traits<Iter1>::value_type;
            using value_type2 = std::iterator_traits<Iter2>::value_type;

            V1 tmp1(traits::vector_pack_load<V1, value_type1>::unaligned(it1));
            V2 tmp2(traits::vector_pack_load<V2, value_type2>::unaligned(it2));

            std::advance(it1, traits::vector_pack_size_v<V1>);
            std::advance(it2, traits::vector_pack_size_v<V2>);

            return HPX_INVOKE(HPX_FORWARD(F, f), &tmp1, &tmp2);
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename V1, typename V2>
    struct invoke_vectorized_in2_ind
    {
        template <typename F, typename Iter1, typename Iter2>
        static constexpr auto call_aligned(F&& f, Iter1& it1, Iter2& it2)
        {
            static_assert(traits::vector_pack_size_v<V1> ==
                    traits::vector_pack_size_v<V2>,
                "the sizes of the vector-packs should be equal");

            using value_type1 = std::iterator_traits<Iter1>::value_type;
            using value_type2 = std::iterator_traits<Iter2>::value_type;

            V1 tmp1(traits::vector_pack_load<V1, value_type1>::aligned(it1));
            V2 tmp2(traits::vector_pack_load<V2, value_type2>::aligned(it2));

            std::advance(it1, traits::vector_pack_size_v<V1>);
            std::advance(it2, traits::vector_pack_size_v<V2>);

            return HPX_INVOKE(HPX_FORWARD(F, f), tmp1, tmp2);
        }

        template <typename F, typename Iter1, typename Iter2>
        static constexpr auto call_unaligned(F&& f, Iter1& it1, Iter2& it2)
        {
            static_assert(traits::vector_pack_size_v<V1> ==
                    traits::vector_pack_size_v<V2>,
                "the sizes of the vector-packs should be equal");

            using value_type1 = std::iterator_traits<Iter1>::value_type;
            using value_type2 = std::iterator_traits<Iter2>::value_type;

            V1 tmp1(traits::vector_pack_load<V1, value_type1>::unaligned(it1));
            V2 tmp2(traits::vector_pack_load<V2, value_type2>::unaligned(it2));

            std::advance(it1, traits::vector_pack_size_v<V1>);
            std::advance(it2, traits::vector_pack_size_v<V2>);

            return HPX_INVOKE(HPX_FORWARD(F, f), tmp1, tmp2);
        }
    };

    HPX_CXX_CORE_EXPORT template <typename Iter1, typename Iter2,
        typename Packs>
    struct datapar_loop_step2
    {
        using value1_type = std::iterator_traits<Iter1>::value_type;
        using value2_type = std::iterator_traits<Iter2>::value_type;

        using V11 = traits::datapar_pack_t<Packs, value1_type, 1>;
        using V12 = traits::datapar_pack_t<Packs, value2_type, 1>;

        using V1 = traits::datapar_pack_t<Packs, value1_type>;
        using V2 = traits::datapar_pack_t<Packs, value2_type>;

        template <typename F>
        HPX_HOST_DEVICE
            HPX_FORCEINLINE static constexpr hpx::util::invoke_result<F, V11*,
                V12*>
            call1(F&& f, Iter1& it1, Iter2& it2)
        {
            return invoke_vectorized_in2<V11, V12>::call_unaligned(
                HPX_FORWARD(F, f), it1, it2);
        }

        template <typename F>
        HPX_HOST_DEVICE
            HPX_FORCEINLINE static constexpr hpx::util::invoke_result<F, V1*,
                V2*>
            callv(F&& f, Iter1& it1, Iter2& it2)
        {
            HPX_ASSERT(is_pack_aligned<V1>(it1) && is_pack_aligned<V2>(it2));
            return invoke_vectorized_in2<V1, V2>::call_aligned(
                HPX_FORWARD(F, f), it1, it2);
        }
    };

    HPX_CXX_CORE_EXPORT template <typename Iter1, typename Iter2,
        typename Packs>
    struct datapar_loop_step2_ind
    {
        using value1_type = std::iterator_traits<Iter1>::value_type;
        using value2_type = std::iterator_traits<Iter2>::value_type;

        using V11 = traits::datapar_pack_t<Packs, value1_type, 1>;
        using V12 = traits::datapar_pack_t<Packs, value2_type, 1>;

        using V1 = traits::datapar_pack_t<Packs, value1_type>;
        using V2 = traits::datapar_pack_t<Packs, value2_type>;

        template <typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr auto call1(
            F&& f, Iter1& it1, Iter2& it2)
        {
            return invoke_vectorized_in2_ind<V11, V12>::call_unaligned(
                HPX_FORWARD(F, f), it1, it2);
        }

        template <typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr auto callv(
            F&& f, Iter1& it1, Iter2& it2)
        {
            return invoke_vectorized_in2_ind<V1, V2>::call_aligned(
                HPX_FORWARD(F, f), it1, it2);
        }

        // packs if not both iterators are contiguous
        template <typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr auto calls(
            F&& f, Iter1& it1, Iter2& it2)
        {
            V1 tmp1 = load_vector_pack_from<V1>(it1);
            V2 tmp2 = load_vector_pack_from<V2>(it2);

            return HPX_INVOKE(HPX_FORWARD(F, f), tmp1, tmp2);
        }
    };

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename V>
    struct invoke_vectorized_inout1
    {
        template <typename F, typename InIter, typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void call_aligned(
            F&& f, InIter& it, OutIter& dest)
        {
            using value_type = std::iterator_traits<InIter>::value_type;

            V tmp(traits::vector_pack_load<V, value_type>::aligned(it));

            auto ret = HPX_INVOKE(f, &tmp);
            store_vector_pack<value_type, true>(ret, dest);
            std::advance(it, traits::vector_pack_size_v<V>);
            std::advance(dest, traits::vector_pack_size_v<decltype(ret)>);
        }

        template <typename F, typename InIter, typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void call_unaligned(
            F&& f, InIter& it, OutIter& dest)
        {
            using value_type = std::iterator_traits<InIter>::value_type;

            V tmp(traits::vector_pack_load<V, value_type>::unaligned(it));

            auto ret = HPX_INVOKE(f, &tmp);
            store_vector_pack<value_type>(ret, dest);
            std::advance(it, traits::vector_pack_size_v<V>);
            std::advance(dest, traits::vector_pack_size_v<decltype(ret)>);
        }
    };

    HPX_CXX_CORE_EXPORT template <typename V>
    struct invoke_vectorized_inout1_ind
    {
        template <typename F, typename InIter, typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void call_aligned(
            F&& f, InIter& it, OutIter& dest)
        {
            using value_type = std::iterator_traits<InIter>::value_type;

            V tmp(traits::vector_pack_load<V, value_type>::aligned(it));

            auto ret = HPX_INVOKE(f, tmp);
            store_vector_pack<value_type, true>(ret, dest);
            std::advance(it, traits::vector_pack_size_v<V>);
            std::advance(dest, traits::vector_pack_size_v<decltype(ret)>);
        }

        template <typename F, typename InIter, typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void call_unaligned(
            F&& f, InIter& it, OutIter& dest)
        {
            using value_type = std::iterator_traits<InIter>::value_type;

            V tmp(traits::vector_pack_load<V, value_type>::unaligned(it));

            auto ret = HPX_INVOKE(f, tmp);
            store_vector_pack<value_type>(ret, dest);
            std::advance(it, traits::vector_pack_size_v<V>);
            std::advance(dest, traits::vector_pack_size_v<decltype(ret)>);
        }
    };

    HPX_CXX_CORE_EXPORT template <typename V1, typename V2>
    struct invoke_vectorized_inout2
    {
        template <typename F, typename InIter1, typename InIter2,
            typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void call_aligned(
            F&& f, InIter1& it1, InIter2& it2, OutIter& dest)
        {
            static_assert(traits::vector_pack_size_v<V1> ==
                    traits::vector_pack_size_v<V2>,
                "the sizes of the vector-packs should be equal");

            using value_type1 = std::iterator_traits<InIter1>::value_type;
            using value_type2 = std::iterator_traits<InIter2>::value_type;

            V1 tmp1(traits::vector_pack_load<V1, value_type1>::aligned(it1));
            V2 tmp2(traits::vector_pack_load<V2, value_type2>::aligned(it2));

            auto ret = HPX_INVOKE(f, &tmp1, &tmp2);
            store_vector_pack<value_type1, true>(ret, dest);
            std::advance(it1, traits::vector_pack_size_v<V1>);
            std::advance(it2, traits::vector_pack_size_v<V2>);
            std::advance(dest, traits::vector_pack_size_v<decltype(ret)>);
        }

        template <typename F, typename InIter1, typename InIter2,
            typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void call_unaligned(
            F&& f, InIter1& it1, InIter2& it2, OutIter& dest)
        {
            static_assert(traits::vector_pack_size_v<V1> ==
                    traits::vector_pack_size_v<V2>,
                "the sizes of the vector-packs should be equal");

            using value_type1 = std::iterator_traits<InIter1>::value_type;
            using value_type2 = std::iterator_traits<InIter2>::value_type;

            V1 tmp1(traits::vector_pack_load<V1, value_type1>::unaligned(it1));
            V2 tmp2(traits::vector_pack_load<V2, value_type2>::unaligned(it2));

            auto ret = HPX_INVOKE(f, &tmp1, &tmp2);
            store_vector_pack<value_type1>(ret, dest);
            std::advance(it1, traits::vector_pack_size_v<V1>);
            std::advance(it2, traits::vector_pack_size_v<V2>);
            std::advance(dest, traits::vector_pack_size_v<decltype(ret)>);
        }
    };

    HPX_CXX_CORE_EXPORT template <typename V1, typename V2>
    struct invoke_vectorized_inout2_ind
    {
        template <typename F, typename InIter1, typename InIter2,
            typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void call_aligned(
            F&& f, InIter1& it1, InIter2& it2, OutIter& dest)
        {
            static_assert(traits::vector_pack_size_v<V1> ==
                    traits::vector_pack_size_v<V2>,
                "the sizes of the vector-packs should be equal");

            using value_type1 = std::iterator_traits<InIter1>::value_type;
            using value_type2 = std::iterator_traits<InIter2>::value_type;

            V1 tmp1(traits::vector_pack_load<V1, value_type1>::aligned(it1));
            V2 tmp2(traits::vector_pack_load<V2, value_type2>::aligned(it2));

            auto ret = HPX_INVOKE(f, tmp1, tmp2);
            store_vector_pack<value_type1, true>(ret, dest);
            std::advance(it1, traits::vector_pack_size_v<V1>);
            std::advance(it2, traits::vector_pack_size_v<V2>);
            std::advance(dest, traits::vector_pack_size_v<decltype(ret)>);
        }

        template <typename F, typename InIter1, typename InIter2,
            typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void call_unaligned(
            F&& f, InIter1& it1, InIter2& it2, OutIter& dest)
        {
            static_assert(traits::vector_pack_size_v<V1> ==
                    traits::vector_pack_size_v<V2>,
                "the sizes of the vector-packs should be equal");

            using value_type1 = std::iterator_traits<InIter1>::value_type;
            using value_type2 = std::iterator_traits<InIter2>::value_type;

            V1 tmp1(traits::vector_pack_load<V1, value_type1>::unaligned(it1));
            V2 tmp2(traits::vector_pack_load<V2, value_type2>::unaligned(it2));

            auto ret = HPX_INVOKE(f, tmp1, tmp2);
            store_vector_pack<value_type1>(ret, dest);
            std::advance(it1, traits::vector_pack_size_v<V1>);
            std::advance(it2, traits::vector_pack_size_v<V2>);
            std::advance(dest, traits::vector_pack_size_v<decltype(ret)>);
        }
    };

    HPX_CXX_CORE_EXPORT template <typename Packs>
    struct datapar_transform_loop_step
    {
        template <typename F, typename InIter, typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void call1(
            F&& f, InIter& it, OutIter& dest)
        {
            using value_type = std::iterator_traits<InIter>::value_type;

            using V1 = traits::datapar_pack_t<Packs, value_type, 1>;

            invoke_vectorized_inout1<V1>::call_unaligned(
                HPX_FORWARD(F, f), it, dest);
        }

        template <typename F, typename InIter1, typename InIter2,
            typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void call1(
            F&& f, InIter1& it1, InIter2& it2, OutIter& dest)
        {
            using value_type1 = std::iterator_traits<InIter1>::value_type;
            using value_type2 = std::iterator_traits<InIter2>::value_type;

            using V1 = traits::datapar_pack_t<Packs, value_type1, 1>;
            using V2 = traits::datapar_pack_t<Packs, value_type2, 1>;

            invoke_vectorized_inout2<V1, V2>::call_unaligned(
                HPX_FORWARD(F, f), it1, it2, dest);
        }

        ///////////////////////////////////////////////////////////////////
        template <typename F, typename InIter, typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void callv(
            F&& f, InIter& it, OutIter& dest)
        {
            using value_type = std::iterator_traits<InIter>::value_type;

            using V = traits::datapar_pack_t<Packs, value_type>;

            HPX_ASSERT(is_pack_aligned<V>(it) && is_pack_aligned<V>(dest));
            invoke_vectorized_inout1<V>::call_aligned(
                HPX_FORWARD(F, f), it, dest);
        }

        template <typename F, typename InIter1, typename InIter2,
            typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void callv(
            F&& f, InIter1& it1, InIter2& it2, OutIter& dest)
        {
            using value1_type = std::iterator_traits<InIter1>::value_type;
            using value2_type = std::iterator_traits<InIter2>::value_type;

            using V1 = traits::datapar_pack_t<Packs, value1_type>;
            using V2 = traits::datapar_pack_t<Packs, value2_type>;

            HPX_ASSERT(is_pack_aligned<V1>(it1) && is_pack_aligned<V2>(it2) &&
                is_pack_aligned<V1>(dest));
            invoke_vectorized_inout2<V1, V2>::call_aligned(
                HPX_FORWARD(F, f), it1, it2, dest);
        }

        // packs if not all iterators are contiguous
        template <typename F, typename InIter, typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void calls(
            F&& f, InIter& it, OutIter& dest)
        {
            using value_type = std::iterator_traits<InIter>::value_type;

            using V = traits::datapar_pack_t<Packs, value_type>;

            V tmp = load_vector_pack_from<V>(it);
            store_vector_pack_to(HPX_INVOKE(f, &tmp), dest);
        }

        template <typename F, typename InIter1, typename InIter2,
            typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void calls(
            F&& f, InIter1& it1, InIter2& it2, OutIter& dest)
        {
            using value1_type = std::iterator_traits<InIter1>::value_type;
            using value2_type = std::iterator_traits<InIter2>::value_type;

            using V1 = traits::datapar_pack_t<Packs, value1_type>;
            using V2 = traits::datapar_pack_t<Packs, value2_type>;

            V1 tmp1 = load_vector_pack_from<V1>(it1);
            V2 tmp2 = load_vector_pack_from<V2>(it2);
            store_vector_pack_to(HPX_INVOKE(f, &tmp1, &tmp2), dest);
        }
    };

    HPX_CXX_CORE_EXPORT template <typename Packs>
    struct datapar_transform_loop_step_ind
    {
        template <typename F, typename InIter, typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void call1(
            F&& f, InIter& it, OutIter& dest)
        {
            using value_type = std::iterator_traits<InIter>::value_type;

            using V1 = traits::datapar_pack_t<Packs, value_type, 1>;

            invoke_vectorized_inout1_ind<V1>::call_unaligned(
                HPX_FORWARD(F, f), it, dest);
        }

        template <typename F, typename InIter1, typename InIter2,
            typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void call1(
            F&& f, InIter1& it1, InIter2& it2, OutIter& dest)
        {
            using value_type1 = std::iterator_traits<InIter1>::value_type;
            using value_type2 = std::iterator_traits<InIter2>::value_type;

            using V1 = traits::datapar_pack_t<Packs, value_type1, 1>;
            using V2 = traits::datapar_pack_t<Packs, value_type2, 1>;

            invoke_vectorized_inout2_ind<V1, V2>::call_unaligned(
                HPX_FORWARD(F, f), it1, it2, dest);
        }

        ///////////////////////////////////////////////////////////////////
        template <typename F, typename InIter, typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void callv(
            F&& f, InIter& it, OutIter& dest)
        {
            using value_type = std::iterator_traits<InIter>::value_type;

            using V = traits::datapar_pack_t<Packs, value_type>;

            HPX_ASSERT(is_pack_aligned<V>(it) && is_pack_aligned<V>(dest));
            invoke_vectorized_inout1_ind<V>::call_aligned(
                HPX_FORWARD(F, f), it, dest);
        }

        template <typename F, typename InIter1, typename InIter2,
            typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void callv(
            F&& f, InIter1& it1, InIter2& it2, OutIter& dest)
        {
            using value1_type = std::iterator_traits<InIter1>::value_type;
            using value2_type = std::iterator_traits<InIter2>::value_type;

            using V1 = traits::datapar_pack_t<Packs, value1_type>;
            using V2 = traits::datapar_pack_t<Packs, value2_type>;

            HPX_ASSERT(is_pack_aligned<V1>(it1) && is_pack_aligned<V2>(it2) &&
                is_pack_aligned<V1>(dest));
            invoke_vectorized_inout2_ind<V1, V2>::call_aligned(
                HPX_FORWARD(F, f), it1, it2, dest);
        }

        // packs if not all iterators are contiguous
        template <typename F, typename InIter, typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void calls(
            F&& f, InIter& it, OutIter& dest)
        {
            using value_type = std::iterator_traits<InIter>::value_type;

            using V = traits::datapar_pack_t<Packs, value_type>;

            V tmp = load_vector_pack_from<V>(it);
            store_vector_pack_to(HPX_INVOKE(f, tmp), dest);
        }

        template <typename F, typename InIter1, typename InIter2,
            typename OutIter>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr void calls(
            F&& f, InIter1& it1, InIter2& it2, OutIter& dest)
        {
            using value1_type = std::iterator_traits<InIter1>::value_type;
            using value2_type = std::iterator_traits<InIter2>::value_type;

            using V1 = traits::datapar_pack_t<Packs, value1_type>;
            using V2 = traits::datapar_pack_t<Packs, value2_type>;

            V1 tmp1 = load_vector_pack_from<V1>(it1);
            V2 tmp2 = load_vector_pack_from<V2>(it2);
            store_vector_pack_to(HPX_INVOKE(f, tmp1, tmp2), dest);
        }
    };
}    // namespace hpx::parallel::util::detail

namespace hpx::parallel::detail {

    HPX_CXX_CORE_EXPORT template <typename Mask>
    inline constexpr bool has_mask_lane_access_v =
        requires(Mask const& m, std::size_t idx) {
            { m.get(idx) } -> std::convertible_to<bool>;
        } || requires(Mask const& m, std::size_t idx) {
            { m[idx] } -> std::convertible_to<bool>;
        };

    HPX_CXX_CORE_EXPORT template <typename Mask>
    HPX_HOST_DEVICE HPX_FORCEINLINE bool mask_lane_is_true(
        Mask const& msk, std::size_t i) noexcept
    {
        if constexpr (requires { msk.get(i); })
        {
            return static_cast<bool>(msk.get(i));
        }
        else if constexpr (requires { msk[i]; })
        {
            return static_cast<bool>(msk[i]);
        }
        else
        {
            static_assert(sizeof(Mask) == 0,
                "mask_lane_is_true: unexpected mask type with no lane access");
            return false;
        }
    }

}    // namespace hpx::parallel::detail

#endif
