//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/agas.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/synchronization.hpp>

#include <hpx/components/component_storage/server/component_storage.hpp>
#include <hpx/components/component_storage/server/storage_checkpoint.hpp>

#include <cstddef>
#include <cstdint>
#include <exception>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace hpx::components {

    namespace {

        // see testing::set_restore_hook
        struct restore_hook
        {
            hpx::spinlock mtx;
            hpx::function<void()> hook;
        };

        restore_hook& get_restore_hook()
        {
            static restore_hook hook;
            return hook;
        }

        void call_restore_hook()
        {
            hpx::function<void()> hook;
            {
                auto& h = get_restore_hook();
                std::lock_guard<hpx::spinlock> l(h.mtx);
                hook = h.hook;
            }

            // called without holding the lock, the hook may wait
            if (hook)
            {
                hook();
            }
        }
    }    // namespace

    void testing::set_restore_hook(hpx::function<void()> hook)
    {
        auto& h = get_restore_hook();
        std::lock_guard<hpx::spinlock> l(h.mtx);
        h.hook = HPX_MOVE(hook);
    }
}    // namespace hpx::components

// Restoring a component_storage from a checkpoint, see
// component_storage::allocate_restored and component_storage::bind_restored.
namespace hpx::components::server {

    namespace {

        // The type numbers may be different in this run, the checkpoint has
        // the names (see agas::get_component_type_name): "derived/base" for a
        // derived type.
        naming::component_type resolve_type(std::string const& name)
        {
            naming::component_type type = to_int(component_enum_type::invalid);
            if (auto const slash = name.find('/'); slash == std::string::npos)
            {
                type = agas::get_component_id(name);
            }
            else
            {
                type = derived_component_type(
                    agas::get_component_id(name.substr(0, slash)),
                    agas::get_component_id(name.substr(slash + 1)));
            }

            // get_component_id registers names it doesn't know yet, so this
            // can't tell whether the type exists in this run. A component
            // can be re-created only on a locality that can create it.
            if (hpx::get_num_localities(launch::sync, type) == 0)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "component_storage::allocate_restored",
                    "no locality can create components of the type {}, which "
                    "the checkpoint holds",
                    name);
            }
            return type;
        }

        // Where to find an id in the translations, see restored_ids
        naming::gid_type key_of(naming::gid_type const& gid) noexcept
        {
            return naming::detail::get_stripped_gid(gid);
        }

        // The translations, completed by the saved localities that had an
        // explicit name: each stands for the locality with that name in this
        // run, unless the given translations say otherwise. A name that no
        // locality has in this run isn't translated (see untranslated).
        restored_ids with_named_localities(restored_ids translations,
            std::vector<external_reference> const& external)
        {
            for (external_reference const& e : external)
            {
                if (!e.is_locality || e.locality_name.empty() ||
                    translations.contains(e.id))
                {
                    continue;
                }

                error_code ec(throwmode::lightweight);
                if (hpx::id_type id = hpx::find_locality(e.locality_name, ec);
                    !ec)
                {
                    translations.add(e.id, HPX_MOVE(id));
                }
            }
            return translations;
        }

        // Looks up what the saved id stands for in this run. Returns an empty
        // id if it isn't known.
        hpx::id_type translate(restored_ids const& translations,
            std::map<naming::gid_type, external_reference const*> const&
                external,
            hpx::id_type const& console, naming::gid_type const& saved)
        {
            if (hpx::id_type id = translations.find(saved))
            {
                return id;
            }

            // The console is the console of this run, also if it is a
            // different process. The number of any other locality means
            // nothing in this run.
            if (auto const it = external.find(key_of(saved));
                it != external.end() && it->second->is_console)
            {
                return console;
            }
            return hpx::invalid_id;
        }

        // Whether the saved id can be replaced by the given one: it has to
        // be valid, and a managed reference needs a managed id, its credits
        // are taken from it.
        bool can_replace(
            naming::gid_type const& saved, hpx::id_type const& id) noexcept
        {
            return id &&
                (!naming::detail::has_credits(saved) ||
                    id.get_management_type() ==
                        hpx::id_type::management_type::managed);
        }

        // Whether the restored component bound to 'gid' is the one the saved
        // id is translated to. Restored together with other storages, a
        // component saved with several checkpoints is restored from one of
        // them only (see hpx::components::bind_restored). The other copies are
        // neither checked nor bound, they are deleted once their ids go away.
        bool is_chosen(restored_ids const& translations,
            naming::gid_type const& gid, naming::gid_type const& saved)
        {
            hpx::id_type const id = translations.find(saved);
            return !id || key_of(id.get_gid()) == key_of(gid);
        }

        // The same, for an id that has to be known (see untranslated)
        hpx::id_type translated(restored_ids const& translations,
            std::map<naming::gid_type, external_reference const*> const&
                external,
            hpx::id_type const& console, naming::gid_type const& saved)
        {
            if (hpx::id_type id =
                    translate(translations, external, console, saved);
                can_replace(saved, id))
            {
                return id;
            }

            // HPX_THROW_EXCEPTION doesn't return
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "component_storage::bind_restored",
                "the id {} can't be translated", key_of(saved));
        }
    }    // namespace

    ///////////////////////////////////////////////////////////////////////////
    component_storage::component_storage(storage_checkpoint restored)
    {
        set_restored(HPX_MOVE(restored));
    }

    // The base classes aren't moved: this is a new instance, which gets its
    // id from whoever creates it (a migration gives it the id of the old one).
    component_storage::component_storage(component_storage&& rhs)
    {
        std::lock_guard<mutex_type> l(rhs.mtx_);
        data_ = std::exchange(rhs.data_, {});
        restored_ = std::exchange(rhs.restored_, std::nullopt);
        restored_external_ = std::exchange(rhs.restored_external_, {});
        pending_ = std::exchange(rhs.pending_, {});
        last_generation_ = rhs.last_generation_;
        failed_ = std::exchange(rhs.failed_, {});
        abandoned_ = std::exchange(rhs.abandoned_, {});
        owns_credits_ = std::exchange(rhs.owns_credits_, true);
    }

    void component_storage::set_restored(storage_checkpoint&& restored)
    {
        if (restored.version != storage_checkpoint::current_version)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "component_storage::set_restored",
                "the checkpoint has the format version {}, this version of "
                "HPX supports {} only",
                restored.version, storage_checkpoint::current_version);
        }

        std::unique_lock<mutex_type> l(mtx_);
        if (restored_ || !data_.empty() || !pending_.empty())
        {
            l.unlock();
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "component_storage::set_restored",
                "a checkpoint can be restored only into an empty "
                "component_storage");
        }
        restored_ = HPX_MOVE(restored);
    }

    ///////////////////////////////////////////////////////////////////////////
    restored_ids component_storage::allocate_restored()
    {
        // Taken out under the lock: allocating twice would duplicate the
        // components. If this fails, it is put back, so that it can be tried
        // again.
        storage_checkpoint restored;
        {
            std::unique_lock<mutex_type> l(mtx_);
            if (!restored_)
            {
                l.unlock();
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "component_storage::allocate_restored",
                    "this component_storage holds no restored components "
                    "without ids (anymore)");
            }
            restored = HPX_MOVE(*restored_);
            restored_.reset();
            allocating_ = true;
        }

        restored_ids result;
        std::exception_ptr error;
        try
        {
            // All types are resolved first: if one of them is unknown,
            // nothing is bound.
            std::map<std::string, naming::component_type> types;
            for (saved_component const& c : restored.components)
            {
                if (!types.contains(c.type_name))
                {
                    types.emplace(c.type_name, resolve_type(c.type_name));
                }
            }

            hpx::id_type const host = this->get_id();
            naming::gid_type const here = agas::get_locality();
            for (saved_component const& c : restored.components)
            {
                naming::component_type const type = types[c.type_name];

                // With all the credits, like the id of a new component (see
                // base_component::get_base_gid_dynamic). A stored component
                // is migratable, and its address must not be cached.
                naming::gid_type gid = agas::get_next_id(1);
                naming::detail::set_is_migratable(gid);
                naming::detail::set_dont_store_in_cache(gid);

                // The id has to be released through AGAS: as it has never been
                // split, it would be deleted directly otherwise, but there is
                // no instance (see detail::decrement_refcnt).
                naming::detail::set_credit_split_mask_for_gid(gid);

                // Everything that allocates is done before the id is bound:
                // once it is, nothing may fail until the id and the pending
                // entry own it. The entry is created in a map of its own, its
                // node is moved into pending_ without allocating.
                naming::gid_type const key = key_of(gid);
                std::map<naming::gid_type, pending_entry> entry;
                entry.emplace(
                    key, pending_entry{.saved = c, .type = type, .host = host});
                auto node = entry.extract(key);
                hpx::id_type& restored_id = result.add(c.id, hpx::invalid_id);
                hpx::id_type id(gid, hpx::id_type::management_type::managed);

                // The address has no instance, but the locality to re-create
                // the component on by default, as for a stored component (see
                // store).
                bool bound = false;
                try
                {
                    bound = agas::bind(launch::sync, key,
                        naming::address(here, type, nullptr), this->gid_);
                }
                catch (...)
                {
                    // the id must not be released through AGAS, as it may not
                    // be bound
                    id.make_unmanaged();
                    throw;
                }
                if (!bound)
                {
                    id.make_unmanaged();
                    HPX_THROW_EXCEPTION(hpx::error::duplicate_component_address,
                        "component_storage::allocate_restored",
                        "failed to bind the new id {} to storage {}", key,
                        gid_);
                }

                // From here on, AGAS asks this storage to delete the component
                // once nothing refers to it anymore (see destroy_component).
                {
                    std::lock_guard<mutex_type> l(mtx_);
                    pending_.insert(HPX_MOVE(node));
                }
                restored_id = HPX_MOVE(id);
            }
        }
        catch (...)
        {
            error = std::current_exception();
        }

        if (error)
        {
            // The components bound so far are deleted once their ids go away,
            // AGAS asks this storage to do so. This may suspend, which must not
            // happen in the catch block.
            result.clear();
            {
                std::lock_guard<mutex_type> l(mtx_);
                restored_ = HPX_MOVE(restored);
                allocating_ = false;
            }
            std::rethrow_exception(error);
        }

        // needed for translating the references to the console later
        std::lock_guard<mutex_type> l(mtx_);
        restored_external_ = HPX_MOVE(restored.external);
        allocating_ = false;
        return result;
    }

    ///////////////////////////////////////////////////////////////////////////
    std::vector<external_reference> component_storage::untranslated(
        restored_ids const& translations) const
    {
        std::vector<std::pair<naming::gid_type, saved_component>> pending;
        std::vector<external_reference> external;
        {
            std::lock_guard<mutex_type> l(mtx_);
            for (auto const& [gid, e] : pending_)
            {
                if (is_chosen(translations, gid, e.saved.id))
                {
                    pending.emplace_back(gid, e.saved);
                }
            }
            external = restored_external_;
        }

        std::map<naming::gid_type, external_reference const*> known;
        for (external_reference const& e : external)
        {
            known.emplace(key_of(e.id), &e);
        }

        // (the components to bind are chosen by the given translations only)
        restored_ids const all = with_named_localities(translations, external);

        // Exactly what bind_restored will check: a missing id fails as well
        // as one that can't replace the saved one.
        error_code ec(throwmode::lightweight);
        hpx::id_type const console = agas::get_console_locality(ec);
        std::map<naming::gid_type, external_reference> result;
        for (auto const& [gid, c] : pending)
        {
            std::span<char const> const data(c.data.data(), c.data.size());
            for (std::uint64_t const position : c.id_positions)
            {
                naming::gid_type const saved =
                    serialization::detail::read_saved_gid(data, position);
                if (can_replace(saved, translate(all, known, console, saved)))
                {
                    continue;
                }

                naming::gid_type const key = key_of(saved);
                if (auto const it = known.find(key); it != known.end())
                {
                    result.emplace(key, *it->second);
                }
                else
                {
                    // Neither part of the checkpoint (of this storage) nor
                    // reported as external: a component of another storage
                    // that is restored together with this one.
                    result.emplace(key, external_reference{.id = key});
                }
            }
        }

        std::vector<external_reference> missing;
        missing.reserve(result.size());
        for (auto& [key, e] : result)
        {
            missing.push_back(HPX_MOVE(e));
        }
        return missing;
    }

    ///////////////////////////////////////////////////////////////////////////
    void component_storage::bind_restored(restored_ids const& translations)
    {
        // Everything is checked first, nothing changes if something is
        // missing.
        if (std::vector<external_reference> const missing =
                untranslated(translations);
            !missing.empty())
        {
            std::string ids;
            for (std::size_t i = 0; i != missing.size() && i != 10; ++i)
            {
                external_reference const& e = missing[i];
                ids += hpx::util::format(
                    "{}{} ({})", i == 0 ? "" : ", ", e.id, describe(e));
            }
            if (missing.size() > 10)
            {
                ids += ", ...";
            }

            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "component_storage::bind_restored",
                "{} id(s) the restored components refer to can't be "
                "translated: {}",
                missing.size(), ids);
        }

        std::vector<std::pair<naming::gid_type, pending_entry>> pending;
        std::map<naming::gid_type, external_reference const*> known;
        std::vector<external_reference> external;
        {
            std::lock_guard<mutex_type> l(mtx_);
            for (auto const& [gid, e] : pending_)
            {
                if (is_chosen(translations, gid, e.saved.id))
                {
                    pending.emplace_back(gid, e);
                }
            }
            external = restored_external_;
        }
        for (external_reference const& e : external)
        {
            known.emplace(key_of(e.id), &e);
        }

        // (the components to bind are chosen by the given translations only)
        restored_ids const all = with_named_localities(translations, external);

        error_code ec(throwmode::lightweight);
        hpx::id_type const console = agas::get_console_locality(ec);

        // The new data of each component. If something fails in the middle,
        // all credits taken so far are given back, also those of the
        // component that was being handled. The nodes of this map are moved
        // into data_ below, which doesn't allocate.
        std::map<naming::gid_type, entry> ready;
        std::vector<entry> dropped;
        std::vector<naming::gid_type> taken;
        std::exception_ptr error;
        try
        {
            // Room for all credits first: once taken, they must not get lost
            // because a vector couldn't grow.
            std::size_t positions = 0;
            for (auto const& [gid, p] : pending)
            {
                positions += p.saved.id_positions.size();
            }
            taken.reserve(positions);
            dropped.reserve(pending.size());

            for (auto& [gid, p] : pending)
            {
                // The saved bytes may be shared, also with a checkpoint.
                std::vector<char> data(p.saved.data.data(),
                    p.saved.data.data() + p.saved.data.size());

                entry e;
                e.credits.reserve(p.saved.id_positions.size());
                for (std::uint64_t const position : p.saved.id_positions)
                {
                    naming::gid_type const saved =
                        serialization::detail::read_saved_gid(data, position);
                    hpx::id_type const id =
                        translated(all, known, console, saved);

                    // A managed id was saved with credits: it owns credits
                    // of the new id then, which the data owns while the
                    // component is stored, like that of any stored component.
                    // (translated has checked that the id is managed then)
                    naming::gid_type replacement = id.get_gid();
                    if (naming::detail::has_credits(saved))
                    {
                        replacement = naming::detail::split_gid_if_needed(
                            launch::sync, id.get_gid());
                        taken.push_back(replacement);
                        e.credits.push_back(replacement);
                    }
                    else
                    {
                        naming::detail::strip_credits_from_gid(replacement);
                    }
                    serialization::detail::replace_saved_gid(
                        data, position, replacement);
                }

                e.data = component_data(HPX_MOVE(data));
                e.info = stored_info{.type = p.type,
                    .id_positions = HPX_MOVE(p.saved.id_positions)};
                e.host = HPX_MOVE(p.host);
                ready.emplace(gid, HPX_MOVE(e));
            }

            call_restore_hook();
        }
        catch (...)
        {
            error = std::current_exception();
        }

        if (error)
        {
            // giving back credits may suspend, which must not happen in the
            // catch block
            return_credits(taken);
            std::rethrow_exception(error);
        }

        // A component may have been deleted meanwhile, as nothing referred to
        // it anymore: its data is dropped. Nothing in here allocates (the room
        // for the dropped ones was made above), the credits can't get lost.
        {
            std::lock_guard<mutex_type> l(mtx_);
            while (!ready.empty())
            {
                auto node = ready.extract(ready.begin());
                if (pending_.erase(node.key()) == 0)
                {
                    dropped.push_back(HPX_MOVE(node.mapped()));
                    continue;
                }
                node.mapped().info.generation = ++last_generation_;
                data_.insert(HPX_MOVE(node));
            }
        }
        for (entry& e : dropped)
        {
            return_credits(e.credits);
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    void component_storage::abort_restored()
    {
        std::map<naming::gid_type, entry> data;
        std::vector<pending_entry> pending;
        std::vector<naming::gid_type> keys;
        {
            std::unique_lock<mutex_type> l(mtx_);
            if (allocating_)
            {
                l.unlock();
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "component_storage::abort_restored",
                    "can't abort while allocate_restored is running");
            }

            pending.reserve(pending_.size());
            keys.reserve(pending_.size() + data_.size());
            data.swap(data_);
            for (auto& [gid, p] : pending_)
            {
                keys.push_back(gid);
                pending.push_back(HPX_MOVE(p));
            }
            for (auto const& [gid, e] : data)
            {
                keys.push_back(gid);
            }
            pending_.clear();
        }

        for (auto& entry : data)
        {
            return_credits(entry.second.credits);
        }
        for (naming::gid_type const& key : keys)
        {
            error_code ec(throwmode::lightweight);
            agas::unbind(launch::sync, key, 1, ec);
        }
    }
}    // namespace hpx::components::server
