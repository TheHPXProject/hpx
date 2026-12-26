//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/agas.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/serialization.hpp>

#include <hpx/components/component_storage/server/component_storage.hpp>
#include <hpx/components/component_storage/server/storage_checkpoint.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

HPX_REGISTER_ACTION(hpx::components::server::save_living_component_action,
    component_storage_save_living_component_action)

namespace hpx::components::server {

    namespace {

        // Removes the credits, but keeps what AGAS needs to know about the id:
        // it waits for the end of a migration only for ids marked as
        // migratable, and the addresses of those must not be cached.
        naming::gid_type without_credits(naming::gid_type gid) noexcept
        {
            return naming::detail::
                strip_internal_bits_except_dont_cache_from_gid(gid);
        }
    }    // namespace

    saved_living_component save_living_component(
        naming::gid_type const& id, naming::component_type const type)
    {
        component_saver_type const save = components::saver(type);
        if (save == nullptr)
        {
            return {};
        }

        serialized_component s = save(hpx::id_type(
            without_credits(id), hpx::id_type::management_type::unmanaged));

        // The data is never de-serialized in this run, a restored component
        // gets credits of its own. So the ones that were split off for it are
        // given back right away. The objects stay alive, the component still
        // refers to them.
        component_storage::return_credits(s.credits);

        // This takes over the vector without copying the bytes, see
        // component_data.
        char* const begin = s.data.data();
        std::size_t const size = s.data.size();
        using buffer_type = serialization::serialize_buffer<char>;
        return {.supported = true,
            .data = buffer_type(begin, size, buffer_type::take,
                [data = HPX_MOVE(s.data)](char*) noexcept {}),
            .id_positions = HPX_MOVE(s.id_positions)};
    }

    namespace {

        ///////////////////////////////////////////////////////////////////////
        // Collects the components of a checkpoint: those it is started with,
        // and all components they refer to, directly or through others.
        class checkpoint_collector
        {
        public:
            // The type is the one AGAS knows.
            void add(naming::gid_type const& id, component_type const type,
                serialization::serialize_buffer<char> data,
                std::vector<std::uint64_t> id_positions)
            {
                saved_.insert(id);

                for (std::uint64_t const position : id_positions)
                {
                    naming::gid_type const gid =
                        without_credits(serialization::detail::read_saved_gid(
                            {data.data(), data.size()}, position));
                    if (gid && known_.insert(gid).second)
                    {
                        pending_.push_back(gid);
                    }
                }

                result_.components.push_back({.type_name = type_name(type),
                    .id = naming::detail::get_stripped_gid(id),
                    .data = HPX_MOVE(data),
                    .id_positions = HPX_MOVE(id_positions)});
            }

            // A stored component, either one of the storage this checkpoint is
            // taken of or one a component refers to. Its type may not support
            // checkpoints (it may even be a storage, whose entries hold ids
            // that wouldn't be followed): it is reported as external then,
            // like a living component of such a type.
            //
            // Which types can be saved is registered with each module (see
            // components::saver): this expects the module of the type to be
            // loaded on the locality of the storage, too.
            void add_stored_entry(naming::gid_type const& id,
                component_type const type,
                serialization::serialize_buffer<char> data,
                std::optional<std::vector<std::uint64_t>>&& id_positions)
            {
                if (components::saver(type) == nullptr)
                {
                    saved_.insert(id);
                    result_.external.push_back(
                        {.id = naming::detail::get_stripped_gid(id),
                            .type_name = type_name(type)});
                    return;
                }
                add(id, type, HPX_MOVE(data),
                    positions_of(id, HPX_MOVE(id_positions)));
            }

            // Follows the references until there is nothing new. This is done
            // one by one: each living component is held back only while it is
            // serialized itself.
            storage_checkpoint collect()
            {
                while (!pending_.empty())
                {
                    naming::gid_type const id = pending_.front();
                    pending_.pop_front();

                    // It may be one of the components this started with.
                    if (!saved_.contains(id))
                    {
                        follow(id);
                    }
                }
                return HPX_MOVE(result_);
            }

        private:
            void follow(naming::gid_type const& gid)
            {
                if (naming::is_locality(gid))
                {
                    // A locality is found again by its explicit name, which
                    // AGAS knows also if the locality is gone (an error while
                    // asking fails the checkpoint)
                    std::string name = agas::get_locality_name(launch::sync,
                        hpx::id_type(
                            gid, hpx::id_type::management_type::unmanaged));
                    result_.external.push_back(
                        {.id = naming::detail::get_stripped_gid(gid),
                            .is_locality = true,
                            .is_console = gid == console_,
                            .locality_name = HPX_MOVE(name)});
                    return;
                }

                hpx::id_type const id(
                    gid, hpx::id_type::management_type::unmanaged);

                // The component may move while this looks for it: try again if it
                // isn't there anymore. This gives up at some point, an
                // application should not move its components all the time while
                // it saves them.
                constexpr int max_tries = 20;
                for (int i = 1; /**/; ++i)
                {
                    // Waits until the component isn't migrating. An id that
                    // isn't bound anymore can't be followed: AGAS answers it
                    // with an empty id. An error while asking AGAS fails the
                    // checkpoint, which would miss the component otherwise.
                    hpx::id_type const host =
                        agas::get_colocation_id(launch::sync, id);
                    if (!host)
                    {
                        result_.external.push_back(
                            {.id = naming::detail::get_stripped_gid(gid)});
                        return;
                    }

                    try
                    {
                        if (naming::is_locality(host))
                        {
                            add_living(id, host);
                        }
                        else
                        {
                            add_stored(gid, host);
                        }
                        return;
                    }
                    catch (hpx::exception const& e)
                    {
                        // Both report this if the component isn't there. It may
                        // even be back by now, so this can't be decided by
                        // looking for it again.
                        if (e.get_error() != hpx::error::bad_parameter ||
                            i == max_tries)
                        {
                            throw;
                        }
                    }
                }
            }

