//  Copyright (c) 2015-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/checkpoint.hpp>
#include <hpx/modules/components.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>

#include <hpx/components/component_storage/server/component_storage.hpp>

#include <cstddef>
#include <map>
#include <type_traits>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx { namespace components {
    ///////////////////////////////////////////////////////////////////////////
    class HPX_MIGRATE_TO_STORAGE_EXPORT component_storage
      : public client_base<component_storage, server::component_storage>
    {
        typedef client_base<component_storage, server::component_storage>
            base_type;

    public:
        component_storage() = default;

        // Refers to the given storage, like any other client. make_client and
        // make_clients create clients this way, e.g. for
        // hpx::new_<component_storage[]>, hpx::local_new and
        // hpx::util::restore_checkpoint.
        //
        // The id of a locality is never the id of a storage: given one, this
        // throws hpx::exception with hpx::error::bad_parameter. (Before
        // 2.1.0, it created a new storage there.)
        // Create a storage with hpx::new_<component_storage>(locality).
        explicit component_storage(hpx::id_type id);

        component_storage(hpx::future<hpx::id_type>&& f);
        explicit component_storage(hpx::shared_future<hpx::id_type> const& f);

        hpx::future<hpx::id_type> migrate_to_here(std::vector<char> const&,
            hpx::id_type const&, naming::address const&);
        hpx::id_type migrate_to_here(launch::sync_policy,
            std::vector<char> const&, hpx::id_type const&,
            naming::address const&);

        hpx::future<std::vector<char>> migrate_from_here(
            naming::gid_type const&);
        std::vector<char> migrate_from_here(
            launch::sync_policy, naming::gid_type const&);

        future<std::size_t> size() const;
        std::size_t size(launch::sync_policy) const;

        // Gives new ids to the components of this storage, which was created
        // by hpx::util::restore_checkpoint, and makes them refer to each other
        // as before. The given ids translate those that aren't part of the
        // checkpoint, see server::component_storage::bind_restored. Returns
        // the new ids of the restored components, with the ids they had when
        // they were saved as the keys. If this fails, the checkpoint has to be
        // restored again.
        hpx::future<server::restored_ids> bind_restored(
            server::restored_ids translations = {}) const;

        // What hpx::util::save_checkpoint saves for this storage, taken on
        // its locality, see server::component_storage::take_checkpoint.
        hpx::future<server::storage_checkpoint> take_checkpoint() const;

    private:
        // hpx::util::save_checkpoint and restore_checkpoint use these. A
        // storage is saved from any locality: the checkpoint holds what
        // take_checkpoint returns, the same wherever it was called. It is
        // restored on the given locality, its components get ids with
        // bind_restored.
        friend hpx::future<server::storage_checkpoint> tag_invoke(
            hpx::util::save_component_state_t, component_storage const& storage)
        {
            return storage.take_checkpoint();
        }

        friend component_storage tag_invoke(
            hpx::util::restore_component_state_t,
            std::type_identity<component_storage>,
            server::storage_checkpoint&& restored, hpx::id_type const& where)
        {
            return hpx::new_<server::component_storage>(
                where, HPX_MOVE(restored));
        }
    };

    // The same for several storages restored together: components may refer
    // to those of other storages. If a component is part of more than one of
    // the checkpoints (a living component that was saved with each of them),
    // it is restored in the first of those storages only.
    HPX_MIGRATE_TO_STORAGE_EXPORT hpx::future<server::restored_ids>
    bind_restored(std::vector<component_storage> const& storages,
        server::restored_ids translations = {});
}}    // namespace hpx::components

#include <hpx/config/warnings_suffix.hpp>
