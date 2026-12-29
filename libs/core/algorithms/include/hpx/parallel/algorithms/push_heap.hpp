//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file parallel/algorithms/push_heap.hpp
/// \headerfile hpx/algorithm.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <concepts>
#include <functional>
#include <iterator>
#include <utility>
#endif

namespace hpx {

    /// Moves the last element into the heap formed by the preceding elements.
    /// The range must satisfy the corresponding standard heap precondition.
    /// \param first The beginning of the range.
    /// \param last The end of the range.
    /// \param comp The comparison function (defaults to less-than).
    /// \note This operation runs sequentially and has no policy overload.
    HPX_CXX_CORE_EXPORT inline constexpr struct push_heap_t final
      : hpx::detail::tag_dispatch<push_heap_t, hpx::detail::no_base>
    {
        template <std::random_access_iterator Iter, typename Comp = std::less<>>
        static void invoke_default(Iter first, Iter last, Comp comp = Comp{})
        {
            std::push_heap(first, last, HPX_MOVE(comp));
        }
    } push_heap{};
}    // namespace hpx