            // The component lives on the given locality.
            void add_living(hpx::id_type const& id, hpx::id_type const& host)
            {
                component_type const type =
                    agas::resolve(launch::sync, id).type_;

                saved_living_component saved =
                    hpx::async<save_living_component_action>(
                        host, id.get_gid(), type)
                        .get();
                if (!saved.supported)
                {
                    result_.external.push_back(
                        {.id = naming::detail::get_stripped_gid(id.get_gid()),
                            .type_name = type_name(type)});
                    return;
                }
                add(id.get_gid(), type, HPX_MOVE(saved.data),
                    HPX_MOVE(saved.id_positions));
            }

            // The component is stored in the given storage.
            void add_stored(
                naming::gid_type const& gid, hpx::id_type const& storage)
            {
                while (true)
                {
                    stored_info info =
                        hpx::async<component_storage::get_info_action>(
                            storage, gid)
                            .get();
                    stored_data stored =
                        hpx::async<component_storage::get_data_action>(
                            storage, gid)
                            .get();

                    // It may have been stored again in between.
                    if (info.generation == stored.generation)
                    {
                        add_stored_entry(gid, info.type, stored.data.buffer(),
                            HPX_MOVE(info.id_positions));
                        return;
                    }
                }
            }

            std::string const& type_name(component_type const type)
            {
                auto it = type_names_.find(type);
                if (it == type_names_.end())
                {
                    it = type_names_
                             .emplace(type, agas::get_component_type_name(type))
                             .first;
                }
                return it->second;
            }

        public:
            static std::vector<std::uint64_t> positions_of(
                naming::gid_type const& gid,
                std::optional<std::vector<std::uint64_t>>&& id_positions)
            {
                if (!id_positions)
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "component_storage::take_checkpoint",
                        "the component {} can't be saved: its data was stored "
                        "with migrate_to_here, so it isn't known which ids it "
                        "holds",
                        gid);
                }
                return HPX_MOVE(*id_positions);
            }

        private:
            storage_checkpoint result_;

            // the ids of the components in result_
            std::set<naming::gid_type> saved_;

            // all ids that were referred to so far
            std::set<naming::gid_type> known_;

            // the ones that have not been looked at yet
            std::deque<naming::gid_type> pending_;

            std::map<component_type, std::string> type_names_;
            naming::gid_type const console_ =
                agas::get_console_locality().get_gid();
        };
    }    // namespace

    storage_checkpoint component_storage::take_checkpoint() const
    {
        // The bytes are shared, this doesn't copy them.
        struct stored
        {
            naming::gid_type id;
            component_data data;
            stored_info info;
        };
        std::vector<stored> entries;
        {
            // Restored components that aren't bound yet would be missing from
            // the checkpoint (see bind_restored).
            std::unique_lock<mutex_type> l(mtx_);
            if (holds_unbound_restored())
            {
                l.unlock();
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "component_storage::take_checkpoint",
                    "a component_storage can't be saved while it holds "
                    "restored components that aren't bound yet (see "
                    "bind_restored)");
            }
            entries.reserve(data_.size());
            for (auto const& [gid, e] : data_)
            {
                entries.push_back({gid, e.data, e.info});
            }
        }

        checkpoint_collector collector;
        for (auto& [gid, data, info] : entries)
        {
            // An entry can be left over from a re-creation that couldn't
            // remove it (see trigger_migrate_from_storage_here). The component
            // lives elsewhere then, and is saved only if another one refers to
            // it, or it is gone: AGAS doesn't know the id anymore (the host is
            // empty then). That AGAS can't be asked is an error, though: the
            // checkpoint would miss a component that may be stored here.
            // Stored components are migratable, the storage keeps only the plain
            // ids.
            naming::gid_type migratable = gid;
            naming::detail::set_is_migratable(migratable);
            naming::detail::set_dont_store_in_cache(migratable);

            hpx::id_type const host = agas::get_colocation_id(launch::sync,
                hpx::id_type(
                    migratable, hpx::id_type::management_type::unmanaged));
            if (!host ||
                naming::detail::get_stripped_gid(host.get_gid()) !=
                    naming::detail::get_stripped_gid(this->gid_))
            {
                continue;
            }

            // The component may have been stored here again since the entries
            // were taken, replacing a left over entry: AGAS refers to this
            // storage then, but the bytes taken are those of the old one. The
            // current entry is the one AGAS refers to. (If it is re-created
            // after this, it is saved as it was when it was stored, as with
            // any change while saving.)
            {
                std::lock_guard<mutex_type> l(mtx_);
                auto const it = data_.find(gid);
                if (it == data_.end())
                {
                    continue;    // deleted meanwhile
                }
                if (it->second.info.generation != info.generation)
                {
                    data = it->second.data;
                    info = it->second.info;
                }
            }

            // (each entry is used once, its positions are taken)
            collector.add_stored_entry(gid, info.type, data.buffer(),
                std::exchange(info.id_positions, {}));
        }
        return collector.collect();
    }
    ///////////////////////////////////////////////////////////////////////////
    std::string describe(external_reference const& e)
    {
        if (!e.locality_name.empty())
        {
            return hpx::util::format(
                "the locality named '{}', no locality has that name now",
                e.locality_name);
        }
        if (e.is_locality)
        {
            return "a locality";
        }
        return e.type_name.empty() ? "unknown" : e.type_name;
    }
}    // namespace hpx::components::server
