//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file named_target_distribution_policy.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/distribution_policies/target_distribution_policy.hpp>
#include <hpx/modules/async_combinators.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/modules/serialization.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::components {

    /// This class specifies a distribution policy that creates an object on
    /// one given locality (its target), while another locality (its home)
    /// manages the object's name.
    ///
    /// An object created through a \a target_distribution_policy is named by
    /// the locality it is created on: its id is bound in that locality's
    /// AGAS. If that locality goes away, so does the name. With this policy
    /// the id is allocated and bound on the home instead, the same way a
    /// migrated object keeps the id its home manages. The object can later
    /// be migrated without involving the target's AGAS, and losing the target
    /// leaves the id with the home.
    ///
    /// Only components that support migration can be created this way.
    ///
    /// Example: create an agent on the locality \a where, named by the
    /// locality making the policy:
    /// \code
    ///     hpx::id_type agent = hpx::new_<server::agent>(
    ///         hpx::named_target(where), args...).get();
    /// \endcode
    ///
    /// All invocation functions (async, apply, ...) are those of
    /// \a target_distribution_policy: they run actions on the target.
    struct named_target_distribution_policy : target_distribution_policy
    {
    public:
        /// Default-construct a new instance of a
        /// \a named_target_distribution_policy. This policy will create
        /// objects on the local locality, with the local locality as their
        /// home.
        named_target_distribution_policy() = default;

        /// Create a new \a named_target_distribution_policy that creates
        /// objects on the given locality, with \a home as their home.
        ///
        /// \param target  [in] The locality the new objects are created on
        /// \param home    [in] The locality managing the names of the new
        ///                objects, by default the locality making the policy
        ///                (the same as hpx::find_here(), which isn't available
        ///                to this module)
        named_target_distribution_policy operator()(id_type const& target,
            id_type const& home = naming::get_id_from_locality_id(
                agas::get_locality_id())) const
        {
            return named_target_distribution_policy(target, home);
        }

        /// Create one object on the target of this policy instance, named by
        /// its home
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
            return components::create_named_at_home_async<Component>(
                home_, get_next_target(), HPX_FORWARD(Ts, vs)...);
        }

        /// Create multiple objects on the target of this policy instance,
        /// each named by its home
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
            hpx::id_type target = get_next_target();

            // Each object needs its own id from the home, so they are
            // created one by one rather than with one bulk action. The
            // arguments are copied for each of them.
            std::vector<hpx::future<hpx::id_type>> objects;
            objects.reserve(count);
            for (std::size_t i = 0; i != count; ++i)
            {
                if constexpr (WithCount)
                {
                    // like bulk_create_component_with_count: the index of
                    // the object comes first
                    objects.push_back(
                        components::create_named_at_home_async<Component>(
                            home_, target, i, vs...));
                }
                else
                {
                    objects.push_back(
                        components::create_named_at_home_async<Component>(
                            home_, target, vs...));
                }
            }

            return hpx::when_all(HPX_MOVE(objects))
                .then(hpx::launch::sync,
                    [target = HPX_MOVE(target)](
                        hpx::future<std::vector<hpx::future<hpx::id_type>>>&& f)
                        -> std::vector<bulk_locality_result> {
                        std::vector<hpx::id_type> ids;
                        for (auto&& object : f.get())
                        {
                            // rethrows if the creation of this object failed
                            ids.push_back(object.get());
                        }

                        std::vector<bulk_locality_result> result;
                        result.emplace_back(target, HPX_MOVE(ids));
                        return result;
                    });
        }

        /// Returns the locality managing the names of the objects this policy
        /// creates
        hpx::id_type get_home() const
        {
            return home_ ?
                home_ :
                naming::get_id_from_locality_id(agas::get_locality_id());
        }

    protected:
        /// \cond NOINTERNAL
        named_target_distribution_policy(
            hpx::id_type const& target, hpx::id_type const& home)
          : target_distribution_policy(target)
          , home_(home)
        {
        }

        friend class hpx::serialization::access;

        template <typename Archive>
        void serialize(Archive& ar, unsigned int const version)
        {
            target_distribution_policy::serialize(ar, version);

            // clang-format off
            ar & home_;
            // clang-format on
        }

        // The locality managing the names of the new objects. Only the
        // predefined instance has none: it stands for the locality calling
        // create (see get_home).
        hpx::id_type home_;
        /// \endcond
    };

    /// A predefined instance of the \a named_target_distribution_policy. It
    /// will represent the local locality, both as the target and as the home.
    HPX_CXX_EXPORT inline constexpr named_target_distribution_policy
        named_target{};
}    // namespace hpx::components

/// \cond NOINTERNAL
namespace hpx {

    HPX_CXX_EXPORT using hpx::components::named_target;
    HPX_CXX_EXPORT using hpx::components::named_target_distribution_policy;

    template <>
    struct traits::is_distribution_policy<
        components::named_target_distribution_policy> : std::true_type
    {
    };    // namespace traits
}    // namespace hpx
/// \endcond
