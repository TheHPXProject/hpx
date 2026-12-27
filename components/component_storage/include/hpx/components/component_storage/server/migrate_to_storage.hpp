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

#include <cstdint>
#include <exception>
#include <memory>
#include <optional>
#include <string>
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
        // refuses them, they come back here.
        //
        // Other errors don't say whether the storage has the data: its answer
        // may be lost, or it couldn't be waited for. The storage is asked then
        // (see component_storage::confirm_store). If it has the data, storing
        // the object has succeeded. If it doesn't, the credits come back.
        //
        // If asking the storage fails as well, the outcome stays unknown, which
        // is reported as an error of its own (hpx::error::unknown_error). The
        // migration is undone then: the id of an object that still lives here
        // (addr has its address) is bound to that object again. The credits
        // stay with the storage: a reference kept too long is better than one
        // given back twice.
        class store_operation
        {
        public:
            store_operation(hpx::id_type const& storage,
                std::vector<naming::gid_type> const& credits,
                hpx::id_type const& id, naming::address const& addr)
              : storage_(storage)
              , credits_(credits)
              , gid_(naming::detail::get_stripped_gid(id.get_gid()))
              , addr_(addr)
              , attempt_(component_storage::next_store_attempt())
            {
            }

            [[nodiscard]] std::uint64_t attempt() const noexcept
            {
                return attempt_;
            }

            // Storing the object failed with the given error
            static hpx::future<hpx::id_type> resolve(
                std::shared_ptr<store_operation> const& op,
                std::exception_ptr const& error)
            {
                if (hpx::get_error(error) ==
                    hpx::error::duplicate_component_address)
                {
                    component_storage::return_credits(op->credits_);
                    return hpx::make_exceptional_future<hpx::id_type>(error);
                }

                try
                {
                    using action_type = component_storage::confirm_store_action;

                    // not run directly, as it may wait for AGAS
                    return hpx::async<action_type>(
                        op->storage_, op->gid_, op->attempt_)
                        .then(hpx::launch::async,
                            [op, error](hpx::future<bool>&& f) {
                                if (f.has_exception())
                                {
                                    op->report_unknown_outcome(
                                        error, f.get_exception_ptr());
                                }
                                else if (!f.get())
                                {
                                    component_storage::return_credits(
                                        op->credits_);
                                    std::rethrow_exception(error);
                                }
                                return hpx::id_type(hpx::invalid_id);
                            });
                }
                catch (...)
                {
                    return hpx::async(
                        [op, error, asking = std::current_exception()]() {
                            op->report_unknown_outcome(error, asking);
                            return hpx::id_type(hpx::invalid_id);
                        });
                }
            }

        private:
            // Storing the object failed with the first error, and asking the
            // storage whether it has the object with the second one
            [[noreturn]] void report_unknown_outcome(
                std::exception_ptr const& error,
                std::exception_ptr const& asking) const
            {
                std::string rebound;
                if (addr_.address_ != nullptr)
                {
                    try
                    {
                        agas::bind(launch::sync, gid_, addr_, addr_.locality_);
                    }
                    catch (std::exception const& e)
                    {
                        rebound = std::string(", failed to bind the id to the "
                                              "object again: ") +
                            e.what();
                    }
                }

                HPX_THROW_EXCEPTION(hpx::error::unknown_error,
                    "store_serialized_component",
                    "it is not known whether the storage {} has the object {}, "
                    "storing it failed: {}, asking the storage failed: {}{}",
                    storage_, gid_, hpx::get_error_what(error),
                    hpx::get_error_what(asking), rebound);
            }

            hpx::id_type storage_;
            std::vector<naming::gid_type> credits_;
            naming::gid_type gid_;
            naming::address addr_;
            std::uint64_t attempt_;
        };

        inline hpx::future<hpx::id_type> store_serialized_component(
            hpx::id_type const& storage, components::serialized_component&& s,
            hpx::id_type const& id, naming::address const& addr)
        {
            using action_type = component_storage::store_action;

            // All errors are reported through the future: the migration undoes
            // its changes to the object only then. Prepare everything that has
            // to be allocated first. If this fails, nothing was sent and the
            // credits are still owned here.
            std::shared_ptr<store_operation> op;
            component_data data;
            try
            {
                op = std::make_shared<store_operation>(
                    storage, s.credits, id, addr);
                data = component_data(HPX_MOVE(s.data));
            }
            catch (...)
            {
                component_storage::return_credits(s.credits);
                return hpx::make_exceptional_future<hpx::id_type>(
                    std::current_exception());
            }

            try
            {
                return hpx::async<action_type>(storage, HPX_MOVE(data),
                    HPX_MOVE(s.credits),
                    std::make_optional(HPX_MOVE(s.id_positions)), id, addr,
                    op->attempt())
                    .then(hpx::launch::sync,
                        [op](hpx::future<hpx::id_type>&& f)
                            -> hpx::future<hpx::id_type> {
                            if (f.has_exception())
                            {
                                return store_operation::resolve(
                                    op, f.get_exception_ptr());
                            }
                            return HPX_MOVE(f);
                        });
            }
            catch (...)
            {
                // The data may have been sent nevertheless
                std::exception_ptr const error = std::current_exception();
                try
                {
                    return store_operation::resolve(op, error);
                }
                catch (...)
                {
                    return hpx::make_exceptional_future<hpx::id_type>(error);
                }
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
