//  Copyright (c) 2015 Anton Bikineev
//  Copyright (c) 2014 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0.
//  See accompanying file LICENSE_1_0.txt or copy at
//  http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/serialization/detail/polymorphic_id_factory.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace hpx::serialization::detail {

    ///////////////////////////////////////////////////////////////////////////
    id_registry& id_registry::instance()
    {
        static id_registry inst;
        return inst;
    }

    polymorphic_id_factory::ctor_t polymorphic_id_factory::get_ctor_function(
        std::uint32_t const id, [[maybe_unused]] std::string const* name)
    {
        id_registry const& registry = id_registry::instance();

        // The constructor is copied while the lock is held: the cache may be
        // reallocated by a concurrent change of the registry (see the comment
        // of id_registry) as soon as it is released. An error is put together
        // under the lock and thrown after it is released: creating the
        // exception may suspend the thread (stack traces), which a build
        // verifying locks doesn't allow while the spinlock is held, and an
        // exception handler may look up the registry.
        ctor_t ctor = nullptr;
        std::string error;
        {
            std::lock_guard<id_registry::registry_mutex_type> l(registry.mtx);

            cache_t const& vec = registry.cache;
            if (id >= vec.size())    //-V104
            {
                error = "Unknown type descriptor " + std::to_string(id);
#if defined(HPX_DEBUG)
                if (name != nullptr)
                {
                    error += ", for typename " + *name + "\n";
                    error += collect_registered_typenames();
                }
#endif
            }
            else
            {
                ctor = vec[static_cast<std::size_t>(id)];
            }
        }

        if (!error.empty())
        {
            HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                "polymorphic_id_factory::create", error);
        }

        HPX_ASSERT(ctor != nullptr);    //-V108
        return ctor;
    }

    // expects the caller to hold the lock
    void id_registry::cache_id(std::uint32_t const id, ctor_t const ctor)
    {
        if (id >= cache.size())    //-V104
        {
            cache.resize(static_cast<std::size_t>(id) + 1, nullptr);
            cache[id] = ctor;    //-V108
        }
        else if (cache[id] == nullptr)    //-V108
        {
            cache[id] = ctor;    //-V108
        }
    }

    void id_registry::register_factory_function(
        std::string const& type_name, ctor_t ctor)
    {
        HPX_ASSERT(ctor != nullptr);

        std::lock_guard<registry_mutex_type> l(mtx);

        typename_to_ctor.emplace(type_name, ctor);

        // populate cache
        auto const it = typename_to_id.find(type_name);
        if (it != typename_to_id.end())
            cache_id(it->second, ctor);
    }

    void id_registry::register_typename(
        std::string const& type_name, std::uint32_t id)
    {
        bool inserted = false;
        {
            std::lock_guard<registry_mutex_type> l(mtx);
            inserted = register_typename_locked(type_name, id);
        }

        // thrown without the lock (see get_ctor_function)
        if (!inserted)
        {
            throw_duplicate_typename(type_name);
        }
    }

    void id_registry::throw_duplicate_typename(std::string const& type_name)
    {
        HPX_THROW_EXCEPTION(hpx::error::invalid_status,
            "polymorphic_id_factory::register_typename",
            "failed to insert {} into typename_to_id_t registry", type_name);
    }

    bool id_registry::register_typename_locked(
        std::string const& type_name, std::uint32_t id)
    {
        HPX_ASSERT(id != invalid_id);

        std::pair<typename_to_id_t::iterator, bool> const p =
            typename_to_id.emplace(type_name, id);

        if (!p.second)
        {
            return false;    // the caller throws, after releasing the lock
        }

        // populate cache
        auto const it = typename_to_ctor.find(type_name);
        if (it != typename_to_ctor.end())
            cache_id(id, it->second);

        max_id = (std::max) (id, max_id);
        return true;
    }

    void id_registry::assign_id(std::string const& type_name, std::uint32_t id)
    {
        bool inserted = false;
        {
            std::lock_guard<registry_mutex_type> l(mtx);
            inserted = assign_id_locked(type_name, id);
        }
        if (!inserted)
        {
            throw_duplicate_typename(type_name);
        }
    }

    bool id_registry::assign_id_locked(
        std::string const& type_name, std::uint32_t id)
    {
        if (!register_typename_locked(type_name, id))
        {
            return false;
        }
        assigned.push_back(type_name);
        return true;
    }

    void id_registry::reset_assigned_ids()
    {
        std::lock_guard<registry_mutex_type> l(mtx);

        for (std::string const& type_name : assigned)
            typename_to_id.erase(type_name);
        assigned.clear();

        // only the predefined ids are left
        max_id = 0;
        cache.clear();
        for (auto const& [type_name, id] : typename_to_id)
        {
            max_id = (std::max) (max_id, id);

            auto const it = typename_to_ctor.find(type_name);
            if (it != typename_to_ctor.end())
                cache_id(id, it->second);
        }
    }

    // This makes sure that the registries are consistent.
    void id_registry::fill_missing_typenames()
    {
        // the name that couldn't be inserted, if any: thrown after the lock
        // is released (see get_ctor_function)
        std::string failed;
        {
            std::lock_guard<registry_mutex_type> l(mtx);
            failed = fill_missing_typenames_locked();
        }
        if (!failed.empty())
        {
            throw_duplicate_typename(failed);
        }
    }

    std::string id_registry::fill_missing_typenames_locked()
    {
        // Register all type-names and assign missing ids
        for (std::string const& str : get_unassigned_typenames_locked())
        {
            if (!assign_id_locked(str, max_id + 1))
                return str;
        }

        // Go over all registered mappings from type-names to ids and
        // fill in missing id to constructor mappings.
        for (auto const& [fst, snd] : typename_to_id)
        {
            auto const it = typename_to_ctor.find(fst);
            if (it != typename_to_ctor.end())
                cache_id(snd, it->second);
        }

        // Go over all registered mappings from type-names to
        // constructors and fill in missing id to constructor mappings.
        for (auto const& [fst, snd] : typename_to_ctor)
        {
            typename_to_id_t::const_iterator it = typename_to_id.find(fst);
            HPX_ASSERT(it != typename_to_id.end());
            cache_id(it->second, snd);    //-V783
        }
        return {};
    }

    std::uint32_t id_registry::try_get_id(std::string const& type_name) const
    {
        std::lock_guard<registry_mutex_type> l(mtx);

        auto const it = typename_to_id.find(type_name);
        if (it == typename_to_id.end())
            return invalid_id;

        return it->second;
    }

    std::uint32_t id_registry::get_max_registered_id() const
    {
        std::lock_guard<registry_mutex_type> l(mtx);
        return max_id;
    }

    std::vector<std::string> id_registry::get_unassigned_typenames() const
    {
        std::lock_guard<registry_mutex_type> l(mtx);
        return get_unassigned_typenames_locked();
    }

    std::vector<std::string> id_registry::get_unassigned_typenames_locked()
        const
    {
        std::vector<std::string> result;

        // O(N log(M)) ?
        for (auto const& [fst, snd] : typename_to_ctor)
        {
            if (!typename_to_id.count(fst))
            {
                result.push_back(fst);
            }
        }

        return result;
    }

    ///////////////////////////////////////////////////////////////////////////
    polymorphic_id_factory& polymorphic_id_factory::instance()
    {
        hpx::util::static_<polymorphic_id_factory> factory;
        return factory.get();
    }

    std::uint32_t polymorphic_id_factory::get_id(std::string const& type_name)
    {
        std::uint32_t const id = id_registry::instance().try_get_id(type_name);

        if (id == id_registry::invalid_id)
        {
            HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                "polymorphic_id_factory::get_id", "Unknown typename: {}",
                type_name);
        }

        return id;
    }

    // expects the caller to hold the lock of the registry
    std::string polymorphic_id_factory::collect_registered_typenames()
    {
#if defined(HPX_DEBUG)
        std::string msg("known constructors:\n");

        for (auto const& [fst, snd] : id_registry::instance().typename_to_ctor)
        {
            msg += fst + "\n";
        }

        msg += "\nknown typenames:\n";
        for (auto const& [fst, snd] : id_registry::instance().typename_to_id)
        {
            msg += fst + " (";
            msg += std::to_string(snd) + ")\n";
        }

        return msg;
#else
        return std::string();
#endif
    }
}    // namespace hpx::serialization::detail
