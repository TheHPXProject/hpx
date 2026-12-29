//  Copyright (c) 2016-2023 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <type_traits>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parallel::util::detail {

    ///////////////////////////////////////////////////////////////////////////
    template <typename V, typename... Iter>
    struct is_pack_aligned_impl<V, hpx::util::zip_iterator<Iter...>>
    {
        template <std::size_t... Is>
        static HPX_FORCEINLINE bool call(hpx::util::zip_iterator<Iter...>& it,
            hpx::util::index_pack<Is...>) noexcept
        {
            auto& t = it.get_iterator_tuple();
            return (true && ... &&
                is_pack_aligned<hpx::tuple_element_t<Is, V>>(hpx::get<Is>(t)));
        }

        static HPX_FORCEINLINE bool call(
            hpx::util::zip_iterator<Iter...>& it) noexcept
        {
            return call(it, hpx::util::make_index_pack_t<sizeof...(Iter)>());
        }
    };
}    // namespace hpx::parallel::util::detail

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////////
    namespace detail {

        HPX_CXX_CORE_EXPORT template <typename Tuple, typename... Iter,
            std::size_t... Is>
        HPX_FORCEINLINE constexpr Tuple aligned_pack(
            hpx::util::zip_iterator<Iter...> const& iter,
            hpx::util::index_pack<Is...>)
        {
            auto const& t = iter.get_iterator_tuple();
            return hpx::make_tuple(
                vector_pack_load<hpx::tuple_element_t<Is, Tuple>,
                    typename std::iterator_traits<Iter>::value_type>::
                    aligned(hpx::get<Is>(t))...);
        }

        HPX_CXX_CORE_EXPORT template <typename Tuple, typename... Iter,
            std::size_t... Is>
        HPX_FORCEINLINE constexpr Tuple unaligned_pack(
            hpx::util::zip_iterator<Iter...> const& iter,
            hpx::util::index_pack<Is...>)
        {
            auto const& t = iter.get_iterator_tuple();
            return hpx::make_tuple(
                vector_pack_load<hpx::tuple_element_t<Is, Tuple>,
                    typename std::iterator_traits<Iter>::value_type>::
                    unaligned(hpx::get<Is>(t))...);
        }
    }    // namespace detail

    template <typename... Vector, typename ValueType>
    struct vector_pack_load<hpx::tuple<Vector...>, ValueType>
    {
        using value_type = hpx::tuple<Vector...>;

        template <typename... Iter>
        HPX_FORCEINLINE static constexpr value_type aligned(
            hpx::util::zip_iterator<Iter...> const& iter)
        {
            return traits::detail::aligned_pack<value_type>(
                iter, hpx::util::make_index_pack_t<sizeof...(Iter)>());
        }

        template <typename... Iter>
        HPX_FORCEINLINE static constexpr value_type unaligned(
            hpx::util::zip_iterator<Iter...> const& iter)
        {
            return traits::detail::unaligned_pack<value_type>(
                iter, hpx::util::make_index_pack_t<sizeof...(Iter)>());
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    namespace detail {

        // stores the packs of the zipped iterators that can be assigned to,
        // skips the ones of iterators to const (input ranges)
        HPX_CXX_CORE_EXPORT template <typename Tuple, typename... Iter,
            std::size_t... Is>
        HPX_FORCEINLINE constexpr void aligned_pack(Tuple& value,
            hpx::util::zip_iterator<Iter...> const& iter,
            hpx::util::index_pack<Is...>)
        {
            auto const& t = iter.get_iterator_tuple();
            (
                [&] {
                    if constexpr (hpx::parallel::util::detail::is_lvalue_ref<
                                      std::iter_reference_t<Iter>>::value)
                    {
                        vector_pack_store<hpx::tuple_element_t<Is, Tuple>,
                            std::iter_value_t<Iter>>::
                            aligned(hpx::get<Is>(value), hpx::get<Is>(t));
                    }
                }(),
                ...);
        }

        HPX_CXX_CORE_EXPORT template <typename Tuple, typename... Iter,
            std::size_t... Is>
        HPX_FORCEINLINE constexpr void unaligned_pack(Tuple& value,
            hpx::util::zip_iterator<Iter...> const& iter,
            hpx::util::index_pack<Is...>)
        {
            auto const& t = iter.get_iterator_tuple();
            (
                [&] {
                    if constexpr (hpx::parallel::util::detail::is_lvalue_ref<
                                      std::iter_reference_t<Iter>>::value)
                    {
                        vector_pack_store<hpx::tuple_element_t<Is, Tuple>,
                            std::iter_value_t<Iter>>::
                            unaligned(hpx::get<Is>(value), hpx::get<Is>(t));
                    }
                }(),
                ...);
        }
    }    // namespace detail

    template <typename... Vector, typename ValueType>
    struct vector_pack_store<hpx::tuple<Vector...>, ValueType>
    {
        template <typename V, typename... Iter>
        HPX_FORCEINLINE static constexpr void aligned(
            V& value, hpx::util::zip_iterator<Iter...> const& iter)
        {
            traits::detail::aligned_pack(
                value, iter, hpx::util::make_index_pack_t<sizeof...(Iter)>());
        }

        template <typename V, typename... Iter>
        HPX_FORCEINLINE static constexpr void unaligned(
            V& value, hpx::util::zip_iterator<Iter...> const& iter)
        {
            traits::detail::unaligned_pack(
                value, iter, hpx::util::make_index_pack_t<sizeof...(Iter)>());
        }
    };
}    // namespace hpx::parallel::traits

#endif
