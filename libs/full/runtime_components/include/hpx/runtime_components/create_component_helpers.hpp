//  Copyright (c) 2020-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/async_colocated.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <type_traits>
#include <utility>
#include <vector>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::components {

    namespace server {

        template <typename Component, typename... Ts>
        struct create_component_action;

        template <bool WithCount, typename Component, typename... Ts>
        struct bulk_create_component_action;

        template <typename Component, typename... Ts>
        struct create_named_component_action;

        template <typename Component, typename... Ts>
        struct create_named_component_at_home_action;

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
        template <typename Component>
        struct confirm_named_component_action;
#endif
    }    // namespace server

    ///////////////////////////////////////////////////////////////////////////
    /// Asynchronously create a new instance of a component
    HPX_CXX_EXPORT template <typename Component, typename... Ts>
    future<hpx::id_type> create_async(hpx::id_type const& id, Ts&&... vs)
    {
        if (!naming::is_locality(id))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "stubs::runtime_support::create_component_async",
                "The id passed as the first argument is not representing "
                "a locality");
        }

        using action_type =
            server::create_component_action<Component, std::decay_t<Ts>...>;

        return hpx::async<action_type>(id, HPX_FORWARD(Ts, vs)...);
    }

    ///////////////////////////////////////////////////////////////////////////
    /// Asynchronously create a new instance of a migratable component on the
    /// locality \a target, with this locality as its home.
    ///
    /// The id of the new instance comes from this locality's id range, so its
    /// AGAS entry is kept here, not on \a target. This is the same split a
    /// migrated object has: the home owns the id and decides where it is
    /// bound, while the instance lives elsewhere. Losing \a target therefore
    /// does not lose the id, and the instance can later be migrated without
    /// involving \a target's AGAS.
    ///
    /// The sequence is:
    ///  1. allocate the id here, marked migratable and not cached, like
    ///     migration_support::get_base_gid does for a locally created
    ///     instance,
    ///  2. create the instance on \a target under that id, without binding it
    ///     there (create_named_component_action),
    ///  3. bind the id here to the address the target returned.
    ///
    /// With HPX_WITH_FORCE_DISCONNECT and networking, the target deletes the
    /// object if it takes this locality for lost before the id is bound, so
    /// the binding is confirmed to the target afterwards.
    ///
    /// Only migratable components can be created this way: they are always
    /// plain (non-managed) components, whose id is assigned on creation
    /// (component_base::get_base_gid_dynamic). Managed components take their
    /// id from their heap and can't be given one.
    HPX_CXX_EXPORT template <typename Component, typename... Ts>
    future<hpx::id_type> create_named_async(
        hpx::id_type const& target, Ts&&... vs)
    {
        static_assert(traits::component_supports_migration<Component>::call(),
            "create_named_async requires a component that supports migration");

        if (!naming::is_locality(target))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "components::create_named_async",
                "The id passed as the first argument is not representing "
                "a locality");
        }

        // A new id from this locality's range carries the initial credits
        // (see primary_namespace::allocate). They stay here and end up in the
        // returned id_type, which then owns the lifetime of the instance.
        naming::gid_type id = hpx::detail::get_next_id();

        // The same marks migration_support::get_base_gid puts on the id of a
        // locally created instance: resolve it through AGAS every time, as
        // the object may move.
        naming::detail::set_dont_store_in_cache(id);
        naming::detail::set_is_migratable(id);

        // The target gets the id without credits: it must not own a reference
        // to the instance it hosts, or the instance would never be released.
        naming::gid_type target_id = id;
        naming::detail::strip_credits_from_gid(target_id);

        using action_type = server::create_named_component_action<Component,
            std::decay_t<Ts>...>;

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
        // Confirming the binding to the target waits for its reply: don't
        // block the thread delivering the result.
        auto const policy = hpx::launch::async;
#else
        // The id is bound in this locality's primary namespace, a local call,
        // so the continuation can run on the thread delivering the result.
        auto const policy = hpx::launch::sync;
