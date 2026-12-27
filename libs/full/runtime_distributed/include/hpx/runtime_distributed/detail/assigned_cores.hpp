//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/naming_base.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <map>
#include <string>
#include <vector>
#endif

namespace hpx::detail {

    // The cores that the localities use on each node. The root locality keeps
    // them, so that localities on the same node run on different cores. Not
    // thread-safe.
    HPX_CXX_EXPORT class assigned_cores
    {
    public:
        // Returns the first of the given number of successive cores for a
        // locality: the first gap that is large enough, which localities have
        // left that are gone, or the cores after all others. That may be more
        // cores than the node has.
        std::uint32_t assign(std::string const& node,
            std::uint32_t const locality_id, std::uint32_t const count)
        {
            std::vector<range>& used =
                nodes_.try_emplace(node, 1, range{}).first->second;

            // the last one before the gap
            auto pos = std::ranges::adjacent_find(
                used, [&](range const& before, range const& after) {
                    return after.first - before.end >= count;
                });
            if (pos == used.end())
            {
                pos = std::prev(pos);
            }

            std::uint32_t const first = pos->end;
            used.insert(
                std::next(pos), range{first, first + count, locality_id});
            return first;
        }

        // Gives back the cores of a locality that is gone, if it has any
        void release(std::uint32_t const locality_id)
        {
            // the first range of each node stays
            if (locality_id == naming::invalid_locality_id)
            {
                return;
            }

            std::ranges::for_each(nodes_, [&](auto& node) {
                std::erase_if(node.second, [&](range const& r) {
                    return r.locality_id == locality_id;
                });
            });
        }

    private:
        struct range
        {
            std::uint32_t first = 0;
            std::uint32_t end = 0;    // one after the last core
            std::uint32_t locality_id = naming::invalid_locality_id;
        };

        // Sorted by their cores, no two overlap. The first one of each node is
        // empty, and belongs to no locality: a gap may start at core 0.
        std::map<std::string, std::vector<range>> nodes_;
    };
}    // namespace hpx::detail
