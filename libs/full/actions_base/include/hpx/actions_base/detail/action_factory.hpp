//  Copyright (c)      2016 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/actions_base/actions_base_fwd.hpp>
#include <hpx/actions_base/actions_base_support.hpp>
#include <hpx/actions_base/macros.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/preprocessor.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#endif

namespace hpx::actions::detail {

    // Maps the names of the actions to their ids and the ids to the functions
    // that create them.
    //
    // The registry is read while parcels are received (create) and sent
    // (get_id), on the threads of the parcelports. It is written mostly
    // before that, but not only: a locality that connects to a running
    // application learns the ids of most of its actions only by the
    // notification that completes its registration (notify_worker), and the
    // other localities may send it parcels before (the ones with preassigned
    // ids, e.g. the lookups of the AGAS services) which are received by other
    // threads of its parcelport meanwhile. The AGAS root assigns the ids of
    // a registering locality while it receives the parcels of all others,
    // and the ids are reset when a runtime ends. The registry is therefore
    // guarded by a lock, an hpx::util::spinlock, as other tables of HPX that
    // are used by parcelport threads (e.g. hpx::concurrent::concurrent_vector):
    // it works on threads that are no HPX threads and before the runtime
    // exists (static initialization), and readers and writers are served
    // alike, a writer can't be starved by a stream of readers. The lock is
    // held only to look up or change the tables (create copies the
    // constructors and calls them after releasing it), never across a
    // suspension.
    HPX_CXX_EXPORT struct action_registry
    {
        action_registry(action_registry const&) = delete;
        action_registry(action_registry&&) = delete;
        action_registry& operator=(action_registry const&) = delete;
        action_registry& operator=(action_registry&&) = delete;

        using ctor_t = base_action* (*) ();
        using typename_to_ctor_t =
            std::unordered_map<std::string, std::pair<ctor_t, ctor_t>>;
        using typename_to_id_t = std::unordered_map<std::string, std::uint32_t>;
        using cache_t = std::vector<std::pair<ctor_t, ctor_t>>;

        static constexpr std::uint32_t invalid_id = ~0;

        HPX_EXPORT action_registry();
        HPX_EXPORT ~action_registry();

        HPX_EXPORT void register_factory(
            std::string const& type_name, ctor_t ctor, ctor_t ctor_cont);
        HPX_EXPORT void register_typename(
            std::string const& type_name, std::uint32_t id);

        // Registers an id that is valid for the current runtime only.
        HPX_EXPORT void assign_id(
            std::string const& type_name, std::uint32_t id);
        // Forgets all ids registered by assign_id, the next runtime has to
        // agree on new ones with its other localities.
        HPX_EXPORT void reset_assigned_ids();

        HPX_EXPORT void fill_missing_typenames();
        HPX_EXPORT std::uint32_t try_get_id(std::string const& type_name) const;
        HPX_EXPORT std::vector<std::string> get_unassigned_typenames() const;
        HPX_EXPORT std::uint32_t get_max_registered_id() const;

        HPX_EXPORT static std::uint32_t get_id(std::string const& type_name);
        HPX_EXPORT static base_action* create(
            std::uint32_t id, bool, std::string const* name = nullptr);

        HPX_EXPORT static action_registry& instance();

    private:
        // These expect the caller to hold the lock. They don't throw: the
        // ones that can fail return false (a name already registered with
        // another id) or the name that failed, and the caller throws after
        // releasing the lock (see throw_duplicate_typename).
        [[nodiscard]] bool register_typename_locked(
            std::string const& type_name, std::uint32_t id);
        [[nodiscard]] bool assign_id_locked(
            std::string const& type_name, std::uint32_t id);
        [[nodiscard]] std::string fill_missing_typenames_locked();
        std::uint32_t try_get_id_locked(std::string const& type_name) const;
        std::vector<std::string> get_unassigned_typenames_locked() const;
        void cache_id(std::uint32_t id, ctor_t ctor, ctor_t ctor_cont);
        std::string collect_registered_typenames() const;

        [[noreturn]] static void throw_duplicate_typename(
            std::string const& type_name);

        mutable hpx::util::spinlock mtx_;
        std::uint32_t max_id_;
        typename_to_ctor_t typename_to_ctor_;
        typename_to_id_t typename_to_id_;
        std::vector<std::string> assigned_;
        cache_t cache_;
    };

    HPX_CXX_EXPORT template <std::uint32_t Id>
    HPX_ALWAYS_EXPORT std::string get_action_name_id();

    HPX_CXX_EXPORT template <std::uint32_t Id>
    struct add_constant_entry
    {
        add_constant_entry(add_constant_entry const&) = delete;
        add_constant_entry(add_constant_entry&&) = delete;
        add_constant_entry& operator=(add_constant_entry const&) = delete;
        add_constant_entry& operator=(add_constant_entry&&) = delete;

        add_constant_entry();
        ~add_constant_entry() = default;

        static add_constant_entry instance;
    };

    template <std::uint32_t Id>
    add_constant_entry<Id> add_constant_entry<Id>::instance;

    template <std::uint32_t Id>
    add_constant_entry<Id>::add_constant_entry()
    {
        action_registry::instance().register_typename(
            get_action_name_id<Id>(), Id);
    }
}    // namespace hpx::actions::detail

#endif
