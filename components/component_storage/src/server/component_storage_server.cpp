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

#include <hpx/components/component_storage/server/component_storage.hpp>

#include <cstddef>
#include <exception>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace hpx::components::server {

    component_storage::~component_storage()
    {
        for (auto& [gid, e] : data_)
        {
            return_credits(e.credits);

            // The storage is going away already, don't release the reference
            // to it. This id is not shared with anybody else.
            e.host.make_unmanaged();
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

    naming::gid_type component_storage::store(std::vector<char> const& data,
        std::vector<naming::gid_type> const& credits, hpx::id_type id,
        naming::address const& current_lva)
    {
        naming::gid_type const gid(
            naming::detail::get_stripped_gid(id.get_gid()));

        // The stored component keeps this storage alive, like a component
        // keeps the locality it lives on. Taken before locking, as this may
        // ask AGAS for more credits.
        hpx::id_type host = this->get_id();
        {
            std::lock_guard<mutex_type> l(mtx_);
            data_[gid] = entry{data, credits, HPX_MOVE(host)};
        }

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

    naming::gid_type component_storage::migrate_to_here(
        std::vector<char> const& data, hpx::id_type id,
        naming::address const& current_lva)
    {
        return store(data, {}, HPX_MOVE(id), current_lva);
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
        // The entry's reference to this storage is released last, after the
        // data has been moved out. This may delete the storage, so nothing
        // may touch it afterwards.
        entry e = extract(id, "component_storage::migrate_from_here");
        return HPX_MOVE(e.data);
    }

    void component_storage::destroy_component(
        naming::gid_type const& gid, naming::address const&)
    {
        // It may have been re-created and deleted in the meantime.
        entry e;
        {
            std::lock_guard<mutex_type> l(mtx_);
            auto const it = data_.find(naming::detail::get_stripped_gid(gid));
            if (it == data_.end())
            {
                return;
            }
            e = HPX_MOVE(it->second);
            data_.erase(it);
        }
        return_credits(e.credits);

        // Releasing the entry's reference to this storage may delete it, this
        // must be the last thing touching it.
        e.host = hpx::id_type();
    }

    std::vector<char> component_storage::get_data(
        naming::gid_type const& id) const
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
        return it->second.data;
    }

    std::size_t component_storage::size() const
    {
        std::lock_guard<mutex_type> l(mtx_);
        return data_.size();
    }
}    // namespace hpx::components::server
