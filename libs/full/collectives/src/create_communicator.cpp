//  Copyright (c) 2020-2026 Hartmut Kaiser
//  Copyright (c) 2025 Lukas Zeil
//  Copyright (c) 2026 Anshuman Agrawal
//  Copyright (c) 2026 Alexander Strack
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/assert.hpp>
#include <hpx/collectives/argument_types.hpp>
#include <hpx/collectives/create_communicator.hpp>
#include <hpx/collectives/detail/engine/engine.hpp>
#include <hpx/collectives/detail/hierarchical_helpers.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/contracts.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/lock_registration.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/type_support.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::util {

    // This is explicitly instantiated to ensure that the id is stable across
    // shared libraries.
    extra_data_id_type
    extra_data_helper<collectives::detail::communicator_data>::id() noexcept
    {
        static extra_data_id_type const id =
            hpx::util::detail::next_extra_data_id();
        return id;
    }
}    // namespace hpx::util

///////////////////////////////////////////////////////////////////////////////
using collectives_component =
    hpx::components::component<hpx::collectives::detail::communicator_server>;

HPX_REGISTER_COMPONENT(collectives_component)

namespace hpx::collectives {

    namespace detail {

        communicator_server::communicator_server() noexcept    //-V730
          : num_sites_(0)
        {
            HPX_ASSERT(false);    // shouldn't ever be called
        }

        communicator_server::communicator_server(
            std::size_t num_sites, std::string basename)
          : gate_(num_sites)
          , num_sites_(num_sites)
          , basename_(HPX_MOVE(basename))
        {
            HPX_ASSERT(
                num_sites != 0 && num_sites != static_cast<std::size_t>(-1));
        }

        communicator_server::~communicator_server() = default;
    }    // namespace detail

    namespace {

