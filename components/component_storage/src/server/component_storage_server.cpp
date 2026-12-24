//  Copyright (c) 2015-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/agas.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>

#include <hpx/components/component_storage/server/component_storage.hpp>

#include <cstddef>
#include <cstdint>
#include <exception>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace hpx::components::server {

    component_storage::~component_storage()
    {
        // After a migration to another locality, the new instance owns the
        // credits of the data, and the references to the storage are released
        // as usual: the storage lives on. The same holds if a migration fails:
        // a new instance that is discarded is marked as migrated as well (see
        // server::detail::discard_uncommitted_migration in runtime_components).
        // One that hasn't got to on_migrated doesn't own the credits yet, the
        // old instance goes on with them.
        if (this->was_migrated() || !owns_credits_)
        {
            return;
        }

        for (auto& [gid, e] : data_)
        {
            return_credits(e.credits);

            // The storage is going away already, don't release the reference
            // to it. This id is not shared with anybody else.
            e.host.make_unmanaged();
        }

        // Restored components that bind_restored hasn't handled. They own
        // no credits yet.
        for (auto& [gid, p] : pending_)
        {
            p.host.make_unmanaged();
        }
    }

    void component_storage::on_migrated()
    {
        // The references to the old instance were left behind with it, or
        // were moved here if it was on the same locality.
        hpx::id_type const host = this->get_id();

        std::lock_guard<mutex_type> l(mtx_);

        // From now on, the credits are given back by this instance, unless the
        // migration fails: then it is marked as migrated before it is
        // destroyed, see the destructor.
        owns_credits_ = true;
        for (auto& [gid, e] : data_)
        {
            e.host = host;
        }
        for (auto& [gid, p] : pending_)
        {
            p.host = host;
        }
    }

    void component_storage::save_migrated(
        serialization::output_archive& ar) const
    {
        // The bytes are shared, this doesn't copy them. Nothing can change
        // while a migration serializes this storage, as its actions are held
        // back, but AGAS may still delete a component (see destroy_component).
        struct saved
        {
            naming::gid_type gid;
            component_data data;
            std::vector<naming::gid_type> credits;
            stored_info info;
        };
        std::vector<saved> entries;
        std::uint64_t last_generation = 0;
        {
            std::unique_lock<mutex_type> l(mtx_);
            if (holds_unbound_restored())
            {
                l.unlock();
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "component_storage::save_migrated",
                    "a component_storage can't be migrated while it holds "
                    "restored components that aren't bound yet (see "
                    "bind_restored)");
            }

            last_generation = last_generation_;
            entries.reserve(data_.size());
            for (auto const& [gid, e] : data_)
            {
                entries.push_back({gid, e.data, e.credits, e.info});
            }
        }

        // The credits are written as plain gids: they are handed over to the
        // new instance, nothing is split. See the destructor. The generations
        // stay as they are: a component may be re-created from this storage
        // while it migrates (see stored_info::generation).
        ar << last_generation << static_cast<std::uint64_t>(entries.size());
        for (saved const& e : entries)
        {
            ar << e.gid << e.data << e.credits << e.info;
        }
    }

    void component_storage::load_migrated(serialization::input_archive& ar)
    {
        std::uint64_t last_generation = 0;
        std::uint64_t size = 0;
        ar >> last_generation >> size;

        std::lock_guard<mutex_type> l(mtx_);
        last_generation_ = last_generation;

        // The credits read below are still owned by the instance this one is
        // migrated from, see on_migrated. Set first: reading may throw.
        owns_credits_ = false;
        for (std::uint64_t i = 0; i != size; ++i)
        {
            naming::gid_type gid;
            entry e;
            ar >> gid >> e.data >> e.credits >> e.info;

            // the host is set once this instance has its id, see on_migrated
            data_.emplace(gid, HPX_MOVE(e));
        }
    }

    void component_storage::return_credits(
        std::vector<naming::gid_type> const& credits) noexcept
    {
        for (naming::gid_type const& gid : credits)
        {
            try
            {
                naming::decrement_refcnt(gid);
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
            catch (...)
            {
                // the credit is lost, the object stays alive
            }
        }
    }

    naming::gid_type component_storage::store(component_data data,
        std::vector<naming::gid_type> credits,
        std::optional<std::vector<std::uint64_t>> id_positions,
        hpx::id_type const& id, naming::address const& current_lva)
    {
        naming::gid_type const gid(
            naming::detail::get_stripped_gid(id.get_gid()));

        // The stored component keeps this storage alive, like a component
        // keeps the locality it lives on. The entry is complete before the
        // lock is taken, as getting the id may ask AGAS for more credits, and
        // before the map changes, so that a failure leaves an entry that is
        // already there as it was. The type is that of the address: it is the
        // actual one also if the caller only knew a base class.
        entry added{.data = HPX_MOVE(data),
            .credits = HPX_MOVE(credits),
            .info = {.type = current_lva.type_,
                .id_positions = HPX_MOVE(id_positions)},
            .host = this->get_id()};
        entry replaced;
        {
            std::lock_guard<mutex_type> l(mtx_);
            added.info.generation = ++last_generation_;
            entry& e = data_[gid];
            replaced = std::exchange(e, HPX_MOVE(added));
        }

        // An entry for the same id is left over from a re-creation that
        // couldn't remove it. Its credits were renewed for that re-creation
        // and are not needed anymore.
        return_credits(replaced.credits);

        // Rebind the object to this storage. The address keeps the locality the
        // object was living on, this is where it is re-created by default.
        naming::address addr(current_lva);
        addr.address_ = nullptr;    // invalidate lva

        std::string reason = "AGAS refused the binding";
        try
        {
            if (agas::bind(launch::sync, gid, addr, this->gid_))
            {
                return naming::invalid_gid;
            }
        }
        catch (hpx::exception const& e)
        {
            // AGAS may have bound the id although the answer was lost: keep
            // the data and pass the error on as it is. The caller keeps the
            // credits then, see component_storage_policy.
            if (e.get_error() == hpx::error::network_error ||
                parcelset::is_locality_lost_error(e))
            {
                throw;
            }
            reason = e.what();
        }
        catch (std::exception const& e)
        {
            reason = e.what();
        }

        // The storage refuses the data, whether AGAS refused the binding or
        // failed: the caller gives back its credits when it sees this error
        // (see component_storage_policy). The entry, and with it the reference
        // to this storage, is released after the exception has been created.
        // The caller holds another one.
        entry const e = extract(gid, "component_storage::store");

        HPX_THROW_EXCEPTION(hpx::error::duplicate_component_address,
            "component_storage::store",
            "failed to rebind id {} to storage {}: {}", id, gid_, reason);
    }

    naming::gid_type component_storage::migrate_to_here(std::vector<char> data,
        hpx::id_type id, naming::address const& current_lva)
    {
        return store(
            component_data(HPX_MOVE(data)), {}, std::nullopt, id, current_lva);
    }

    // Any reference held by the returned entry is released by the caller, i.e.
    // without holding the lock.
    component_storage::entry component_storage::extract(
        naming::gid_type const& id, char const* function)
    {
        std::unique_lock<mutex_type> l(mtx_);

        auto const it = data_.find(naming::detail::get_stripped_gid(id));
        if (it == data_.end())
        {
            l.unlock();
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter, function,
                "no component with the id {} is stored here", id);
        }

        entry e = HPX_MOVE(it->second);
        data_.erase(it);
        return e;
    }

    std::vector<char> component_storage::migrate_from_here(
        naming::gid_type const& id)
    {
        while (true)
        {
            // Copy the bytes before anything is removed: if this fails, the
            // data is still stored here. This can't be done while holding the
            // lock, and the bytes can't be moved out, as somebody else may
            // share them.
            stored_data const stored = get_data(id);
            std::vector<char> result(
                stored.data.data(), stored.data.data() + stored.data.size());

            // This may delete the storage, so nothing may touch it afterwards.
            if (remove_data(id, stored.generation))
            {
                return result;
            }

            // The component was stored here again meanwhile, or its data was
            // removed (get_data throws then).
        }
    }

    bool component_storage::remove_data(
        naming::gid_type const& id, std::uint64_t const generation)
    {
        entry e;
        {
            std::lock_guard<mutex_type> l(mtx_);

            // The re-created component may have been stored here again
            // before the re-creation got here to remove its data (it is in
            // use as soon as AGAS has rebound its id): that later entry
            // replaced the one the component was re-created from, and must
            // stay. Checked under the same lock as the removal, so that no
            // store can come in between.
            auto const it = data_.find(naming::detail::get_stripped_gid(id));
            if (it == data_.end() || it->second.info.generation != generation)
            {
                return false;
            }

            e = HPX_MOVE(it->second);
            data_.erase(it);
        }

        // The entry's reference to this storage is released last, when leaving
        // this function. This may delete the storage, so nothing may touch it
        // afterwards.
        return_credits(e.credits);
        return true;
    }

    void component_storage::destroy_component(
        naming::gid_type const& gid, naming::address const&)
    {
        // It may have been re-created and deleted in the meantime. A restored
        // component may be deleted before bind_restored has handled it (see
        // allocate_restored), it owns no credits then.
        entry e;
        {
            std::lock_guard<mutex_type> l(mtx_);
            naming::gid_type const key = naming::detail::get_stripped_gid(gid);
            if (auto const it = data_.find(key); it != data_.end())
            {
                e = HPX_MOVE(it->second);
                data_.erase(it);
            }
            else if (auto const pit = pending_.find(key); pit != pending_.end())
            {
                e.host = HPX_MOVE(pit->second.host);
                pending_.erase(pit);
            }
            else
            {
                return;
            }
        }
        return_credits(e.credits);

        // The component is gone: remove its binding in AGAS, as the destructor
        // of a component does (see base_component). It was bound to this
        // storage when it was stored.
        error_code ec(throwmode::lightweight);
        agas::unbind(
            launch::sync, naming::detail::get_stripped_gid(gid), 1, ec);

        // Releasing the entry's reference to this storage may delete it, this
        // must be the last thing touching it.
        e.host = hpx::id_type();
    }

    renewed_credits component_storage::renew_credits(
        naming::gid_type const& id) const
    {
        renewed_credits credits;
        {
            std::lock_guard<mutex_type> l(mtx_);
            auto const it = data_.find(naming::detail::get_stripped_gid(id));
            if (it == data_.end())
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "component_storage::renew_credits",
                    "no component with the id {} is stored here", id);
            }
            credits.gids = it->second.credits;
        }

        // The stored gids keep their credits: this only adds as many as each
        // of them has to the count of AGAS, for the copy to give back.
        for (naming::gid_type const& gid : credits.gids)
        {
            agas::incref(launch::sync, naming::detail::get_stripped_gid(gid),
                naming::detail::get_credit_from_gid(gid));
        }
        return credits;
    }

    stored_data component_storage::get_data(naming::gid_type const& id) const
    {
        std::unique_lock<mutex_type> l(mtx_);

        auto const it = data_.find(naming::detail::get_stripped_gid(id));
        if (it == data_.end())
        {
            l.unlock();
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "component_storage::get_data",
                "no component with the id {} is stored here", id);
        }
        return stored_data{
            it->second.data, it->second.info.generation, it->second.info.type};
    }

    stored_info component_storage::get_info(naming::gid_type const& id) const
    {
        std::unique_lock<mutex_type> l(mtx_);

        auto const it = data_.find(naming::detail::get_stripped_gid(id));
        if (it == data_.end())
        {
            l.unlock();
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "component_storage::get_info",
                "no component with the id {} is stored here", id);
        }
        return it->second.info;
    }

    std::size_t component_storage::size() const
    {
        std::lock_guard<mutex_type> l(mtx_);
        return data_.size();
    }
}    // namespace hpx::components::server
