//  Copyright (c) 2020-2026 Hartmut Kaiser
//  Copyright (c) 2025 Lukas Zeil
//  Copyright (c) 2026 Alexander Strack
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file create_communicator.hpp
/// \page hpx::collectives::communicator
/// \page hpx::collectives::create_communicator
/// \page hpx::collectives::create_local_communicator
/// \page hpx::collectives::create_hierarchical_communicator
/// \page hpx::collectives::hierarchical_communicator
/// \page hpx::collectives::communicator::set_info
/// \page hpx::collectives::communicator::get_info
/// \page hpx::collectives::communicator::is_root
/// \headerfile hpx/collectives.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)
// clang-format off
/// Top level HPX namespace
namespace hpx { namespace collectives {

    /// A communicator instance represents the list of sites that participate in
    /// a particular collective operation.
    struct communicator
    {
        /// Store the number of used sites and the index of the current site for
        /// this communicator instance.
        ///
        /// \param  num_sites   The number of participating sites (default: all
        ///                     localities).
        /// \param this_site    The sequence number of this site (usually
        ///                     the locality id).
        ///
        /// \pre valid()
        void set_info(
            num_sites_arg num_sites, this_site_arg this_site) noexcept;

        /// Retrieve the number of used sites and the index of the current site
        /// for this communicator instance.
        ///
        /// \pre valid()
        [[nodiscard]] std::pair<num_sites_arg, this_site_arg>
        get_info() const noexcept;

        /// Retrieve the number of used sites, the index of the current site
        /// and the index of the root site for this communicator instance.
        ///
        /// \pre valid()
        [[nodiscard]] std::tuple<num_sites_arg, this_site_arg, root_site_arg>
        get_info_ex() const noexcept;

        /// Return whether this communicator instance represents the root site
        /// of the communication operation.
        ///
        /// \pre valid()
        [[nodiscard]] bool is_root() const;
    };

    /// Create a new communicator object usable with any collective operation
    ///
    /// This functions creates a new communicator object that can be called in
    /// order to pre-allocate a communicator object usable with multiple
    /// invocations of the collective operations (such as \a all_gather,
    /// \a all_reduce, \a all_to_all, \a broadcast, etc.).
    ///
    /// \param  basename    The base name identifying the collective operation
    /// \param  num_sites   The number of participating sites (default: all
    ///                     localities).
    /// \param this_site    The sequence number of this invocation (usually
    ///                     the locality id). This value is optional and
    ///                     defaults to whatever hpx::get_locality_id() returns.
    /// \param  generation  The generational counter identifying the sequence
    ///                     number of the collective operation performed on the
    ///                     given base name. This is optional and needs to be
    ///                     supplied only if the collective operation on the
    ///                     given base name has to be performed more than once.
    /// \param  root_site   The site that is responsible for creating the
    ///                     collective support object. This value is optional
    ///                     and defaults to '0' (zero).
    ///
    /// \returns    This function returns a new communicator object usable
    ///             with the collective operation.
    ///
    /// \throws hpx::exception with hpx::error::bad_parameter if \a basename
    ///         is null or empty, if the (resolved) \a num_sites is zero, if
    ///         the (resolved) \a this_site is not smaller than \a num_sites,
    ///         or if the (resolved) \a root_site does not designate a
    ///         participating site.
    ///
    communicator create_communicator(char const* basename,
        num_sites_arg num_sites = num_sites_arg(),
        this_site_arg this_site = this_site_arg(),
        generation_arg generation = generation_arg(),
        root_site_arg root_site = root_site_arg());

