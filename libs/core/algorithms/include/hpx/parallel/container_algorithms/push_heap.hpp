//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file parallel/container_algorithms/push_heap.hpp
/// \headerfile hpx/algorithm.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <concepts>
#include <functional>
#include <iterator>
#include <ranges>
#include <utility>
#endif

namespace hpx::ranges {

    /// Moves the last element into the heap formed by the preceding elements.
    /// The range must satisfy the corresponding standard heap precondition.
    /// \param first The beginning of the range.
    /// \param last The sentinel at the end of the range.
    /// \param comp The comparison function (defaults to less-than).
    /// \param proj The projection applied before comparison.
    /// \returns An iterator to the end of the range.
    /// \note This operation runs sequentially and has no policy overload.
    HPX_CXX_CORE_EXPORT inline constexpr struct push_heap_t final
      : hpx::detail::tag_dispatch<push_heap_t, hpx::detail::no_base>
    {
        template <std::random_access_iterator Iter,
            std::sentinel_for<Iter> Sent, typename Comp = std::ranges::less,
            typename Proj = std::identity>
            requires(std::sortable<Iter, Comp, Proj>)
        static Iter invoke_default(
            Iter first, Sent last, Comp comp = Comp{}, Proj proj = Proj{})
        {
            return std::ranges::push_heap(
                first, last, HPX_MOVE(comp), HPX_MOVE(proj));
        }

        /// \param rng The range to modify.
        /// \param comp The comparison function (defaults to less-than).
        /// \param proj The projection applied before comparison.
        /// \returns The end iterator, or dangling for a temporary range.
        template <std::ranges::random_access_range Rng,
            typename Comp = std::ranges::less, typename Proj = std::identity>
            requires(std::sortable<std::ranges::iterator_t<Rng>, Comp, Proj>)
        static std::ranges::borrowed_iterator_t<Rng> invoke_default(
            Rng&& rng, Comp comp = Comp{}, Proj proj = Proj{})
        {
            return std::ranges::push_heap(
                HPX_FORWARD(Rng, rng), HPX_MOVE(comp), HPX_MOVE(proj));
        }
    } push_heap{};
}    // namespace hpx::ranges
