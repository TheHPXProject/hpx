//  Copyright (c) 2015-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/lcos_local.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/serialization.hpp>

#include <hpx/runtime_components/server/save_component.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace hpx::components { namespace detail {

    // Serialize the given component into a byte stream.
    //
    // Like for parcels, this needs (at least) two passes. The first one
    // splits the credits of all managed ids the component refers to, and
    // finds the futures that aren't ready yet. It is repeated until there
    // are no such futures left. The last pass writes the data. From then on
    // the data owns the split credits.
    serialized_component serialize_component(
        hpx::function_ref<void(serialization::output_archive&)> save)
    {
        using serialization::detail::preprocess_container;
        using serialization::detail::preprocess_futures;
        using serialization::detail::preprocess_gid_types;
        using serialization::detail::saved_gid_types;

        // The preprocessing archive is allocated on its own: the futures
        // it has seen refer to it until they are ready (see below).
        struct preprocessing
        {
            preprocess_container size;
            serialization::output_archive archive{size};
        };
        auto state = std::make_unique<preprocessing>();
        preprocess_container& size = state->size;
        serialization::output_archive& preprocess = state->archive;

        // Suspend this thread until all futures the preprocessing has seen
        // are ready. Each of them refers to the archive until then. The
        // promise is shared as the callback may still use it when this
        // thread continues.
        auto const wait_for_futures = [&state, &preprocess]() {
            auto* futures = preprocess.try_get_extra_data<preprocess_futures>();
            if (futures == nullptr || !futures->has_futures())
            {
                return false;
            }

            try
            {
                auto ready = std::make_shared<hpx::promise<void>>();
                hpx::future<void> f = ready->get_future();
                (*futures)([ready]() { ready->set_value(); });
                f.get();
            }
            catch (...)
            {
                // The wait couldn't be set up (e.g. an allocation
                // failed), the futures may still call into the archive
                // later. It is not destroyed: leaking it (and the credits
                // it may hold) is safe, freeing it is not.
                [[maybe_unused]] auto* leaked = state.release();
                throw;
            }
            return true;
        };

        while (true)
        {
            preprocess.reset();
            try
            {
                save(preprocess);
            }
            catch (...)
            {
                // the archive must not go away while futures it has seen
                // can still call it
                wait_for_futures();
                throw;
            }

            if (!wait_for_futures())
            {
                break;
            }
        }
        preprocess.flush();

        serialized_component result;
        result.data.reserve(size.size());

        // From here on this function owns the split credits, until the
        // data owns those it has written.
        preprocess_gid_types::split_gids_type split_gids;
        if (auto* gids = preprocess.try_get_extra_data<preprocess_gid_types>())
        {
            split_gids = gids->move_split_gids();
        }

        // Everything that may fail until the result owns the credits is
        // done in here, also creating the archive and making room for the
        // credits in the result.
        std::optional<serialization::output_archive> archive;
        try
        {
            result.credits.reserve(split_gids.size());
            archive.emplace(result.data);
            if (!split_gids.empty())
            {
                archive->get_extra_data<preprocess_gid_types>().set_split_gids(
                    preprocess_gid_types::split_gids_type(split_gids));
            }

            // The ids record their positions in the data here. All of it
            // is written to one buffer, as this archive has no chunks.
            auto& saved = archive->get_extra_data<saved_gid_types>();
            save(*archive);
            archive->flush();
            result.id_positions = saved.move_positions();
        }
        catch (...)
        {
            // The data is lost, and so are the credits it has taken from
            // the archive's list already. Give back all of them once: take
            // the rest out of the archive, which would return them again.
            if (!split_gids.empty())
            {
                if (archive)
                {
                    archive->get_extra_data<preprocess_gid_types>()
                        .move_split_gids();
                }
                preprocess_gid_types::return_credits(split_gids);
            }
            throw;
        }

        if (!split_gids.empty())
        {
            // The serialization has taken the credits it has written (they
            // are invalid in its list now). The others aren't part of the
            // data, they are given back here.
            // (the room for these was made above, this doesn't throw)
            auto left = archive->get_extra_data<preprocess_gid_types>()
                            .move_split_gids();
            HPX_ASSERT(left.size() == split_gids.size());

            for (std::size_t i = 0; i != split_gids.size(); ++i)
            {
                if (left[i].second == naming::invalid_gid &&
                    split_gids[i].second != naming::invalid_gid)
                {
                    result.credits.push_back(split_gids[i].second);
                }
            }
            preprocess_gid_types::return_credits(left);
        }
        return result;
    }
}}    // namespace hpx::components::detail
