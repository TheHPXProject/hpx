//  Copyright (c) 2016 Thomas Heller
//  Copyright (c) 2024-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/actions_base/detail/action_factory.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/errors.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace hpx::actions::detail {

    action_registry::action_registry()
      : max_id_(0)
    {
    }

    action_registry::~action_registry() = default;

    void action_registry::register_factory(
        std::string const& type_name, ctor_t ctor, ctor_t ctor_cont)
    {
        HPX_ASSERT(ctor != nullptr && ctor_cont != nullptr);

        std::lock_guard<hpx::util::spinlock> l(mtx_);

        typename_to_ctor_.emplace(
            std::string(type_name), std::make_pair(ctor, ctor_cont));

        // populate cache
        if (auto const it = typename_to_id_.find(type_name);
            it != typename_to_id_.end())
        {
            cache_id(it->second, ctor, ctor_cont);
        }
    }

    void action_registry::register_typename(
        std::string const& type_name, std::uint32_t id)
    {
        bool inserted = false;
        {
            std::lock_guard<hpx::util::spinlock> l(mtx_);
            inserted = register_typename_locked(type_name, id);
        }

        // thrown without the lock: creating the exception may suspend the
        // thread (stack traces), which a build verifying locks doesn't allow
        // while the spinlock is held, and an exception handler may look up
        // the registry
        if (!inserted)
        {
            throw_duplicate_typename(type_name);
        }
    }

    void action_registry::throw_duplicate_typename(std::string const& type_name)
    {
        HPX_THROW_EXCEPTION(hpx::error::invalid_status,
            "action_registry::register_typename",
            "failed to insert {} into typename to id registry.", type_name);
    }

    bool action_registry::register_typename_locked(
        std::string const& type_name, std::uint32_t id)
    {
        HPX_ASSERT(id != invalid_id);

        if (auto const [it, inserted] = typename_to_id_.emplace(type_name, id);
            !inserted && it->second != 0)
        {
            return false;    // the caller throws, after releasing the lock
        }

        // populate cache
        if (auto const it = typename_to_ctor_.find(type_name);
            it != typename_to_ctor_.end())
        {
            cache_id(id, it->second.first, it->second.second);
        }

        if (id > max_id_)
        {
            max_id_ = id;
        }
        return true;
    }

    void action_registry::assign_id(
        std::string const& type_name, std::uint32_t id)
    {
        bool inserted = false;
        {
            std::lock_guard<hpx::util::spinlock> l(mtx_);
            inserted = assign_id_locked(type_name, id);
        }
        if (!inserted)
        {
            throw_duplicate_typename(type_name);
        }
    }

    bool action_registry::assign_id_locked(
        std::string const& type_name, std::uint32_t id)
    {
        if (!register_typename_locked(type_name, id))
        {
            return false;
        }
        assigned_.push_back(type_name);
        return true;
    }

    void action_registry::reset_assigned_ids()
    {
        {
            std::lock_guard<hpx::util::spinlock> l(mtx_);

            for (std::string const& type_name : assigned_)
            {
                typename_to_id_.erase(type_name);
            }
            assigned_.clear();

            // only the predefined ids are left
            max_id_ = 0;
            cache_.clear();
            for (auto const& [type_name, id] : typename_to_id_)
            {
                max_id_ = (std::max) (max_id_, id);
                if (auto const it = typename_to_ctor_.find(type_name);
                    it != typename_to_ctor_.end())
                {
                    cache_id(id, it->second.first, it->second.second);
                }
            }
        }

        // invalidate the ids stored by get_action_id()
        action_id_generation.fetch_add(1, std::memory_order_release);
    }

    // This makes sure that the registries are consistent.
    void action_registry::fill_missing_typenames()
    {
        // the name that couldn't be inserted, if any: thrown after the lock
        // is released (see register_typename)
        std::string failed;
        {
            std::lock_guard<hpx::util::spinlock> l(mtx_);
            failed = fill_missing_typenames_locked();
        }
        if (!failed.empty())
        {
            throw_duplicate_typename(failed);
        }
    }

    std::string action_registry::fill_missing_typenames_locked()
    {
        // Register all type-names and assign missing ids
        for (std::string const& str : get_unassigned_typenames_locked())
        {
            if (!assign_id_locked(str, max_id_ + 1))
            {
                return str;
            }
        }

        // Go over all registered mappings from type-names to ids and
        // fill in missing id to constructor mappings.
        for (auto const& d : typename_to_id_)
        {
            if (auto const it = typename_to_ctor_.find(d.first);
                it != typename_to_ctor_.end())
            {
                cache_id(d.second, it->second.first, it->second.second);
            }
        }

        // Go over all registered mappings from type-names to ctors and
        // fill in missing id to constructor mappings.
        for (auto const& d : typename_to_ctor_)
        {
            auto const it = typename_to_id_.find(d.first);
            HPX_ASSERT(it != typename_to_id_.end());
            cache_id(it->second, d.second.first, d.second.second);
        }
        return {};
    }

    std::uint32_t action_registry::try_get_id(
        std::string const& type_name) const
    {
        std::lock_guard<hpx::util::spinlock> l(mtx_);
        return try_get_id_locked(type_name);
    }

    std::uint32_t action_registry::try_get_id_locked(
        std::string const& type_name) const
    {
        auto const it = typename_to_id_.find(type_name);
        if (it == typename_to_id_.end())
        {
            return invalid_id;
        }
        return it->second;
    }

    std::vector<std::string> action_registry::get_unassigned_typenames() const
    {
        std::lock_guard<hpx::util::spinlock> l(mtx_);
        return get_unassigned_typenames_locked();
    }

    std::vector<std::string> action_registry::get_unassigned_typenames_locked()
        const
    {
        std::vector<std::string> result;

        for (auto const& [k, _] : typename_to_ctor_)
        {
            if (!typename_to_id_.count(k))
            {
                result.push_back(k);
            }
        }

        return result;
    }

    std::uint32_t action_registry::get_max_registered_id() const
    {
        std::lock_guard<hpx::util::spinlock> l(mtx_);
        return max_id_;
    }

    std::uint32_t action_registry::get_id(std::string const& type_name)
    {
        action_registry const& this_ = instance();

        // the message is put together under the lock, the exception is
        // thrown after it is released (see register_typename)
        std::uint32_t id = invalid_id;
        std::string known;
        {
            std::lock_guard<hpx::util::spinlock> l(this_.mtx_);
            id = this_.try_get_id_locked(type_name);
            if (id == invalid_id)
            {
                known = this_.collect_registered_typenames();
            }
        }

        if (id == invalid_id)
        {
            HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                "action_registry::get_id", "Unknown typename: {}\n{}",
                type_name, known);
        }
        return id;
    }

    base_action* action_registry::create(std::uint32_t id,
        bool with_continuation, [[maybe_unused]] std::string const* name)
    {
        action_registry const& this_ = instance();

        // The constructors are copied while the lock is held: the cache may
        // be reallocated by a concurrent change of the registry (see the
        // comment of the class) as soon as it is released. They are called
        // without the lock, they don't need it. An error is put together
        // under the lock and thrown after it is released (see
        // register_typename).
        std::pair<ctor_t, ctor_t> ctors(nullptr, nullptr);
        std::string error;
        {
            std::lock_guard<hpx::util::spinlock> l(this_.mtx_);

            if (id >= this_.cache_.size())
            {
                std::string msg("Unknown type descriptor (unknown id)" +
                    std::to_string(id));
#if defined(HPX_DEBUG)
                if (name != nullptr)
                {
                    msg += ", for typename " + *name;
                }
                msg += this_.collect_registered_typenames();
#endif
                error = HPX_MOVE(msg);
            }
            else if (ctors = this_.cache_[static_cast<std::size_t>(id)];
                ctors.first == nullptr || ctors.second == nullptr)    // -V108
            {
                std::string msg(
                    "Unknown type descriptor (undefined constructors)" +
                    std::to_string(id));
#if defined(HPX_DEBUG)
                if (name != nullptr)
                {
                    msg += ", for typename " + *name;
                }
                msg += this_.collect_registered_typenames();
#endif
                error = HPX_MOVE(msg);
            }
        }

        if (!error.empty())
        {
            HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                "action_registry::create", error);
        }
        return !with_continuation ? ctors.first() : ctors.second();
    }

    action_registry& action_registry::instance()
    {
        static action_registry this_;
        return this_;
    }

    void action_registry::cache_id(std::uint32_t id,
        action_registry::ctor_t ctor, action_registry::ctor_t ctor_cont)
    {
        std::size_t const id_ = static_cast<std::size_t>(id);
        if (id_ >= cache_.size())
        {
            cache_.resize(id_ + 1, std::pair<ctor_t, ctor_t>(nullptr, nullptr));
            cache_[id_] = std::make_pair(ctor, ctor_cont);
            return;
        }

        if (cache_[id_].first == nullptr || cache_[id_].second == nullptr)
        {
            cache_[id_] = std::make_pair(ctor, ctor_cont);
        }
    }

    // expects the caller to hold the lock (at least shared)
    std::string action_registry::collect_registered_typenames() const
    {
#if defined(HPX_DEBUG)
        // clang-format off
        std::string msg("\n" "known constructors:\n");

        for (auto const& [desc, _] : typename_to_ctor_)
        {
            msg += desc + "\n";
        }

        msg += "\n" "known typenames:\n";
        for (auto const& [desc, id] : typename_to_id_)
        {
            msg += desc + " (";
            msg += std::to_string(id) + ")\n";
        }
        // clang-format on

        return msg;
#else
        return {};
#endif
    }

    ///////////////////////////////////////////////////////////////////////////
    // starts at one: get_action_id() has nothing stored for generation zero
    std::atomic<std::uint32_t> action_id_generation(1);

    std::uint32_t get_action_id_from_name(char const* action_name)
    {
        using hpx::actions::detail::action_registry;
        return action_registry::get_id(action_name);
    }
}    // namespace hpx::actions::detail

#endif
