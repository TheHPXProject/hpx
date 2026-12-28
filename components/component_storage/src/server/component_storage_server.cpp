//  Copyright (c) 2015-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/agas.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/synchronization.hpp>

#include <hpx/components/component_storage/server/component_storage.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace hpx::components {

    namespace {

        // see testing::set_store_hook
        struct store_hook
        {
            hpx::spinlock mtx;
            hpx::function<void(testing::store_stage)> hook;
        };

        store_hook& get_store_hook()
        {
            static store_hook hook;
            return hook;
        }

        void call_store_hook(testing::store_stage const stage)
        {
            hpx::function<void(testing::store_stage)> hook;
            {
                auto& h = get_store_hook();
                std::lock_guard<hpx::spinlock> l(h.mtx);
                hook = h.hook;
            }

            // called without holding the lock, the hook may wait
            if (hook)
            {
                hook(stage);
            }
        }
    }    // namespace

    void testing::set_store_hook(hpx::function<void(store_stage)> hook)
    {
        auto& h = get_store_hook();
        std::lock_guard<hpx::spinlock> l(h.mtx);
        h.hook = HPX_MOVE(hook);
    }
}    // namespace hpx::components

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
            std::uint64_t attempt;
            naming::address addr;
            bool bound;
        };
        std::vector<saved> entries;
        std::set<std::uint64_t> failed;
        std::set<std::uint64_t> abandoned;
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
            failed = failed_;
            abandoned = abandoned_;
            entries.reserve(data_.size());
            for (auto const& [gid, e] : data_)
            {
                entries.push_back({gid, e.data, e.credits, e.info, e.attempt,
                    e.addr, e.bound});
            }
        }

        // The credits are written as plain gids: they are handed over to the
        // new instance, nothing is split. See the destructor. The generations
        // stay as they are: a component may be re-created from this storage
        // while it migrates (see stored_info::generation). The same holds for
        // the attempts: confirm_store may ask the new instance.
        ar << last_generation << failed << abandoned
           << static_cast<std::uint64_t>(entries.size());
        for (saved const& e : entries)
        {
            ar << e.gid << e.data << e.credits << e.info << e.attempt << e.addr
               << e.bound;
        }
    }

    void component_storage::load_migrated(serialization::input_archive& ar)
    {
        std::uint64_t last_generation = 0;
        std::uint64_t size = 0;
        std::set<std::uint64_t> failed;
        std::set<std::uint64_t> abandoned;
        ar >> last_generation >> failed >> abandoned >> size;

        std::lock_guard<mutex_type> l(mtx_);
        last_generation_ = last_generation;
        failed_ = HPX_MOVE(failed);
        abandoned_ = HPX_MOVE(abandoned);

        // The credits read below are still owned by the instance this one is
        // migrated from, see on_migrated. Set first: reading may throw.
        owns_credits_ = false;
        for (std::uint64_t i = 0; i != size; ++i)
        {
            naming::gid_type gid;
            entry e;
            ar >> gid >> e.data >> e.credits >> e.info >> e.attempt >> e.addr >>
                e.bound;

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

    std::uint64_t component_storage::next_store_attempt() noexcept
    {
        constexpr int count_bits = 40;
        static std::atomic<std::uint64_t> count(0);

        // the locality is counted from one, so the result is never zero
        return ((static_cast<std::uint64_t>(agas::get_locality_id()) + 1)
                   << count_bits) |
            (++count & ((std::uint64_t(1) << count_bits) - 1));
    }

    naming::gid_type component_storage::store(component_data data,
        std::vector<naming::gid_type> credits,
        std::optional<std::vector<std::uint64_t>> id_positions,
        hpx::id_type const& id, naming::address const& current_lva,
        std::uint64_t const attempt)
    {
        // confirm_store waits until it is known whether this call succeeds
        if (attempt != 0)
        {
            std::unique_lock<mutex_type> l(mtx_);
            if (abandoned_.erase(attempt) != 0)
            {
                // The caller has given up and uses the object again. It has
                // got its credits back already.
                l.unlock();
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "component_storage::store",
                    "the caller doesn't store the id {} here anymore", id);
            }

            // Assume the worst first, so that nothing has to be allocated
            // when this call fails.
            failed_.insert(attempt);
            running_.insert(attempt);
        }
        auto const done = hpx::experimental::scope_exit([this, attempt]() {
            if (attempt != 0)
            {
                std::lock_guard<mutex_type> l(mtx_);
                running_.erase(attempt);
                store_done_.notify_all();
            }
        });

        call_store_hook(testing::store_stage::received);

        naming::gid_type const gid(
            naming::detail::get_stripped_gid(id.get_gid()));

        // The stored component keeps this storage alive, like a component
        // keeps the locality it lives on. The entry is complete before the
        // lock is taken, as getting the id may ask AGAS for more credits, and
        // before the map changes, so that a failure leaves an entry that is
        // already there as it was. The type is that of the address: it is the
        // actual one also if the caller only knew a base class.
        // The address the object is rebound to keeps the locality the object
        // was living on, this is where it is re-created by default.
        naming::address addr(current_lva);
        addr.address_ = nullptr;    // invalidate lva

        entry added{.data = HPX_MOVE(data),
            .credits = HPX_MOVE(credits),
            .info = {.type = current_lva.type_,
                .id_positions = HPX_MOVE(id_positions)},
            .host = this->get_id(),
            .attempt = attempt,
            .addr = addr};

        entry replaced;
        {
            std::lock_guard<mutex_type> l(mtx_);
            added.info.generation = ++last_generation_;
            entry& e = data_[gid];
            replaced = std::exchange(e, HPX_MOVE(added));
            failed_.erase(attempt);
        }

        // An entry for the same id is left over from a re-creation that
        // couldn't remove it. Its credits were renewed for that re-creation
        // and are not needed anymore.
        return_credits(replaced.credits);

        // Rebind the object to this storage.
        std::string reason = "AGAS refused the binding";
        bool bound = false;
        try
        {
            bound = agas::bind(launch::sync, gid, addr, this->gid_);
        }
        catch (hpx::exception const& e)
        {
            // AGAS may have bound the id although the answer was lost: keep
            // the data and pass the error on as it is. The caller asks what
            // became of it, see confirm_store.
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

        if (bound)
        {
            // Here a test can make it look as if the answer of AGAS was lost.
            call_store_hook(testing::store_stage::bound);

            if (attempt != 0)
            {
                std::lock_guard<mutex_type> l(mtx_);
                auto const it = data_.find(gid);
                if (it != data_.end() && it->second.attempt == attempt)
                {
                    it->second.bound = true;
                }
            }
            return naming::invalid_gid;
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

    bool component_storage::confirm_store(
        naming::gid_type const& id, std::uint64_t const attempt)
    {
        call_store_hook(testing::store_stage::confirming);

        naming::gid_type const gid(naming::detail::get_stripped_gid(id));
        naming::address addr;
        {
            std::unique_lock<mutex_type> l(mtx_);
            store_done_.wait(l, [&]() { return running_.count(attempt) == 0; });

            auto const it = data_.find(gid);
            if (it == data_.end() || it->second.attempt != attempt)
            {
                // The call has failed, or it has not arrived (yet). It is
                // refused if it arrives later.
                if (failed_.erase(attempt) == 0)
                {
                    abandoned_.insert(attempt);
                }
                return false;
            }
            if (it->second.bound)
            {
                // Don't bind the id again: if the locality migrating the
                // object is lost, the object may be re-created elsewhere at
                // any time, and its id is bound to the new address then.
                return true;
            }
            addr = it->second.addr;
        }

        // The answer of AGAS was lost, the id may be bound or not. AGAS
        // can't be asked where the id is bound: it holds back such requests
        // until the migration has ended. Binding the id once more changes
        // nothing if it is bound to this storage already.
        if (!agas::bind(launch::sync, gid, addr, this->gid_))
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "component_storage::confirm_store",
                "failed to rebind id {} to storage {}", id, gid_);
        }
        return true;
    }

    naming::gid_type component_storage::migrate_to_here(std::vector<char> data,
        hpx::id_type id, naming::address const& current_lva)
    {
        return store(component_data(HPX_MOVE(data)), {}, std::nullopt, id,
            current_lva, 0);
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