    /// Create a new communicator object usable with any local collective
    /// operation
    ///
    /// This functions creates a new communicator object that can be called in
    /// order to pre-allocate a communicator object usable with multiple
    /// invocations of the collective operations (such as \a all_gather,
    /// \a all_reduce, \a all_to_all, \a broadcast, etc.).
    ///
    /// \param  basename    The base name identifying the collective operation
    /// \param  num_sites   The number of participating sites
    /// \param  this_site   The sequence number of this invocation (usually
    ///                     the sequence number of the object participating in
    ///                     the collective operation). This value must be in the
    ///                     range [0, num_sites).
    /// \param  generation  The generational counter identifying the sequence
    ///                     number of the collective operation performed on the
    ///                     given base name. This is optional and needs to be
    ///                     supplied only if the collective operation on the
    ///                     given base name has to be performed more than once.
    /// \param  root_site   The site that is responsible for creating the
    ///                     collective support object. This value is optional
    ///                     and defaults to '0' (zero).
    ///
    /// \returns    This function returns a new communicator object usable
    ///             for all local collective operations.
    ///
    /// \throws hpx::exception with hpx::error::bad_parameter if \a basename
    ///         is null or empty, if \a num_sites is unspecified or zero, if
    ///         \a this_site is unspecified or not smaller than \a num_sites,
    ///         or if the (resolved) \a root_site does not designate a
    ///         participating site.
    ///
    communicator create_local_communicator(char const* basename,
        num_sites_arg num_sites, this_site_arg this_site,
        generation_arg generation = generation_arg(),
        root_site_arg root_site = root_site_arg());

    /// A hierarchical communicator instance represents a tree of
    /// communicators that together connect all sites participating in a
    /// collective operation. Create it with
    /// \a create_hierarchical_communicator and pass it to the collective
    /// operations in place of a \a communicator.
    struct hierarchical_communicator
    {
        /// Retrieve the number of participating sites and the index of the
        /// current site for this communicator instance.
        [[nodiscard]] hpx::tuple<num_sites_arg, this_site_arg>
        get_info() const noexcept;

        /// Return the number of children of each node in the tree of
        /// communicators.
        [[nodiscard]] constexpr arity_arg get_arity() const noexcept;

        /// Return the site at the root of the tree of communicators.
        [[nodiscard]] constexpr root_site_arg get_root_site() const noexcept;
    };

    /// Create a new hierarchical communicator object usable with collective
    /// operations
    ///
    /// This functions creates a new hierarchical_communicator object that can
    /// be called in order to pre-allocate a communicator object usable with
    /// multiple invocations of a collective operation (such as \a all_gather,
    /// \a all_reduce, \a all_to_all, \a broadcast, etc.).
    ///
    /// \param  basename    The base name identifying the collective operation
    /// \param  num_sites   The number of participating sites (default: all
    ///                     localities).
    /// \param this_site    The sequence number of this invocation (usually
    ///                     the locality id). This value is optional and
    ///                     defaults to whatever hpx::get_locality_id() returns.
    /// \param arity        The arity of the hierarchical tree of communicators
    ///                     to create for the given endpoint. The default arity
    ///                     is 2 and the value must be at least 2.
    /// \param  generation  The generational counter identifying the sequence
    ///                     number of the collective operation performed on the
    ///                     given base name. This is optional and needs to be
    ///                     supplied only if the collective operation on the
    ///                     given base name has to be performed more than once.
    /// \param  root_site   The site at the root of the tree of
    ///                     communicators (default: 0). Any site may serve as
    ///                     the root. All sites must pass the same root site.
    ///                     The root site is the only site that may call the
    ///                     root-side operations (broadcast_to, gather_here,
    ///                     reduce_here, scatter_to). In the composite
    ///                     operations that take a \a root_site argument
    ///                     (all_gather, all_reduce, barrier, scans) it must be
    ///                     0 (the default) or the root of the communicator;
    ///                     an explicit 0 is not checked.
    /// \param  threshold   The site-count threshold below which the
    ///                     communicator collapses to a single flat
    ///                     communicator spanning all sites (strict
    ///                     comparison: num_sites < threshold). The default
    ///                     is 16; pass 0 to disable the fallback. The
    ///                     communicator is still a single flat communicator
    ///                     if \a arity is not smaller than the number of
    ///                     sites.
    ///
    /// \note   The sub-communicators of a hierarchical_communicator share one
    ///         generation sequence per registered name. Every hierarchical
    ///         collective advances each sub-communicator it touches by exactly
    ///         two internal generations per call (a single-pass collective
    ///         such as \a broadcast, \a gather, \a scatter or \a reduce, and
    ///         the inter-group exchange of \a all_to_all, skip the second
    ///         generation in one step rather than performing a second
    ///         round-trip). A single hierarchical_communicator instance may
    ///         therefore be shared freely across collective operations,
    ///         provided every call uses an explicit, strictly consecutive
    ///         generation number so the shared sequence stays gap-free. Because
    ///         the two-phase hierarchical collectives (\a all_gather, \a
    ///         all_reduce, \a all_to_all, \a inclusive_scan, \a exclusive_scan
    ///         and the hierarchical \a barrier) derive their phase generations
    ///         from that explicit number, they require it and reject an auto
    ///         (default) generation. The non-hierarchical (flat) collectives
    ///         keep supporting the default generation, falling back to the
    ///         internal per-communicator counter maintained in the and_gate.
    ///         Once any operation on a communicator has used that default,
    ///         later operations on the same instance may no longer pass an
    ///         explicit generation number: the counter's position is no
    ///         longer reliably known to the caller. The reverse transition,
    ///         from explicit numbering back to the default, remains valid.
    ///         All participants of a single operation must use the same
    ///         generation mode.
    ///
    /// \note   Hierarchical collective overloads that return hpx::future chain
    ///         tree levels and internal phases asynchronously without blocking
    ///         the calling thread. Validation failures and internal phase
    ///         exceptions are reported through the returned exceptional future.
    ///         Keeping multiple hierarchical operations in flight on the same
    ///         communicator requires explicit generation numbers: because calls
    ///         no longer block, back-to-back operations using the default
    ///         generation can reach lower-level sub-communicators in either
    ///         order.
    ///
    /// \returns    This function returns a new communicator object usable
    ///             with the collective operation.
    ///
    /// \throws hpx::exception with hpx::error::bad_parameter if \a basename
    ///         is null or empty, if the (resolved) \a num_sites is zero, if
    ///         the (resolved) \a this_site is not smaller than \a num_sites,
    ///         if the (resolved) \a root_site is not smaller than \a
    ///         num_sites, or if \a arity is smaller than 2.
    ///
    hierarchical_communicator create_hierarchical_communicator(
        char const* basename,
        num_sites_arg num_sites = num_sites_arg(),
        this_site_arg this_site = this_site_arg(),
        arity_arg arity = arity_arg(),
        generation_arg generation = generation_arg(),
        root_site_arg root_site = root_site_arg(),
        flat_fallback_threshold_arg threshold = flat_fallback_threshold_arg());
}}
// clang-format on

