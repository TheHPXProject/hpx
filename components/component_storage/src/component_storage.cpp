//  Copyright (c) 2015-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/type_support.hpp>

#include <hpx/components/component_storage/component_storage.hpp>

#include <cstddef>
#include <cstdint>
#include <exception>
#include <map>
#include <utility>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx { namespace components {
    namespace {

        // The id given to the client is the id of a storage. The id of a
        // locality is never one: before 2.1.0, the client created a new
        // storage on the locality it was given. It is refused now, as a call
        // written for that would otherwise get a client that refers to no
        // storage. Telling a locality's id apart
        // from a storage's needs no AGAS call (it is in the id's bits).
        hpx::id_type storage_id(hpx::id_type&& id)
        {
            if (naming::is_locality(id))
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "hpx::components::component_storage::component_storage",
                    "the id of a locality ({}) doesn't refer to a storage, "
                    "create one there with "
                    "hpx::new_<hpx::components::component_storage>(locality)",
                    id);
            }
            return HPX_MOVE(id);
        }
    }    // namespace

    component_storage::component_storage(hpx::id_type id)
      : base_type(storage_id(HPX_MOVE(id)))
    {
    }

    component_storage::component_storage(hpx::future<hpx::id_type>&& f)
      : base_type(HPX_MOVE(f))
    {
    }

    component_storage::component_storage(
        hpx::shared_future<hpx::id_type> const& f)
      : base_type(f)
    {
    }

    ///////////////////////////////////////////////////////////////////////////
    hpx::future<hpx::id_type> component_storage::migrate_to_here(
        std::vector<char> const& data, hpx::id_type const& id,
        naming::address const& addr)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        typedef server::component_storage::migrate_to_here_action action_type;
        return hpx::async<action_type>(this->get_id(), data, id, addr);
#else
        HPX_ASSERT(false);
        HPX_UNUSED(data);
        HPX_UNUSED(id);
        HPX_UNUSED(addr);
        return hpx::make_ready_future(hpx::id_type{});
#endif
    }

    hpx::id_type component_storage::migrate_to_here(launch::sync_policy,
        std::vector<char> const& data, hpx::id_type const& id,
        naming::address const& addr)
    {
        return migrate_to_here(data, id, addr).get();
    }

    hpx::future<std::vector<char>> component_storage::migrate_from_here(
        naming::gid_type const& id)
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        typedef server::component_storage::migrate_from_here_action action_type;
        return hpx::async<action_type>(this->get_id(), id);
#else
        HPX_ASSERT(false);
        HPX_UNUSED(id);
        return hpx::make_ready_future(std::vector<char>{});
#endif
    }

    std::vector<char> component_storage::migrate_from_here(
        launch::sync_policy, naming::gid_type const& id)
    {
        return migrate_from_here(id).get();
    }

    hpx::future<std::size_t> component_storage::size() const
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        typedef server::component_storage::size_action action_type;
        return hpx::async<action_type>(this->get_id());
#else
        HPX_ASSERT(false);
        return hpx::make_ready_future(std::size_t{});
