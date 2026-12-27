//  Copyright (c) 2026 Harshit Saini
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/iterator_support.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#endif

namespace hpx::parallel::detail {

    // The position in an output that the chunks of a scan fill one after the
    // other, for algorithms that count the elements a chunk copies in step 1
    // of the scan and copy them to their place in step 3.
    //
    // Outputs that aren't random access carry the iterator through the scan:
    // step 2 advances it past the elements of one chunk at a time. Advancing
    // from the start of the output in each chunk instead would walk the
    // elements of all chunks before it again.
    HPX_CXX_CORE_EXPORT template <typename OutIter>
    struct output_position
    {
        // the position of the start of the output
        static output_position start(OutIter const& dest)
        {
            return output_position{0, true, dest};
        }

        // a chunk that copies count elements, its place isn't known yet
        static output_position elements(std::size_t const count)
        {
            return output_position{count, false, OutIter{}};
        }

        // a chunk whose elements were copied already and end at end
        static output_position end_of(
            OutIter const& /* dest */, OutIter const& end)
        {
            return output_position{0, true, end};
        }

        // the position after a chunk, given the position before it
        static output_position next(
            output_position const& prev, output_position const& chunk)
        {
            if (chunk.is_placed)
            {
                return chunk;
            }
            return start(std::next(prev.position,
                static_cast<std::iter_difference_t<OutIter>>(chunk.count)));
        }

        // the iterator for this position in the output starting at dest
        OutIter get(OutIter const& /* dest */) const
        {
            return position;
        }

        std::size_t count = 0;
        bool is_placed = false;
        OutIter position{};
    };

    // Random access outputs need only the number of elements before a chunk.
    template <std::random_access_iterator OutIter>
    struct output_position<OutIter>
    {
        static constexpr output_position start(OutIter const&) noexcept
        {
            return output_position{0};
        }

        static constexpr output_position elements(
            std::size_t const count) noexcept
        {
            return output_position{count};
        }

        static constexpr output_position end_of(
            OutIter const& dest, OutIter const& end)
        {
            return output_position{
                static_cast<std::size_t>(std::distance(dest, end))};
        }

        static constexpr output_position next(
            output_position const& prev, output_position const& chunk) noexcept
        {
            return output_position{prev.count + chunk.count};
        }

        constexpr OutIter get(OutIter const& dest) const
        {
            return std::next(
                dest, static_cast<std::iter_difference_t<OutIter>>(count));
        }

        std::size_t count = 0;
    };
}    // namespace hpx::parallel::detail
