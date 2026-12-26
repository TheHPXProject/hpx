//  Copyright (c) 2015 Andreas Schaefer
//  Copyright (c) 2023-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/serialization/detail/serialize_collection.hpp>
#include <hpx/serialization/detail/to_size.hpp>
#include <hpx/serialization/serialization_fwd.hpp>
#include <hpx/serialization/traits/needs_preprocessing.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <set>
#include <type_traits>
#include <utility>
#endif

namespace hpx::serialization {

    HPX_CXX_CORE_EXPORT template <typename T, typename Compare,
        typename Allocator>
    void serialize(
        input_archive& ar, std::set<T, Compare, Allocator>& set, unsigned)
    {
        std::uint64_t size;
        ar >> size;

        detail::load_collection(ar, set, detail::to_size(size));
    }

    HPX_CXX_CORE_EXPORT template <typename T, typename Compare,
        typename Allocator>
    void serialize(output_archive& ar,
        std::set<T, Compare, Allocator> const& set, unsigned)
    {
        std::uint64_t const size = set.size();
        ar << size;
        if (size == 0)
            return;

        detail::save_collection(ar, set);
    }

    HPX_CXX_EXPORT template <typename T, typename Compare, typename Allocator>
    void serialize(
        input_archive& ar, std::multiset<T, Compare, Allocator>& set, unsigned)
    {
        std::uint64_t size;
        ar >> size;

        detail::load_collection(ar, set, detail::to_size(size));
    }

    HPX_CXX_EXPORT template <typename T, typename Compare, typename Allocator>
    void serialize(output_archive& ar,
        std::multiset<T, Compare, Allocator> const& set, unsigned)
    {
        std::uint64_t const size = set.size();
        ar << size;
        if (size == 0)
            return;

        detail::save_collection(ar, set);
    }
}    // namespace hpx::serialization

namespace hpx::traits {

    template <typename T, typename Compare, typename Allocator>
    struct needs_preprocessing<std::set<T, Compare, Allocator>>
      : std::bool_constant<detail::elements_need_preprocessing_v<T>>
    {
        static constexpr bool call(
            std::set<T, Compare, Allocator> const& c) noexcept
        {
            return detail::elements_need_preprocessing_for<T>(
                c.begin(), c.end());
        }
    };

    template <typename T, typename Compare, typename Allocator>
    struct needs_preprocessing<std::multiset<T, Compare, Allocator>>
      : std::bool_constant<detail::elements_need_preprocessing_v<T>>
    {
        static constexpr bool call(
            std::multiset<T, Compare, Allocator> const& c) noexcept
        {
            return detail::elements_need_preprocessing_for<T>(
                c.begin(), c.end());
        }
    };
}    // namespace hpx::traits