        void validate_basename(char const* basename, char const* function)
        {
            if (basename == nullptr || basename[0] == '\0')
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter, function,
                    "the base name for the communicator operation must not "
                    "be empty");
            }
        }

        void validate_communicator_arguments(num_sites_arg num_sites,
            this_site_arg this_site, root_site_arg root_site,
            char const* function)
        {
            if (num_sites.is_default())
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter, function,
                    "the number of participating sites must be specified");
            }
            if (num_sites == 0)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter, function,
                    "the number of participating sites must be non-zero");
            }
            if (this_site.is_default())
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter, function,
                    "the current site must be specified");
            }
            if (this_site >= num_sites)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter, function,
                    "the current site must be smaller than the number of "
                    "participating sites");
            }
            if (root_site >= num_sites)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter, function,
                    "the root site must designate a participating site");
            }
        }

        // A communicator with only one site involved needs no registration:
        // initialize it right away.
        [[nodiscard]] bool init_singleton_communicator(communicator& c,
            num_sites_arg num_sites, this_site_arg this_site,
            root_site_arg root_site)
        {
            if (num_sites != 1)
            {
                return false;
            }

            c.set_info(num_sites, this_site, root_site);
            return true;
        }
    }    // namespace

    namespace detail {

        this_site_arg resolve_this_site(this_site_arg const this_site)
        {
            if (this_site.is_default())
            {
                return this_site_arg(agas::get_locality_id());
            }
            return this_site;
        }

        std::exception_ptr validate_site_differs_from_root(
            this_site_arg const this_site, root_site_arg const root_site,
            char const* operation, char const* site_role)
        {
            if (this_site == root_site)
            {
                return HPX_GET_EXCEPTION(hpx::error::bad_parameter, operation,
                    hpx::util::format(
                        "the {} site must be different from the root site",
                        site_role));
            }

            return std::exception_ptr();
        }
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    void communicator::set_info(num_sites_arg num_sites,
        this_site_arg this_site, root_site_arg root_site) noexcept
    {
        HPX_CONTRACT_ASSERT(valid());

        auto& data = get_extra_data<detail::communicator_data>();
        data.num_sites_ = num_sites;
        data.this_site_ = this_site;
        data.root_site_ = root_site;
    }

    std::pair<num_sites_arg, this_site_arg> communicator::get_info()
        const noexcept
    {
        HPX_CONTRACT_ASSERT(valid());

        auto const* client_data =
            try_get_extra_data<detail::communicator_data>();

        if (client_data != nullptr)
        {
            return std::make_pair(
                client_data->num_sites_, client_data->this_site_);
        }

        return std::make_pair(num_sites_arg{}, this_site_arg{});
    }

    std::tuple<num_sites_arg, this_site_arg, root_site_arg>
    communicator::get_info_ex() const noexcept
    {
        HPX_CONTRACT_ASSERT(valid());

        auto const* client_data =
            try_get_extra_data<detail::communicator_data>();

        if (client_data != nullptr)
        {
            return std::make_tuple(client_data->num_sites_,
                client_data->this_site_, client_data->root_site_);
        }

        return std::make_tuple(
            num_sites_arg{}, this_site_arg{}, root_site_arg());
    }

    ///////////////////////////////////////////////////////////////////////////
    namespace detail {

        std::shared_ptr<collective_engine> engine_of(
            communicator const& c) noexcept
        {
            auto const* data =
                c.valid() ? c.try_get_extra_data<communicator_data>() : nullptr;
            return data != nullptr ? data->engine_ : nullptr;
        }

        communicator create_server_communicator(char const* basename,
            num_sites_arg num_sites, this_site_arg this_site,
            generation_arg generation, root_site_arg root_site)
        {
            validate_basename(
                basename, "hpx::collectives::detail::create_communicator");

            if (num_sites.is_default())
            {
                num_sites = agas::get_num_localities(hpx::launch::sync);
            }
            if (this_site.is_default())
            {
                this_site = agas::get_locality_id();
                if (root_site == static_cast<std::size_t>(-1))    //-V1051
                {
                    root_site = this_site;
                }
            }

            validate_communicator_arguments(num_sites, this_site, root_site,
                "hpx::collectives::detail::create_communicator");

            HPX_ASSERT(this_site < num_sites);
            HPX_ASSERT(root_site != static_cast<std::size_t>(-1) &&
                root_site < num_sites);

            std::string name(basename);
            if (!generation.is_default())
            {
                name += std::to_string(generation) + "/";
            }

            if (this_site == root_site)
            {
                // create a new communicator
                auto c = hpx::local_new<communicator>(
                    num_sites, std::string(basename));

                if (init_singleton_communicator(
                        c, num_sites, this_site, root_site))
                {
                    return c;
                }

                // register the communicator's id using the given basename, this
                // keeps the communicator alive
                auto f = c.register_as(
                    hpx::detail::name_from_basename(HPX_MOVE(name), this_site));

                return f.then(hpx::launch::sync,
                    [=, target = HPX_MOVE(c)](hpx::future<bool>&& fut) mutable {
                        if (bool const result = fut.get(); !result)
                        {
                            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                                "hpx::collectives::detail::create_communicator",
                                "the given base name for the communicator "
                                "operation was already registered: {}",
                                target.registered_name());
                        }
                        target.set_info(num_sites, this_site, root_site);
                        return target;
                    });
            }

            // find existing communicator
            return hpx::find_from_basename<communicator>(
                HPX_MOVE(name), root_site)
                .then(hpx::launch::sync, [=](communicator&& c) {
                    c.set_info(num_sites, this_site, root_site);
                    return HPX_MOVE(c);
                });
        }

        communicator create_server_communicator(hpx::launch::sync_policy policy,
            char const* basename, num_sites_arg num_sites,
            this_site_arg this_site, generation_arg generation,
            root_site_arg root_site)
        {
            validate_basename(
                basename, "hpx::collectives::detail::create_communicator");

            if (num_sites.is_default())
            {
                num_sites = agas::get_num_localities(hpx::launch::sync);
            }
            if (this_site.is_default())
            {
                this_site = agas::get_locality_id();
                if (root_site == static_cast<std::size_t>(-1))    //-V1051
                {
                    root_site = this_site;
                }
            }

            validate_communicator_arguments(num_sites, this_site, root_site,
                "hpx::collectives::detail::create_communicator");

            HPX_ASSERT(this_site < num_sites);
            HPX_ASSERT(root_site != static_cast<std::size_t>(-1) &&
                root_site < num_sites);

            std::string name(basename);
            if (!generation.is_default())
            {
                name += std::to_string(generation) + "/";
            }

            if (this_site == root_site)
            {
                // create a new communicator
                auto c = hpx::local_new<communicator>(
                    num_sites, std::string(basename));

                if (init_singleton_communicator(
                        c, num_sites, this_site, root_site))
                {
                    return c;
                }

                // register the communicator's id using the given basename, this
                // keeps the communicator alive
                auto f = c.register_as(
                    hpx::detail::name_from_basename(HPX_MOVE(name), this_site));

                if (bool const result = f.get(); !result)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "hpx::collectives::detail::create_communicator",
                        "the given base name for the communicator "
                        "operation was already registered: {}",
                        c.registered_name());
                }

                c.set_info(num_sites, this_site, root_site);
                return c;
            }

            // find existing communicator
            auto c = hpx::find_from_basename<communicator>(
                policy, HPX_MOVE(name), root_site);
            c.set_info(num_sites, this_site, root_site);
            return c;
        }
    }    // namespace detail

    communicator create_communicator(char const* basename,
        num_sites_arg num_sites, this_site_arg this_site,
        generation_arg generation, root_site_arg root_site)
    {
        bool const use_direct =
            detail::collective_engine::direct_engine_enabled();

        auto c = detail::create_server_communicator(
            basename, num_sites, this_site, generation, root_site);

        if (!use_direct || !c.valid() || c.has_exception())
        {
            return c;
        }

        if (c.has_value())
        {
            auto const [resolved_num_sites, resolved_this_site] = c.get_info();
            HPX_UNUSED(resolved_this_site);
            if (resolved_num_sites <= 1)
            {
                return c;
            }
        }

        return detail::collective_engine::attach_async(HPX_MOVE(c));
    }

    communicator create_communicator(hpx::launch::sync_policy policy,
        char const* basename, num_sites_arg num_sites, this_site_arg this_site,
        generation_arg generation, root_site_arg root_site)
    {
        bool const use_direct =
            detail::collective_engine::direct_engine_enabled();

        auto c = detail::create_server_communicator(
            policy, basename, num_sites, this_site, generation, root_site);

        if (!use_direct || !c.valid() || c.has_exception())
        {
            return c;
        }

        auto const [resolved_num_sites, resolved_this_site] = c.get_info();
        HPX_UNUSED(resolved_this_site);
        if (resolved_num_sites <= 1)
        {
            return c;
        }

        return detail::collective_engine::attach_sync(HPX_MOVE(c));
    }

    ///////////////////////////////////////////////////////////////////////////
    communicator create_local_communicator(char const* basename,
        num_sites_arg num_sites, this_site_arg this_site,
        generation_arg generation, root_site_arg root_site)
    {
        validate_basename(
            basename, "hpx::collectives::detail::create_local_communicator");

        if (root_site == static_cast<std::size_t>(-1))
        {
            root_site = this_site;
        }

        validate_communicator_arguments(num_sites, this_site, root_site,
            "hpx::collectives::detail::create_local_communicator");

        HPX_ASSERT(this_site < num_sites);
        HPX_ASSERT(
            root_site != static_cast<std::size_t>(-1) && root_site < num_sites);
        HPX_ASSERT(basename != nullptr && basename[0] != '\0');

        // make sure the communicator will be registered in the local AGAS
        // symbol service instance
        std::string name = hpx::util::format("/{}{}{}", agas::get_locality_id(),
            basename[0] == '/' ? "" : "/", basename);
        if (!generation.is_default())
        {
            name += std::to_string(generation) + "/";
        }

        if (this_site == root_site)
        {
            // create a new communicator
            auto c =
                hpx::local_new<communicator>(num_sites, std::string(basename));

            if (init_singleton_communicator(c, num_sites, this_site, root_site))
            {
                return c;
            }

            // register the communicator's id using the given basename, this
            // keeps the communicator alive
            bool const result = c.register_as(hpx::launch::sync,
                hpx::detail::name_from_basename(HPX_MOVE(name), this_site));

            if (!result)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "hpx::collectives::detail::create_local_communicator",
                    "the given base name for the communicator operation "
                    "was already registered: {}",
                    c.registered_name());
            }

            c.set_info(num_sites, this_site, root_site);
            return c;
        }

        // find existing communicator
        return hpx::find_from_basename<communicator>(HPX_MOVE(name), root_site)
            .then(hpx::launch::sync, [=](communicator&& c) {
                c.set_info(num_sites, this_site, root_site);
                return HPX_MOVE(c);
            });
    }

    communicator create_local_communicator(hpx::launch::sync_policy policy,
        char const* basename, num_sites_arg num_sites, this_site_arg this_site,
        generation_arg generation, root_site_arg root_site)
    {
        validate_basename(
            basename, "hpx::collectives::detail::create_local_communicator");

        if (root_site == static_cast<std::size_t>(-1))
        {
            root_site = this_site;
        }

        validate_communicator_arguments(num_sites, this_site, root_site,
            "hpx::collectives::detail::create_local_communicator");

        HPX_ASSERT(this_site < num_sites);
        HPX_ASSERT(
            root_site != static_cast<std::size_t>(-1) && root_site < num_sites);
        HPX_ASSERT(basename != nullptr && basename[0] != '\0');

        // make sure the communicator will be registered in the local AGAS
        // symbol service instance
        std::string name = hpx::util::format("/{}{}{}", agas::get_locality_id(),
            basename[0] == '/' ? "" : "/", basename);
        if (!generation.is_default())
        {
            name += std::to_string(generation) + "/";
        }

        if (this_site == root_site)
        {
            // create a new communicator
            auto c =
                hpx::local_new<communicator>(num_sites, std::string(basename));

            if (init_singleton_communicator(c, num_sites, this_site, root_site))
            {
                return c;
            }

            // register the communicator's id using the given basename, this
            // keeps the communicator alive
            bool const result = c.register_as(hpx::launch::sync,
                hpx::detail::name_from_basename(HPX_MOVE(name), this_site));

            if (!result)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "hpx::collectives::detail::create_local_communicator",
                    "the given base name for the communicator operation was "
                    "already registered: {}",
                    c.registered_name());
            }

            c.set_info(num_sites, this_site, root_site);
            return c;
        }

        // find existing communicator
        auto c = hpx::find_from_basename<communicator>(
            policy, HPX_MOVE(name), root_site);
        c.set_info(num_sites, this_site, root_site);
        return c;
    }

    ///////////////////////////////////////////////////////////////////////////
    namespace {

        void recursively_fill_communicators(
            std::vector<hpx::tuple<communicator, this_site_arg>>& communicators,
            std::size_t left, std::size_t right, std::string const& basename,
            arity_arg arity, this_site_arg this_site, generation_arg generation,
            std::size_t root)
        {
            std::string name(basename);
            name += std::to_string(left) + "-" + std::to_string(right) + "/";

            std::size_t const leader = detail::range_leader(left, right, root);

            if (right - left < arity)
            {
                auto c = detail::create_server_communicator(name.c_str(),
                    num_sites_arg(right - left + 1),
                    this_site_arg(this_site - left), generation_arg(generation),
                    root_site_arg(leader - left));

                communicators.emplace_back(
                    HPX_MOVE(c), this_site_arg(this_site - left));
                return;
            }

            std::size_t const num_sites = right - left + 1;
            std::size_t const num_groups =
                detail::get_top_level_group_count(num_sites, arity);

            // the communicator connecting the groups is created by the leader
            // of this range, which is a member of exactly one of the groups
            std::size_t const leader_group =
                detail::classify_site(leader - left, num_sites, arity);

            for (std::size_t i = 0; i != num_groups; ++i)
            {
                std::size_t const current_left = left +
                    detail::get_top_level_group_left(i, num_sites, arity);
                std::size_t const current_right = current_left +
                    detail::get_top_level_group_size(i, num_sites, arity) - 1;
                std::size_t const current_leader =
                    detail::range_leader(current_left, current_right, root);

                if (this_site == current_leader)
                {
                    auto c = detail::create_server_communicator(name.c_str(),
                        num_sites_arg(num_groups), this_site_arg(i),
                        generation_arg(generation),
                        root_site_arg(leader_group));

                    communicators.emplace_back(HPX_MOVE(c), this_site_arg(i));
                }

                if (this_site >= current_left && this_site <= current_right)
                {
                    recursively_fill_communicators(communicators, current_left,
                        current_right, basename, arity, this_site, generation,
                        root);
                    break;
                }
            }
        }
    }    // namespace

    hierarchical_communicator create_hierarchical_communicator(
        char const* basename, num_sites_arg num_sites, this_site_arg this_site,
        arity_arg arity, generation_arg generation, root_site_arg root_site,
        flat_fallback_threshold_arg threshold)
    {
        validate_basename(
            basename, "hpx::collectives::create_hierarchical_communicator");

        if (num_sites.is_default())
        {
            num_sites = agas::get_num_localities(hpx::launch::sync);
        }
        if (this_site.is_default())
        {
            this_site = agas::get_locality_id();
        }

        if (root_site == static_cast<std::size_t>(-1))
        {
            root_site = 0;
        }
        validate_communicator_arguments(num_sites, this_site, root_site,
            "hpx::collectives::create_hierarchical_communicator");

        if (arity < 2)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::collectives::create_hierarchical_communicator",
                "hierarchical communicators require arity >= 2");
        }

        std::string name(basename);
        if (root_site != 0)
        {
            // communicators with different roots must not share names
            name += "root" + std::to_string(root_site) + "/";
        }
        if (!generation.is_default())
        {
            name += std::to_string(generation) + "/";
        }

        // Flat fallback: below the threshold, hierarchical overhead exceeds
        // its benefit. Overriding arity to num_sites makes the tree builder's
        // leaf condition (right - left < arity) fire at the root call, which
        // produces a single flat communicator spanning all sites; the
        // hierarchical collectives dispatch on the same arity >= num_sites
        // condition and collapse to a direct flat call. Pass threshold == 0
        // to disable this fallback; an arity that is not smaller than
        // num_sites still gives a single flat communicator.
        if (num_sites < threshold)
        {
            arity = static_cast<std::size_t>(num_sites);
        }

        std::vector<hpx::tuple<communicator, this_site_arg>> communicators;
        recursively_fill_communicators(communicators, 0, num_sites - 1, name,
            arity, this_site, generation, root_site);
        return hierarchical_communicator(
            HPX_MOVE(communicators), arity, root_site, num_sites, this_site);
    }

    bool hierarchical_communicator::valid() const noexcept
    {
        if (communicators.empty())
        {
            return false;
        }

        return std::ranges::all_of(communicators,
            [](auto const& comm) { return hpx::get<0>(comm).valid(); });
    }

    hpx::tuple<num_sites_arg, this_site_arg, root_site_arg>
    hierarchical_communicator::get_info_ex() const noexcept
    {
        return hpx::make_tuple(num_sites, this_site, root_site);
    }

    hpx::tuple<num_sites_arg, this_site_arg>
    hierarchical_communicator::get_info() const noexcept
    {
        return hpx::make_tuple(num_sites, this_site);
    }

    ///////////////////////////////////////////////////////////////////////////
    // Predefined global communicator
    namespace {

        communicator world_communicator;
        communicator local_communicator;

        hpx::mutex local_communicator_mtx;
    }    // namespace

    communicator get_world_communicator()
    {
        HPX_ASSERT(world_communicator);
        return world_communicator;
    }

    namespace detail {

        void create_global_communicator()
        {
            HPX_ASSERT(!world_communicator);

            auto const num_sites =
                num_sites_arg(agas::get_num_localities(hpx::launch::sync));
            auto const this_site = this_site_arg(agas::get_locality_id());

            world_communicator =
                create_communicator(hpx::launch::sync, "/0/world_communicator",
                    num_sites, this_site, generation_arg(), root_site_arg(0));
            world_communicator.set_info(num_sites, this_site, root_site_arg(0));
        }

        void reset_global_communicator()
        {
            if (world_communicator)
            {
                world_communicator.detach();
            }
        }
    }    // namespace detail

    communicator get_local_communicator()
    {
        detail::create_local_communicator();
        return local_communicator;
    }

    namespace detail {

        void create_local_communicator()
        {
            std::unique_lock<hpx::mutex> l(local_communicator_mtx);
            [[maybe_unused]] util::ignore_while_checking il(&l);

            if (!local_communicator)
            {
                auto const num_sites =
                    num_sites_arg(hpx::get_num_worker_threads());
                auto const this_site =
                    this_site_arg(hpx::get_worker_thread_num());

                local_communicator = collectives::create_local_communicator(
                    hpx::launch::sync, "local_communicator", num_sites,
                    this_site, generation_arg(), root_site_arg(0));
                local_communicator.set_info(
                    num_sites, this_site, root_site_arg(0));
            }
        }

        void reset_local_communicator()
        {
            if (local_communicator)
            {
                local_communicator.detach();
            }
        }
    }    // namespace detail
}    // namespace hpx::collectives

#endif    // !HPX_COMPUTE_DEVICE_CODE