#endif
        return hpx::async<action_type>(
            target, target_id, HPX_FORWARD(Ts, vs)...)
            .then(policy,
                [id, target, target_id](
                    future<naming::address>&& f) mutable -> hpx::id_type {
                    // If the creation failed, the id was never bound anywhere
                    // and nothing has to be undone: the exception propagates
                    // and the id is simply not used again.
                    naming::address const addr = f.get();

                    // Don't leave an instance behind that nobody can reach
                    // if binding its id fails: delete it on its host. A
                    // failure to delete it (e.g. the target is gone already)
                    // is not reported, the failure to bind is.
                    auto const discard = [&]() noexcept {
                        hpx::detail::try_catch_exception_ptr(
                            [&]() {
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
                                // The target may have deleted the object
                                // already: it deletes it only if it is still
                                // pending. If the answer to the confirmation
                                // was lost, the object stays alive. That is
                                // better than deleting it twice.
                                if (naming::get_locality_id_from_gid(
                                        addr.locality_) !=
                                    agas::get_locality_id())
                                {
                                    hpx::async<
                                        server::confirm_named_component_action<
                                            Component>>(
                                        target, target_id, false)
                                        .get();
                                    return;
                                }
#endif
                                agas::destroy_component(id, addr);
                            },
                            [](std::exception_ptr const&) {});
                    };

                    // The object's host is the target, not this locality:
                    // AGAS deletes the object there once its last
                    // reference is gone. bind_gid_local would record the
                    // locality named by the id (this one) as the host.
                    // Binding may throw as well as fail (e.g. if the
                    // binding table can't grow), both have to delete the
                    // instance.
                    bool bound = false;
                    hpx::detail::try_catch_exception_ptr(
                        [&]() {
                            bound = agas::bind(launch::sync,
                                naming::detail::get_stripped_gid(id), addr,
                                addr.locality_);
                        },
                        [&](std::exception_ptr const& e) {
                            discard();
                            std::rethrow_exception(e);
                        });

                    if (!bound)
                    {
                        discard();
                        HPX_THROW_EXCEPTION(
                            hpx::error::duplicate_component_address,
                            "components::create_named_async",
                            "failed to bind id: {} to locality: {}", id,
                            agas::get_locality_id());
                    }

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
                    // The target keeps the object pending until it knows the
                    // id is bound (it deletes the object if it takes this
                    // locality for lost before). If the target deleted it
                    // already, the binding has to go again. If the
                    // confirmation fails, the object may still be pending:
                    // delete it.
                    if (naming::get_locality_id_from_gid(addr.locality_) !=
                        agas::get_locality_id())
                    {
                        using confirm_action =
                            server::confirm_named_component_action<Component>;

                        auto const unbind = [&]() noexcept {
                            hpx::detail::try_catch_exception_ptr(
                                [&]() {
                                    agas::unbind(launch::sync,
                                        naming::detail::get_stripped_gid(id));
                                },
                                [](std::exception_ptr const&) {});
                        };

                        bool confirmed = false;
                        hpx::detail::try_catch_exception_ptr(
                            [&]() {
                                confirmed = hpx::async<confirm_action>(
                                    target, target_id, true)
                                                .get();
                            },
                            [&](std::exception_ptr const& e) {
                                discard();
                                unbind();
                                std::rethrow_exception(e);
                            });

                        if (!confirmed)
                        {
                            unbind();
                            HPX_THROW_EXCEPTION(
                                hpx::error::locality_was_disconnected,
                                "components::create_named_async",
                                "the target deleted the object, it took this "
                                "locality for lost before the id was bound");
                        }
                    }
#else
                    HPX_UNUSED(target);
                    HPX_UNUSED(target_id);
#endif

                    // Like get_base_gid_dynamic: the credits handed out have
                    // to be treated as split off, so that returning them goes
                    // through AGAS and releases the instance there.
                    naming::detail::set_credit_split_mask_for_gid(id);

                    // The id is bound now: if the managed id can't be created
                    // (it allocates), its credits are given back instead,
                    // which unbinds the id and deletes the instance, as
                    // releasing its last reference would. A failure to give
                    // them back is not reported, the original error is.
                    try
                    {
                        return hpx::id_type(
                            id, hpx::id_type::management_type::managed);
                    }
                    catch (...)
                    {
                        hpx::detail::try_catch_exception_ptr(
                            [&]() {
                                agas::decref(
                                    naming::detail::get_stripped_gid(id),
                                    naming::detail::get_credit_from_gid(id));
                            },
                            [](std::exception_ptr const&) {});
                        throw;
                    }
                });
    }

    HPX_CXX_EXPORT template <typename Component, typename... Ts>
    hpx::id_type create_named(hpx::id_type const& target, Ts&&... vs)
    {
        return create_named_async<Component>(target, HPX_FORWARD(Ts, vs)...)
            .get();
    }

    /// Asynchronously create a new instance of a migratable component on the
    /// locality \a target, with the locality \a home as its home.
    ///
    /// Same as create_named_async, but the id is allocated and bound on
    /// \a home instead of on the calling locality. An invalid \a home, or
    /// one that is the calling locality, makes this the same as
    /// create_named_async. Otherwise \a home runs create_named_async for the
    /// caller and sends the new id back.
    HPX_CXX_EXPORT template <typename Component, typename... Ts>
    future<hpx::id_type> create_named_at_home_async(
        hpx::id_type const& home, hpx::id_type const& target, Ts&&... vs)
    {
        // (checked first: the id of an object on the calling locality would
        // otherwise pass for the calling locality below)
        if (home && !naming::is_locality(home))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "components::create_named_at_home_async",
                "The id passed as the home is not representing a locality");
        }

        if (!home ||
            naming::get_locality_id_from_id(home) == agas::get_locality_id())
        {
            return create_named_async<Component>(
                target, HPX_FORWARD(Ts, vs)...);
        }

        using action_type =
            server::create_named_component_at_home_action<Component,
                std::decay_t<Ts>...>;

        return hpx::async<action_type>(home, target,
            naming::get_id_from_locality_id(agas::get_locality_id()),
            HPX_FORWARD(Ts, vs)...);
    }

    HPX_CXX_EXPORT template <bool WithCount, typename Component, typename... Ts>
    future<std::vector<hpx::id_type>> bulk_create_async(
        hpx::id_type const& id, std::size_t count, Ts&&... vs)
    {
        if (!naming::is_locality(id))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "stubs::runtime_support::bulk_create_component_async",
                "The id passed as the first argument is not representing "
                "a locality");
        }

        using action_type = server::bulk_create_component_action<WithCount,
            Component, std::decay_t<Ts>...>;

        return hpx::async<action_type>(id, count, HPX_FORWARD(Ts, vs)...);
    }

    HPX_CXX_EXPORT template <typename Component, typename... Ts>
    hpx::id_type create(hpx::id_type const& id, Ts&&... vs)
    {
        return create_async<Component>(id, HPX_FORWARD(Ts, vs)...).get();
    }

    HPX_CXX_EXPORT template <bool WithCount, typename Component, typename... Ts>
    std::vector<hpx::id_type> bulk_create(
        hpx::id_type const& id, std::size_t count, Ts&&... vs)
    {
        return bulk_create_async<WithCount, Component>(
            id, count, HPX_FORWARD(Ts, vs)...)
            .get();
    }

    HPX_CXX_EXPORT template <typename Component, typename... Ts>
    future<hpx::id_type> create_colocated_async(
        hpx::id_type const& id, Ts&&... vs)
    {
        using action_type =
            server::create_component_action<Component, std::decay_t<Ts>...>;

        return hpx::detail::async_colocated<action_type>(
            id, HPX_FORWARD(Ts, vs)...);
    }

    HPX_CXX_EXPORT template <typename Component, typename... Ts>
    hpx::id_type create_colocated(hpx::id_type const& id, Ts&&... vs)
    {
        return create_colocated_async(id, HPX_FORWARD(Ts, vs)...).get();
    }

    HPX_CXX_EXPORT template <bool WithCount, typename Component, typename... Ts>
    future<std::vector<hpx::id_type>> bulk_create_colocated_async(
        hpx::id_type const& id, std::size_t count, Ts&&... vs)
    {
        using action_type = server::bulk_create_component_action<WithCount,
            Component, std::decay_t<Ts>...>;

        return hpx::detail::async_colocated<action_type>(
            id, count, HPX_FORWARD(Ts, vs)...);
    }

    HPX_CXX_EXPORT template <bool WithCount, typename Component, typename... Ts>
    std::vector<hpx::id_type> bulk_create_colocated(
        hpx::id_type const& id, std::size_t count, Ts&&... vs)
    {
        return bulk_create_colocated_async<WithCount, Component>(
            id, count, HPX_FORWARD(Ts, vs)...)
            .get();
    }
}    // namespace hpx::components
