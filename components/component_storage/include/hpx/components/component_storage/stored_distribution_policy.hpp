//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file stored_distribution_policy.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/async_combinators.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/serialization.hpp>

#include <hpx/components/component_storage/component_storage.hpp>
#include <hpx/components/component_storage/server/migrate_to_storage.hpp>

#include <cstddef>
#include <exception>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

namespace hpx::components {

    /// This class specifies a distribution policy that creates objects
    /// directly in a component storage, as if they had been migrated there.
    ///
    /// An object created through this policy is not active anywhere: its
    /// state is kept by the storage, and its id is bound to the storage, like
    /// the id of an object migrated there with \a migrate_to_storage. It
    /// becomes active once it is migrated out of the storage with
    /// \a migrate_from_storage, by default onto the locality \a where given to
    /// the policy.
    ///
    /// The object is constructed on the locality calling create, serialized
    /// there, and the serialized state is sent to the storage. The
    /// constructor therefore runs on the calling locality, not where the
    /// object is later activated, and the constructor arguments never leave
    /// the calling locality. A component whose constructor has effects that
    /// belong to a live instance (e.g. starting work or registering itself)
    /// is not suited for this.
    ///
    /// The calling locality becomes the object's home: it allocates the id,
    /// and \a migrate_from_storage has to run there (see
    /// trigger_migrate_from_storage_here).
    ///
    /// Only components that support migration can be created this way.
    ///
    /// Example:
    /// \code
    ///     hpx::id_type agent = hpx::new_<server::agent>(
    ///         hpx::components::stored(storage, where), args...).get();
    /// \endcode
    ///
    /// The policy doesn't support invoking actions: a stored object has to be
    /// activated first.
    struct stored_distribution_policy
    {
    public:
        /// Default-construct a new instance of a
        /// \a stored_distribution_policy. It has no storage, use operator()
        /// to give it one.
        stored_distribution_policy() = default;

        /// Create a new \a stored_distribution_policy that creates objects in
        /// the given storage.
        ///
        /// \param storage [in] The id of the component storage the new
        ///                objects are created in
        /// \param where   [in] The locality the new objects are activated on
        ///                by default when they are migrated out of the
        ///                storage
        stored_distribution_policy operator()(hpx::id_type const& storage,
            hpx::id_type const& where = hpx::find_here()) const
        {
            return stored_distribution_policy(storage, where);
        }

        /// Create a new \a stored_distribution_policy that creates objects in
        /// the given storage.
        ///
        /// \param storage [in] The component storage the new objects are
        ///                created in
        /// \param where   [in] The locality the new objects are activated on
        ///                by default when they are migrated out of the
        ///                storage
        stored_distribution_policy operator()(
            components::component_storage const& storage,
            hpx::id_type const& where = hpx::find_here()) const
        {
            return stored_distribution_policy(storage.get_id(), where);
        }

        /// Create one object in the storage of this policy instance
        ///
        /// \param vs  [in] The arguments which will be forwarded to the
        ///            constructor of the new object.
        ///
        /// \note This function is part of the placement policy implemented by
        ///       this class
        ///
        /// \returns A future holding the global address which represents
        ///          the newly created object
        ///
        template <typename Component, typename... Ts>
        hpx::future<hpx::id_type> create(Ts&&... vs) const
        {
            static_assert(
                traits::component_supports_migration<Component>::call(),
                "stored_distribution_policy requires a component that "
                "supports migration");

            // Errors are reported through the future, like all errors of
            // the creation that happen later.
            try
            {
                return create_one<Component>(HPX_FORWARD(Ts, vs)...);
            }
            catch (...)
            {
                return hpx::make_exceptional_future<hpx::id_type>(
                    std::current_exception());
            }
        }

        /// \cond NOINTERNAL
        using bulk_locality_result =
            std::pair<hpx::id_type, std::vector<hpx::id_type>>;
        /// \endcond

