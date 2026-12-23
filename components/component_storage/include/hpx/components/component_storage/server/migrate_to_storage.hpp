//  Copyright (c) 2015-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/serialization.hpp>

#include <hpx/components/component_storage/server/component_storage.hpp>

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
            hpx::id_type const& storage, components::serialized_component&& s,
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
            components::serialized_component s;
            try
            {
                s = components::detail::serialize_component(ptr);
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
