//  Copyright (c) 2026 Anshuman Agrawal
//  Copyright (c) 2026 Alexander Strack
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file detail/hierarchical_all_to_all_helpers.hpp
/// Subtree gather/scatter primitives for the hierarchical all_to_all
/// collective. These mirror the existing hierarchical gather_here/
/// gather_there and scatter_to/scatter_from patterns but skip the
/// top-level (inter-group) communicator at level 0.

#pragma once

#include <hpx/config.hpp>

#include <hpx/assert.hpp>
#include <hpx/collectives/create_communicator.hpp>
#include <hpx/collectives/detail/flattened_data.hpp>
#include <hpx/collectives/gather.hpp>
#include <hpx/collectives/scatter.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <utility>
#include <vector>
#endif

namespace hpx::collectives::detail {

    ///////////////////////////////////////////////////////////////////////////
    // subtree_gather_at_top_rep
    //
    // Called by a top-level representative. Gathers data from all sites in
    // its subtree using communicator levels 1..size()-1, skipping level 0
    // (the inter-group communicator).
    //
    // Returns one logical row per subtree site, ordered by subtree site rank.
    //
    // For the flat fallback case (comms.size() <= 1), returns the site's
    // own data wrapped in a single row.
    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename T>
    hpx::future<uniform_rows<T>> subtree_gather_at_top_rep_async(
        hierarchical_communicator const& comms, std::vector<T>&& local_result,
        generation_arg const generation)
    {
        HPX_ASSERT(comms.size() != 0);

        if (comms.size() == 1)
        {
            return hpx::make_ready_future(
                uniform_rows<T>(HPX_MOVE(local_result), 1));
        }

        // Walk bottom-up from leaf (size()-1) to level 1, skipping level 0
        // (the inter-group communicator). At every subtree level this site
        // is the root of the communicator, so we call gather_here.
        std::size_t const last = comms.size() - 1;
        hpx::future<uniform_rows<T>> f = gather_here_impl<uniform_rows<T>>(
            comms.get(last), uniform_rows<T>(HPX_MOVE(local_result), 1),
            comms.site(last), generation, generation_mode::single_step);

        for (std::size_t i = last - 1; i != 0; --i)
        {
            f = f.then(hpx::launch::async,
                [comm = comms.get(i), site = comms.site(i), generation](
                    hpx::future<uniform_rows<T>>&& prev) {
                    return gather_here_impl<uniform_rows<T>>(comm, prev.get(),
                        site, generation, generation_mode::single_step);
                });
        }

        return f;
    }

    HPX_CXX_EXPORT template <typename T>
    uniform_rows<T> subtree_gather_at_top_rep(
        hierarchical_communicator const& comms, std::vector<T>&& local_result,
        generation_arg const generation)
    {
        return subtree_gather_at_top_rep_async(
            comms, HPX_MOVE(local_result), generation)
            .get();
    }

    ///////////////////////////////////////////////////////////////////////////
    // subtree_send_to_top_rep
    //
    // Called by a non-top-level-representative site. Sends this site's data
    // up through the subtree to the top-level representative.
    //
    // For non-rep sites, the entire communicator vector IS the subtree
    // portion (they don't have the inter-group communicator at level 0).
    // This is structurally identical to gather_there(hierarchical_comm):
    // walk bottom-up with gather_here at intermediate levels, then
    // gather_there at the topmost level.
    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename T>
    hpx::future<void> subtree_send_to_top_rep_async(
        hierarchical_communicator const& comms, std::vector<T>&& local_result,
        generation_arg const generation)
    {
        HPX_ASSERT(comms.size() != 0);

        if (comms.size() == 1)
        {
            return gather_there(comms.get(0),
                uniform_rows<T>(HPX_MOVE(local_result), 1), comms.site(0),
                generation, generation_mode::single_step);
        }

        // Walk bottom-up from leaf to level 1, calling gather_here
        // (each intermediate rep gathers from its children).
        std::size_t const last = comms.size() - 1;
        hpx::future<uniform_rows<T>> f = gather_here_impl<uniform_rows<T>>(
            comms.get(last), uniform_rows<T>(HPX_MOVE(local_result), 1),
            comms.site(last), generation, generation_mode::single_step);

        for (std::size_t i = last - 1; i != 0; --i)
        {
            f = f.then(hpx::launch::async,
                [comm = comms.get(i), site = comms.site(i), generation](
                    hpx::future<uniform_rows<T>>&& prev) {
                    return gather_here_impl<uniform_rows<T>>(comm, prev.get(),
                        site, generation, generation_mode::single_step);
                });
        }

        // At the topmost level (level 0 in this site's vector, which is
        // a subtree-internal communicator, NOT the inter-group one),
        // send to the subtree root via gather_there.
        return f.then(hpx::launch::async,
            [comm = comms.get(0), site = comms.site(0), generation](
                hpx::future<uniform_rows<T>>&& prev) {
                return gather_there(comm, prev.get(), site, generation,
                    generation_mode::single_step);
            });
    }