        /// Create multiple objects in the storage of this policy instance
        ///
        /// \param count [in] The number of objects to create
        /// \param vs   [in] The arguments which will be passed to the
        ///             constructors of the new objects.
        ///
        /// \note This function is part of the placement policy implemented by
        ///       this class
        ///
        /// \returns A future holding the list of global addresses which
        ///          represent the newly created objects
        ///
        template <bool WithCount, typename Component, typename... Ts>
        hpx::future<std::vector<bulk_locality_result>> bulk_create(
            std::size_t count, Ts&&... vs) const
        {
            // Each object is constructed, serialized and stored on its own.
            // The arguments are copied for each of them.
            std::vector<hpx::future<hpx::id_type>> objects;
            objects.reserve(count);
            for (std::size_t i = 0; i != count; ++i)
            {
                if constexpr (WithCount)
                {
                    // like bulk_create_component_with_count: the index of
                    // the object comes first
                    objects.push_back(create<Component>(i, vs...));
                }
                else
                {
                    objects.push_back(create<Component>(vs...));
                }
            }

            return hpx::when_all(HPX_MOVE(objects))
                .then(hpx::launch::sync,
                    [where = where_](
                        hpx::future<std::vector<hpx::future<hpx::id_type>>>&& f)
                        -> std::vector<bulk_locality_result> {
                        std::vector<hpx::id_type> ids;
                        for (auto&& object : f.get())
                        {
                            // rethrows if the creation of this object failed
                            ids.push_back(object.get());
                        }

                        std::vector<bulk_locality_result> result;
                        result.emplace_back(where, HPX_MOVE(ids));
                        return result;
                    });
        }

        /// Returns the number of associated localities for this distribution
        /// policy
        ///
        /// \note This function is part of the creation policy implemented by
        ///       this class
        ///
        static constexpr std::size_t get_num_localities() noexcept
        {
            return 1;
        }

        /// Returns the storage the objects are created in
        hpx::id_type const& get_storage() const noexcept
        {
            return storage_;
        }

        /// Returns the locality the objects are activated on by default
        hpx::id_type const& get_where() const noexcept
        {
            return where_;
        }

    private:
        /// \cond NOINTERNAL
        stored_distribution_policy(
            hpx::id_type const& storage, hpx::id_type const& where)
          : storage_(storage)
          , where_(where)
        {
        }

        template <typename Component, typename... Ts>
        hpx::future<hpx::id_type> create_one(Ts&&... vs) const
        {
            if (!storage_)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "stored_distribution_policy::create",
                    "the policy has no storage to create objects in");
            }
            if (!naming::is_locality(where_))
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "stored_distribution_policy::create",
                    "the locality to activate objects on is not representing "
                    "a locality");
            }

            // The object exists only to be serialized. It never gets an id
            // here, so destroying it doesn't involve AGAS.
            auto const ptr =
                std::make_shared<Component>(HPX_FORWARD(Ts, vs)...);

            // The same serialization a migration to a storage uses: it waits
            // for the futures the object holds, and the data takes over
            // the credits of the ids it holds.
            server::detail::serialized_component s =
                server::detail::serialize_component(ptr);

            // A new id from this locality's range, with the initial credits
            // and marked like the id of any migratable object (see
            // migration_support::get_base_gid).
            naming::gid_type id = hpx::detail::get_next_id();
            naming::detail::set_dont_store_in_cache(id);
            naming::detail::set_is_migratable(id);

            // The storage gets the id without credits: it doesn't own a
            // reference to the object it keeps.
            hpx::id_type const stored_id(naming::detail::get_stripped_gid(id),
                hpx::id_type::management_type::unmanaged);

            // The address the id is bound to while stored: the storage
            // replaces the lva, the locality is where the object is
            // activated by default (see trigger_migrate_from_storage_here).
            naming::address const addr(
                naming::get_gid_from_locality_id(
                    naming::get_locality_id_from_id(where_)),
                components::get_component_type<Component>(), nullptr);

            return server::detail::store_serialized_component(
                storage_, HPX_MOVE(s), stored_id, addr)
                .then(hpx::launch::sync,
                    [id](
                        hpx::future<hpx::id_type>&& f) mutable -> hpx::id_type {
                        // rethrows if the storage refused the object; the id
                        // was never bound then and is not used again
                        f.get();

                        // Like get_base_gid_dynamic: the credits handed out
                        // have to be treated as split off, so that returning
                        // them goes through AGAS, which then asks the storage
                        // to delete the object.
                        naming::detail::set_credit_split_mask_for_gid(id);
                        return hpx::id_type(
                            id, hpx::id_type::management_type::managed);
                    });
        }

        friend class hpx::serialization::access;

        template <typename Archive>
        void serialize(Archive& ar, unsigned int const)
        {
            // clang-format off
            ar & storage_ & where_;
            // clang-format on
        }

        hpx::id_type storage_;    // the storage to create objects in
        hpx::id_type where_;      // the locality to activate them on
        /// \endcond
    };

    /// A predefined instance of the \a stored_distribution_policy. It has no
    /// storage: use it as \a stored(storage) or \a stored(storage, where).
    inline constexpr stored_distribution_policy stored{};
}    // namespace hpx::components

/// \cond NOINTERNAL
template <>
struct hpx::traits::is_distribution_policy<
    hpx::components::stored_distribution_policy> : std::true_type
{
};
/// \endcond
