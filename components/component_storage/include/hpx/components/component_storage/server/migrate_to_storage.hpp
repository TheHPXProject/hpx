//  Copyright (c) 2015-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/lcos_local.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/serialization.hpp>

#include <hpx/components/component_storage/server/component_storage.hpp>

#include <cstddef>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

namespace hpx::components::server {

    ///////////////////////////////////////////////////////////////////////////
    // Migrate given component to the component storage
    //
    // This is the normal migration of a component (see
    // hpx/runtime_distributed/server/migrate_component.hpp), with the storage
    // as its target. It waits until no actions are running for the object, marks
    // it as migrated, and handles races with other operations. The only
    // difference is in the last step: the object isn't re-created on another
    // locality, its serialized state is sent to the storage instead.
    namespace detail {

        // The serialized state of a component
        struct serialized_component
        {
            std::vector<char> data;

            // The global references (credits) the data owns, one for each
            // managed id the component refers to. They are given back if the
            // data is discarded instead of being de-serialized.
            std::vector<naming::gid_type> credits;
        };

        // Serialize the given component into a byte stream.
        //
        // Like for parcels, this needs (at least) two passes. The first one
        // splits the credits of all managed ids the component refers to, and
        // finds the futures that aren't ready yet. It is repeated until there
        // are no such futures left. The last pass writes the data. From then on
        // the data owns the split credits.
        template <typename Component>
        serialized_component serialize_component(
            std::shared_ptr<Component> const& ptr)
        {
            using serialization::detail::preprocess_container;
            using serialization::detail::preprocess_futures;
            using serialization::detail::preprocess_gid_types;

            preprocess_container size;
            serialization::output_archive preprocess(size);

            while (true)
            {
                preprocess.reset();
                preprocess << ptr;

                auto* futures =
                    preprocess.try_get_extra_data<preprocess_futures>();
                if (futures == nullptr || !futures->has_futures())
                {
                    break;
                }

                // Suspend this thread until all of them are ready. The promise
                // is shared as the callback may still use it when this thread
                // continues.
                auto ready = std::make_shared<hpx::promise<void>>();
                hpx::future<void> f = ready->get_future();
                (*futures)([ready]() { ready->set_value(); });
                f.get();
            }
            preprocess.flush();

            serialized_component result;
            result.data.reserve(size.size());

            preprocess_gid_types::split_gids_type split_gids;
            if (auto* gids =
                    preprocess.try_get_extra_data<preprocess_gid_types>())
            {
                split_gids = gids->move_split_gids();
            }

            serialization::output_archive archive(result.data);
            if (!split_gids.empty())
            {
                archive.get_extra_data<preprocess_gid_types>().set_split_gids(
                    preprocess_gid_types::split_gids_type(split_gids));
            }
            archive << ptr;
            archive.flush();

            if (!split_gids.empty())
            {
                // The serialization has taken the credits it has written (they
                // are invalid in its list now). The others aren't part of the
                // data, they are given back here.
                auto left = archive.get_extra_data<preprocess_gid_types>()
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
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    // The distribution policy that makes the migration use a storage as its
    // target. It supports nothing else but that.
    struct component_storage_policy
    {
        component_storage_policy() = default;

        explicit component_storage_policy(hpx::id_type const& storage)
          : storage_(storage)
        {
        }

        // This is compared to the current locality in order to detect that
        // nothing has to be done. The id of a storage is different from the ids
        // of all localities, thus storing a component on the locality where it
        // lives is possible.
        [[nodiscard]] hpx::id_type get_next_target() const
        {
            return storage_;
        }

        template <typename Action>
        struct async_result
        {
            using type = hpx::future<hpx::id_type>;
        };

        // This is invoked as the last step of the migration on the locality
        // where the object lives. The action would re-create the object on
        // another locality, it isn't used here.
        template <typename Action, typename Component>
        hpx::future<hpx::id_type> async(launch,
            std::shared_ptr<Component> const& ptr,
            hpx::id_type const& to_migrate) const
        {
            using action_type = component_storage::store_action;

            auto [data, credits] = detail::serialize_component(ptr);
            return hpx::async<action_type>(storage_, HPX_MOVE(data),
                HPX_MOVE(credits), to_migrate, ptr->get_current_address());
        }

    private:
        friend class hpx::serialization::access;

        template <typename Archive>
        void serialize(Archive& ar, unsigned int const)
        {
            // clang-format off
            ar & storage_;
            // clang-format on
        }

        hpx::id_type storage_;
    };
}    // namespace hpx::components::server

/// \cond NOINTERNAL
template <>
struct hpx::traits::is_distribution_policy<
    hpx::components::server::component_storage_policy> : std::true_type
{
};
/// \endcond