#endif
    }

    std::size_t component_storage::size(launch::sync_policy) const
    {
        return size().get();
    }

    hpx::future<server::storage_checkpoint> component_storage::take_checkpoint()
        const
    {
        using action_type = server::component_storage::take_checkpoint_action;
        return hpx::async<action_type>(this->get_id());
    }

    ///////////////////////////////////////////////////////////////////////////
    hpx::future<server::restored_ids> component_storage::bind_restored(
        server::restored_ids translations) const
    {
        return components::bind_restored({*this}, HPX_MOVE(translations));
    }

    namespace {

        server::restored_ids bind_restored_sync(
            std::vector<component_storage> const& storages,
            server::restored_ids translations)
        {
            using server_type = server::component_storage;

            struct active_storage
            {
                component_storage storage;
                std::vector<naming::gid_type> ids;
            };

            std::vector<hpx::future<server::restored_ids>> allocated;
            allocated.reserve(storages.size());
            std::vector<hpx::future<void>> bound;
            bound.reserve(storages.size());
            std::vector<active_storage> active;
            active.reserve(storages.size());

            server::restored_ids result;
            std::exception_ptr error;
            try
            {
                // First the new ids for all of them
                for (component_storage const& storage : storages)
                {
                    allocated.push_back(
                        hpx::async<server_type::allocate_restored_action>(
                            storage.get_id()));
                }
                hpx::wait_all(allocated);

                // A component saved with several of the checkpoints keeps the
                // id of the first storage. The others are deleted with the
                // ids that are dropped here.
                std::exception_ptr alloc_error;
                for (std::size_t i = 0; i != allocated.size(); ++i)
                {
                    try
                    {
                        server::restored_ids ids = allocated[i].get();
                        std::vector<naming::gid_type> keys;
                        keys.reserve(ids.size());
                        for (auto const& [saved, id] : ids)
                        {
                            (void) saved;
                            keys.push_back(
                                naming::detail::get_stripped_gid(id.get_gid()));
                        }
                        active.push_back({storages[i], HPX_MOVE(keys)});
                        result.merge(HPX_MOVE(ids));
                    }
                    catch (...)
                    {
                        if (!alloc_error)
                        {
                            alloc_error = std::current_exception();
                        }
                    }
                }
                if (alloc_error)
                {
                    std::rethrow_exception(alloc_error);
                }

                for (auto const& [saved, id] : translations)
                {
                    if (result.contains(saved))
                    {
                        HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                            "hpx::components::bind_restored",
                            "a translation is given for {}, which is part of "
                            "the checkpoint",
                            saved);
                    }
                }
                translations.merge(result);

                // Nothing changes in any of them, unless all references can be
                // translated (each storage checks its own components only).
                std::vector<
                    hpx::future<std::vector<server::external_reference>>>
                    checks;
                checks.reserve(storages.size());
                for (component_storage const& storage : storages)
                {
                    checks.push_back(
                        hpx::async<server_type::untranslated_action>(
                            storage.get_id(), translations));
                }
                hpx::wait_all(checks);
                std::size_t missing = 0;
                server::external_reference first;
                for (auto& f : checks)
                {
                    auto untranslated = f.get();
                    if (!untranslated.empty() && missing == 0)
                    {
                        first = HPX_MOVE(untranslated.front());
                    }
                    missing += untranslated.size();
                }
                if (missing != 0)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "hpx::components::bind_restored",
                        "{} id(s) the restored components refer to can't be "
                        "translated, e.g. {} ({}) (see "
                        "server::component_storage::untranslated)",
                        missing, first.id, server::describe(first));
                }

                for (component_storage const& storage : storages)
                {
                    bound.push_back(
                        hpx::async<server_type::bind_restored_action>(
                            storage.get_id(), translations));
                }
                hpx::wait_all(bound);
                for (auto& f : bound)
                {
                    f.get();
                }
            }
            catch (...)
            {
                error = std::current_exception();
            }

            if (error)
            {
                // Waiting has to happen outside the catch block: the thread
                // may be resumed on another worker while handling the
                // exception.
                hpx::wait_all_nothrow(allocated);
                hpx::wait_all_nothrow(bound);
                std::vector<hpx::future<void>> aborted;
                aborted.reserve(active.size());
                for (active_storage const& entry : active)
                {
                    try
                    {
                        aborted.push_back(
                            hpx::async<server_type::abort_restored_action>(
                                entry.storage.get_id(), entry.ids));
                    }
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                    catch (...)
                    {
                    }
                }
                hpx::wait_all_nothrow(aborted);
                std::rethrow_exception(error);
            }
            return result;
        }
    }    // namespace

    hpx::future<server::restored_ids> bind_restored(
        std::vector<component_storage> const& storages,
        server::restored_ids translations)
    {
        return hpx::async(
            &bind_restored_sync, storages, HPX_MOVE(translations));
    }
}}    // namespace hpx::components
