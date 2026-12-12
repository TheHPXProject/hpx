//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <type_traits>
#endif

namespace hpx::traits {

    /// Tells the algorithms that the iterators of the type \a Iter count: the
    /// value at it + n is *it + n * stride, as for hpx::util::counting_iterator
    /// (with a stride of 1) and for the counting iterators of other libraries.
    /// The data-parallel algorithms build the packs of such a range from its
    /// first value and the stride instead of element by element.
    ///
    /// Specialize it for a counting iterator type (with an arithmetic value
    /// type) deriving from std::true_type and, if its stride is not 1, with
    /// the member function
    ///
    ///     static std::iter_value_t<Iter> stride(Iter const& it);
    ///
    /// which returns the difference of the values of two consecutive
    /// positions.
    HPX_CXX_CORE_EXPORT template <typename Iter, typename Enable = void>
    struct counting_iterator_traits : std::false_type
    {
    };

    /// Whether the iterators of the type \a Iter count (see
    /// counting_iterator_traits).
    HPX_CXX_CORE_EXPORT template <typename Iter>
    inline constexpr bool is_counting_iterator_v =
        counting_iterator_traits<std::remove_cvref_t<Iter>>::value;

    /// The difference of the values of two consecutive positions of the
    /// counting iterator \a it: the stride of its counting_iterator_traits,
    /// 1 if they don't define one.
    HPX_CXX_CORE_EXPORT template <typename Iter>
        requires(is_counting_iterator_v<Iter>)
    HPX_HOST_DEVICE constexpr std::iter_value_t<Iter> counting_iterator_stride(
        Iter const& it)
    {
        using traits_type = counting_iterator_traits<std::remove_cvref_t<Iter>>;
        if constexpr (requires { traits_type::stride(it); })
        {
            return traits_type::stride(it);
        }
        else
        {
            return std::iter_value_t<Iter>(1);
        }
    }

    /// Whether the counting iterators of the type \a Iter have a stride of 1
    /// (their counting_iterator_traits define no stride).
    HPX_CXX_CORE_EXPORT template <typename Iter>
    inline constexpr bool counting_iterator_has_unit_stride_v =
        is_counting_iterator_v<Iter> && !requires(Iter const& it) {
            counting_iterator_traits<std::remove_cvref_t<Iter>>::stride(it);
        };
}    // namespace hpx::traits