    HPX_CXX_EXPORT template <typename T>
    void subtree_send_to_top_rep(hierarchical_communicator const& comms,
        std::vector<T>&& local_result, generation_arg const generation)
    {
        subtree_send_to_top_rep_async(comms, HPX_MOVE(local_result), generation)
            .get();
    }

    ///////////////////////////////////////////////////////////////////////////
    // subtree_scatter_at_top_rep
    //
    // Called by a top-level representative. Scatters logical rows to all sites
    // in its subtree using communicator levels 1..size()-1,
    // skipping level 0 (the inter-group communicator).
    //
    // Returns this site's row after scattering down the tree.
    //
    // For the flat fallback case (comms.size() <= 1), returns the input row.
    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename T>
    hpx::future<std::vector<T>> subtree_scatter_at_top_rep(
        hierarchical_communicator const& comms, uniform_rows<T>&& data,
        generation_arg const generation)
    {
        HPX_ASSERT(comms.size() != 0);

        // Flat fallback or single-level subtree: the single row belongs to
        // this site.
        if (comms.size() == 1)
        {
            return hpx::make_ready_future(HPX_MOVE(data).unwrap_row());
        }

        // Walk top-down from level 1 through size()-1, partitioning and
        // scattering at each level. At each level, this site is the root of
        // the communicator.
        hpx::future<uniform_rows<T>> f =
            scatter_rows_to(comms.get(1), HPX_MOVE(data), comms.site(1),
                generation, generation_mode::single_step);

        for (std::size_t i = 2; i < comms.size(); ++i)
        {
            f = f.then(hpx::launch::async,
                [comm = comms.get(i), site = comms.site(i), generation](
                    hpx::future<uniform_rows<T>>&& prev) {
                    return scatter_rows_to(comm, prev.get(), site, generation,
                        generation_mode::single_step);
                });
        }

        return hpx::make_future<std::vector<T>>(
            HPX_MOVE(f), [](uniform_rows<T>&& result) {
                return HPX_MOVE(result).unwrap_row();
            });
    }

    ///////////////////////////////////////////////////////////////////////////
    // subtree_receive_from_top_rep
    //
    // Called by a non-top-level-representative site. Receives this site's
    // portion of the scattered data from the top-level representative.
    //
    // For non-rep sites, the entire communicator vector IS the subtree
    // portion. This mirrors scatter_from(hierarchical_comm): receive at
    // level 0, then scatter down through intermediate levels to the leaf.
    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename T>
    hpx::future<std::vector<T>> subtree_receive_from_top_rep(
        hierarchical_communicator const& comms, generation_arg const generation)
    {
        HPX_ASSERT(comms.size() != 0);

        auto [current_communicator, current_site] = comms[0];

        hpx::future<uniform_rows<T>> f =
            scatter_rows_from<T>(current_communicator, current_site, generation,
                generation_mode::single_step);

        for (std::size_t i = 1; i < comms.size(); ++i)
        {
            f = f.then(hpx::launch::async,
                [comm = comms.get(i), site = comms.site(i), generation](
                    hpx::future<uniform_rows<T>>&& prev) {
                    return scatter_rows_to(comm, prev.get(), site, generation,
                        generation_mode::single_step);
                });
        }

        return hpx::make_future<std::vector<T>>(
            HPX_MOVE(f), [](uniform_rows<T>&& result) {
                return HPX_MOVE(result).unwrap_row();
            });
    }

}    // namespace hpx::collectives::detail
