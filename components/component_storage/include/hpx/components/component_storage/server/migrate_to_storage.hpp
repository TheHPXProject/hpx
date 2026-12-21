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
#include <cstdint>
#include <exception>
#include <memory>
#include <optional>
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

            // where the data holds global ids (managed or unmanaged), see
            // serialization::detail::saved_gid_types
            std::vector<std::uint64_t> id_positions;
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
                auto* futures =
                    preprocess.try_get_extra_data<preprocess_futures>();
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
                    preprocess << ptr;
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
            if (auto* gids =
                    preprocess.try_get_extra_data<preprocess_gid_types>())
            {
                split_gids = gids->move_split_gids();
            }

            serialization::output_archive archive(result.data);
            try
            {
                if (!split_gids.empty())
                {
                    archive.get_extra_data<preprocess_gid_types>()
                        .set_split_gids(
                            preprocess_gid_types::split_gids_type(split_gids));
                }

                // The ids record their positions in the data here. All of it
                // is written to one buffer, as this archive has no chunks.
                auto& saved = archive.get_extra_data<saved_gid_types>();
                archive << ptr;
                archive.flush();
                result.id_positions = saved.move_positions();
            }
            catch (...)
            {
                // The data is lost, and so are the credits it has taken from
                // the archive's list already. Give back all of them once: take
                // the rest out of the archive, which would return them again.
                if (!split_gids.empty())
                {
                    archive.get_extra_data<preprocess_gid_types>()
                        .move_split_gids();
                    preprocess_gid_types::return_credits(split_gids);
                }
                throw;
            }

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

    namespace detail {

        // Sends the serialized state of an object to a storage, which keeps it
        // under the object's id and binds the id to itself (see
        // component_storage::store). Used both by a migration to a storage and
        // by creating an object directly in a storage (see
        // stored_distribution_policy).
        //
        // The storage owns the credits once it has accepted the data. If it
        // refuses them, they come back here. An error that doesn't say whether
        // the storage has the data (e.g. the network) leaves them: a reference
        // kept too long is better than one given back twice.
        //
        // All errors are reported through the future: the migration undoes its
        // changes to the object only then.
        inline hpx::future<hpx::id_type> store_serialized_component(
            hpx::id_type const& storage, serialized_component&& s,
            hpx::id_type const& id, naming::address const& addr)
        {
            using action_type = component_storage::store_action;

            // Prepare everything that has to be allocated first. If this
            // fails, nothing was sent and the credits are still owned here.
            component_data data;
            std::vector<naming::gid_type> credits;
            try
            {
                data = component_data(HPX_MOVE(s.data));
                credits = s.credits;
            }
            catch (...)
            {
                component_storage::return_credits(s.credits);
                return hpx::make_exceptional_future<hpx::id_type>(
                    std::current_exception());
            }

            // From here on it isn't known whether an error was thrown before or
            // after the data was sent, so the credits are left alone.
            try
            {
                return hpx::async<action_type>(storage, HPX_MOVE(data),
                    HPX_MOVE(credits),
                    std::make_optional(HPX_MOVE(s.id_positions)), id, addr)
                    .then(hpx::launch::sync,
                        [credits = HPX_MOVE(s.credits)](
                            hpx::future<hpx::id_type>&& f) {
                            if (f.has_exception())
                            {
                                // look at the error without rethrowing it first
                                std::exception_ptr const ep =
                                    f.get_exception_ptr();
                                if (hpx::get_error(ep) ==
                                    hpx::error::duplicate_component_address)
                                {
                                    component_storage::return_credits(credits);
                                }
                                std::rethrow_exception(ep);
                            }
                            return f.get();
                        });
            }
            catch (...)
            {
                return hpx::make_exceptional_future<hpx::id_type>(
                    std::current_exception());
            }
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
            // An error is reported through the future: the migration undoes
            // its changes to the object only then.
            detail::serialized_component s;
            try
            {
                s = detail::serialize_component(ptr);
            }
            catch (...)
            {
                return hpx::make_exceptional_future<hpx::id_type>(
                    std::current_exception());
            }

            return detail::store_serialized_component(
                storage_, HPX_MOVE(s), to_migrate, ptr->get_current_address());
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