#else

#include <hpx/config.hpp>

#include <hpx/modules/async_base.hpp>
#include <hpx/modules/components.hpp>
#include <hpx/modules/contracts.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/type_support.hpp>

#include <hpx/collectives/argument_types.hpp>
#include <hpx/collectives/detail/communicator.hpp>
#include <hpx/collectives/detail/engine/fwd.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <memory>
#include <utility>
#include <vector>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::collectives::detail {

    // Data stored in the shared state of the communicator client type below
    struct communicator_data
    {
        num_sites_arg num_sites_;
        this_site_arg this_site_;
        root_site_arg root_site_;
        std::shared_ptr<collective_engine> engine_;
    };
}    // namespace hpx::collectives::detail

namespace hpx::util {

    // This is explicitly instantiated to ensure that the id is stable across
    // shared libraries.
    template <>
    struct extra_data_helper<hpx::collectives::detail::communicator_data>
    {
        HPX_EXPORT static extra_data_id_type id() noexcept;
        static void reset(collectives::detail::communicator_data* data) noexcept
        {
            if (data != nullptr)
            {
                data->engine_.reset();
            }
        }
    };    // namespace hpx::util
}    // namespace hpx::util

namespace hpx::collectives {

    HPX_CXX_EXPORT struct communicator
      : hpx::components::client_base<communicator, detail::communicator_server,
            detail::communicator_data>
    {
        using base_type = client_base<communicator, detail::communicator_server,
            detail::communicator_data>;
        using future_type = base_type::future_type;

    public:
        // construction
        communicator() = default;

        explicit communicator(base_type const& base) noexcept
          : base_type(base)
        {
        }
        explicit communicator(base_type&& base) noexcept
          : base_type(HPX_MOVE(base))
        {
        }
        explicit communicator(hpx::id_type&& id)
          : base_type(HPX_MOVE(id))
        {
        }
        explicit communicator(future<hpx::id_type>&& id) noexcept
          : base_type(HPX_MOVE(id))
        {
        }
        communicator(future<communicator>&& c)
          : base_type(HPX_MOVE(c))
        {
        }

        HPX_EXPORT void set_info(num_sites_arg num_sites,
            this_site_arg this_site,
            root_site_arg root_site = root_site_arg()) noexcept;

        [[nodiscard]] HPX_EXPORT
            std::tuple<num_sites_arg, this_site_arg, root_site_arg>
            get_info_ex() const noexcept;

        [[nodiscard]] HPX_EXPORT std::pair<num_sites_arg, this_site_arg>
        get_info() const noexcept;

        [[nodiscard]] bool is_root() const
        {
            HPX_CONTRACT_ASSERT(valid());

            auto const* client_data =
                this->try_get_extra_data<detail::communicator_data>();
            return client_data != nullptr &&
                client_data->this_site_ == client_data->root_site_;
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // Predefined global communicator (refers to all localities)
    HPX_CXX_EXPORT HPX_EXPORT communicator get_world_communicator();

    namespace detail {

        HPX_EXPORT void create_global_communicator();
        HPX_EXPORT void reset_global_communicator();
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    // Predefined local communicator (refers to all threads on the calling
    // locality)
    HPX_CXX_EXPORT HPX_EXPORT communicator get_local_communicator();

    namespace detail {

        HPX_EXPORT void create_local_communicator();
        HPX_EXPORT void reset_local_communicator();
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT communicator create_communicator(
        char const* basename, num_sites_arg num_sites = num_sites_arg(),
        this_site_arg this_site = this_site_arg(),
        generation_arg generation = generation_arg(),
        root_site_arg root_site = root_site_arg());

    HPX_CXX_EXPORT HPX_EXPORT communicator create_communicator(
        hpx::launch::sync_policy, char const* basename,
        num_sites_arg num_sites = num_sites_arg(),
        this_site_arg this_site = this_site_arg(),
        generation_arg generation = generation_arg(),
        root_site_arg root_site = root_site_arg());

    namespace detail {

        /// Return the attached engine, or an empty handle for server clients.
        HPX_CXX_EXPORT HPX_EXPORT std::shared_ptr<collective_engine> engine_of(
            communicator const& c) noexcept;

        /// Create a server client without entering direct engine setup.
        HPX_CXX_EXPORT HPX_EXPORT communicator create_server_communicator(
            char const* basename, num_sites_arg num_sites = num_sites_arg(),
            this_site_arg this_site = this_site_arg(),
            generation_arg generation = generation_arg(),
            root_site_arg root_site = root_site_arg());

        /// Synchronous server-only creation.
        HPX_CXX_EXPORT HPX_EXPORT communicator create_server_communicator(
            hpx::launch::sync_policy, char const* basename,
            num_sites_arg num_sites = num_sites_arg(),
            this_site_arg this_site = this_site_arg(),
            generation_arg generation = generation_arg(),
            root_site_arg root_site = root_site_arg());
    }    // namespace detail

    HPX_CXX_EXPORT HPX_EXPORT communicator create_local_communicator(
        char const* basename, num_sites_arg num_sites, this_site_arg this_site,
        generation_arg generation = generation_arg(),
        root_site_arg root_site = root_site_arg());

    HPX_CXX_EXPORT HPX_EXPORT communicator create_local_communicator(
        hpx::launch::sync_policy, char const* basename, num_sites_arg num_sites,
        this_site_arg this_site, generation_arg generation = generation_arg(),
        root_site_arg root_site = root_site_arg());

    namespace detail {

        // Resolve a defaulted this_site to the id of the calling locality.
        [[nodiscard]] HPX_EXPORT this_site_arg resolve_this_site(
            this_site_arg this_site);

        // The basename overloads of broadcast_from, gather_there,
        // reduce_there, and scatter_from must be invoked on a site other
        // than the root site. `site_role` names the calling site ("sending"
        // or "receiving") for the resulting error message.
        [[nodiscard]] HPX_EXPORT std::exception_ptr
        validate_site_differs_from_root(this_site_arg this_site,
            root_site_arg root_site, char const* operation,
            char const* site_role);
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT struct hierarchical_communicator;

    HPX_CXX_EXPORT HPX_EXPORT hierarchical_communicator
    create_hierarchical_communicator(char const* basename,
        num_sites_arg num_sites = num_sites_arg(),
        this_site_arg this_site = this_site_arg(),
        arity_arg arity = arity_arg(),
        generation_arg generation = generation_arg(),
        root_site_arg root_site = root_site_arg(),
        flat_fallback_threshold_arg threshold = flat_fallback_threshold_arg());

    HPX_CXX_EXPORT struct hierarchical_communicator
    {
    private:
        hierarchical_communicator(
            std::vector<hpx::tuple<communicator, this_site_arg>>&& comms,
            arity_arg arity, root_site_arg root_site, num_sites_arg num_sites,
            this_site_arg this_site) noexcept
          : communicators(HPX_MOVE(comms))
          , num_sites(num_sites)
          , this_site(this_site)
          , root_site(root_site)
          , arity(arity)
        {
        }

        friend HPX_EXPORT hierarchical_communicator
        create_hierarchical_communicator(char const* basename,
            num_sites_arg num_sites, this_site_arg this_site, arity_arg arity,
            generation_arg generation, root_site_arg root_site,
            flat_fallback_threshold_arg threshold);

    public:
        hpx::tuple<communicator, this_site_arg>& operator[](std::size_t idx)
        {
            HPX_CONTRACT_ASSERT(idx < communicators.size());
            return communicators[idx];
        }
        hpx::tuple<communicator, this_site_arg> const& operator[](
            std::size_t idx) const
        {
            HPX_CONTRACT_ASSERT(idx < communicators.size());
            return communicators[idx];
        }

        communicator& get(std::size_t idx)
        {
            HPX_CONTRACT_ASSERT(idx < communicators.size());
            return hpx::get<0>(communicators[idx]);
        }
        communicator const& get(std::size_t idx) const
        {
            HPX_CONTRACT_ASSERT(idx < communicators.size());
            return hpx::get<0>(communicators[idx]);
        }

        [[nodiscard]] this_site_arg site(std::size_t idx) const
        {
            HPX_CONTRACT_ASSERT(idx < communicators.size());
            return hpx::get<1>(communicators[idx]);
        }

        [[nodiscard]] std::size_t size() const
        {
            return communicators.size();
        }

        [[nodiscard]] HPX_EXPORT bool valid() const noexcept;

        communicator const& back() const
        {
            HPX_CONTRACT_ASSERT(!communicators.empty());
            return hpx::get<0>(communicators.back());
        }

        [[nodiscard]] this_site_arg last_site() const
        {
            HPX_CONTRACT_ASSERT(!communicators.empty());
            return hpx::get<1>(communicators.back());
        }

        [[nodiscard]] constexpr arity_arg get_arity() const noexcept
        {
            return arity;
        }

        [[nodiscard]] constexpr root_site_arg get_root_site() const noexcept
        {
            return root_site;
        }

        [[nodiscard]] HPX_EXPORT
            hpx::tuple<num_sites_arg, this_site_arg, root_site_arg>
            get_info_ex() const noexcept;

        [[nodiscard]] HPX_EXPORT hpx::tuple<num_sites_arg, this_site_arg>
        get_info() const noexcept;

    private:
        std::vector<hpx::tuple<communicator, this_site_arg>> communicators;
        num_sites_arg num_sites;
        this_site_arg this_site;
        root_site_arg root_site;
        arity_arg arity;
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename T>
    struct is_communicator
      : hpx::meta::one_of<T, communicator, hierarchical_communicator>
    {
    };

    HPX_CXX_EXPORT template <typename T>
    inline constexpr bool is_communicator_v = is_communicator<T>::value;

    namespace detail {

        // The continuation of an unresolved client runs in the thread that
        // resolves it, which can be another site inside AGAS' symbol namespace
        // bind. The request may suspend that thread before the site issued its
        // own part of the collective, so run it on a new thread instead.
        HPX_CXX_EXPORT template <typename F>
        auto then_on_communicator(communicator const& fid, F&& f)
        {
            if (!fid.is_ready())
            {
                return fid.then(hpx::launch::async, HPX_FORWARD(F, f));
            }
            return fid.then(hpx::launch::sync, HPX_FORWARD(F, f));
        }
    }    // namespace detail
}    // namespace hpx::collectives

#endif    // DOXYGEN
