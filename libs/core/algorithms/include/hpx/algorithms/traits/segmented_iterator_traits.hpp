//  Copyright (c) 2007-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/iterator_support.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <utility>
#endif

namespace hpx::traits {

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Iterator, typename Enable = void>
    struct segmented_iterator_traits
    {
        using is_segmented_iterator = std::false_type;
    };

    HPX_CXX_CORE_EXPORT template <typename Iterator, typename Enable>
    struct is_segmented_iterator
      : segmented_iterator_traits<Iterator>::is_segmented_iterator
    {
    };

    ///////////////////////////////////////////////////////////////////////////
    // traits allowing to distinguish iterators which have a purely local
    // representation
    HPX_CXX_CORE_EXPORT template <typename Iterator, typename Enable = void>
    struct segmented_local_iterator_traits
    {
        using is_segmented_local_iterator = std::false_type;

        using iterator = Iterator;
        using local_iterator = Iterator;
        using local_raw_iterator = Iterator;

        static local_raw_iterator const& local(
            local_iterator const& it) noexcept
        {
            return it;
        }

        static local_iterator const& remote(
            local_raw_iterator const& it) noexcept
        {
            return it;
        }

        static local_raw_iterator local(local_iterator&& it) noexcept
        {
            return HPX_MOVE(it);
        }

        static local_iterator remote(local_raw_iterator&& it) noexcept
        {
            return HPX_MOVE(it);
        }
    };

    // MSVC needs this for whatever reason
    template <>
    struct segmented_local_iterator_traits<void>
    {
        using is_segmented_local_iterator = std::false_type;
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Iterator, typename Enable>
    struct is_segmented_local_iterator
      : segmented_local_iterator_traits<Iterator>::is_segmented_local_iterator
    {
    };
}    // namespace hpx::traits
