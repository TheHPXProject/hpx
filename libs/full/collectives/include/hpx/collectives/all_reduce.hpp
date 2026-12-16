//  Copyright (c) 2019-2026 Hartmut Kaiser
//  Copyright (c) 2026 Anshuman Agrawal
//  Copyright (c) 2026 Alexander Strack
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file all_reduce.hpp
/// \page hpx::collectives::all_reduce
/// \headerfile hpx/collectives.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)
// clang-format off
namespace hpx { namespace collectives {

    /// AllReduce a set of values from different call sites
    ///
    /// This function receives a set of values from all call sites operating on
    /// the given base name.
    ///
    /// \param  basename    The base name identifying the all_reduce operation
    /// \param  result      The value to transmit to all
    ///                     participating sites from this call site.
    /// \param  op          Reduction operation to apply to all values supplied
    ///                     from all participating sites
    /// \param  num_sites   The number of participating sites (default: all
    ///                     localities).
    /// \param  generation  The generational counter identifying the sequence
    ///                     number of the all_reduce operation performed on the
    ///                     given base name. This is optional and needs to be
    ///                     supplied only if the all_reduce operation on the
    ///                     given base name has to be performed more than once.
    ///                     The generation number (if given) must be a positive
    ///                     number greater than zero.
    /// \param this_site    The sequence number of this invocation (usually
    ///                     the locality id). This value is optional and
    ///                     defaults to whatever hpx::get_locality_id() returns.
    /// \param root_site    The site that is responsible for creating the
    ///                     all_reduce support object. This value is optional
    ///                     and defaults to '0' (zero).
    ///
    /// \returns    This function returns a future holding the result of
    ///             combining the values sent by all participating sites using
    ///             \a op. It will become ready once the all_reduce operation
    ///             has been completed.
    ///
    template <typename T, typename F>
    hpx::future<std::decay_t<T>> all_reduce(char const* basename, T&& result,
        F&& op, num_sites_arg num_sites = num_sites_arg(),
        this_site_arg this_site = this_site_arg(),
        generation_arg generation = generation_arg(),
        root_site_arg root_site = root_site_arg());

    /// AllReduce a set of values from different call sites
    ///
    /// This function receives a set of values from all call sites operating on
    /// the given base name.
    ///
    /// \param  comm        A communicator object returned from \a create_communicator
    /// \param  result      The value to transmit to all
    ///                     participating sites from this call site.
    /// \param  op          Reduction operation to apply to all values supplied
    ///                     from all participating sites
    /// \param  this_site   The sequence number of this invocation (usually
    ///                     the locality id). This value is optional and
    ///                     defaults to whatever hpx::get_locality_id() returns.
    /// \param  generation  The generational counter identifying the sequence
    ///                     number of the all_reduce operation performed on the
    ///                     given base name. This is optional and needs to be
    ///                     supplied only if the all_reduce operation on the
    ///                     given base name has to be performed more than once.
    ///                     The generation number (if given) must be a positive
    ///                     number greater than zero.
    ///
    /// \returns    This function returns a future holding the result of
    ///             combining the values sent by all participating sites using
    ///             \a op. It will become ready once the all_reduce operation
    ///             has been completed.
    ///
    template <typename T, typename F>
    hpx::future<std::decay_t<T>>
    all_reduce(communicator comm,
        T&& result, F&& op, this_site_arg this_site = this_site_arg(),
        generation_arg generation = generation_arg());

    /// AllReduce a set of values from different call sites
    ///
    /// This function receives a set of values from all call sites operating on
    /// the given base name.
    ///
    /// \param  comm        A communicator object returned from \a create_communicator
    /// \param  result      The value to transmit to all
    ///                     participating sites from this call site.
    /// \param  op          Reduction operation to apply to all values supplied
    ///                     from all participating sites
    /// \param  generation  The generational counter identifying the sequence
    ///                     number of the all_reduce operation performed on the
    ///                     given base name. This is optional and needs to be
    ///                     supplied only if the all_reduce operation on the
    ///                     given base name has to be performed more than once.
    ///                     The generation number (if given) must be a positive
    ///                     number greater than zero.
    /// \param  this_site   The sequence number of this invocation (usually
    ///                     the locality id). This value is optional and
    ///                     defaults to whatever hpx::get_locality_id() returns.
    ///
    /// \returns    This function returns a future holding the result of
    ///             combining the values sent by all participating sites using
    ///             \a op. It will become ready once the all_reduce operation
    ///             has been completed.
    ///
    template <typename T, typename F>
    hpx::future<std::decay_t<T>>
    all_reduce(communicator comm,
        T&& result, F&& op, generation_arg generation,
        this_site_arg this_site = this_site_arg());

    /// AllReduce a set of values from different call sites
    ///
    /// This function receives a set of values from all call sites operating on
    /// the given base name.
    ///
    /// \param  policy      The execution policy specifying synchronous execution.
    /// \param  basename    The base name identifying the all_reduce operation
    /// \param  result      The value to transmit to all
    ///                     participating sites from this call site.
    /// \param  op          Reduction operation to apply to all values supplied
    ///                     from all participating sites
    /// \param  num_sites   The number of participating sites (default: all
    ///                     localities).
    /// \param  this_site   The sequence number of this invocation (usually
    ///                     the locality id). This value is optional and
    ///                     defaults to whatever hpx::get_locality_id() returns.
    /// \param  generation  The generational counter identifying the sequence
    ///                     number of the all_reduce operation performed on the
    ///                     given base name. This is optional and needs to be
    ///                     supplied only if the all_reduce operation on the
    ///                     given base name has to be performed more than once.
    ///                     The generation number (if given) must be a positive
    ///                     number greater than zero.
    /// \param root_site   The site that is responsible for creating the
    ///                     all_reduce support object. This value is optional
    ///                     and defaults to '0' (zero).
    ///
    /// \returns    This function returns the result of combining the values
    ///             sent by all participating sites using \a op. This function
    ///             executes synchronously and directly returns the result.
    ///
    template <typename T, typename F>
    decltype(auto) all_reduce(hpx::launch::sync_policy policy,
        char const* basename, T&& result, F&& op,
        num_sites_arg num_sites = num_sites_arg(),
        this_site_arg this_site = this_site_arg(),
        generation_arg generation = generation_arg(),
        root_site_arg root_site = root_site_arg());

    /// AllReduce a set of values from different call sites
    ///
    /// This function receives a set of values from all call sites operating on
    /// the given base name.
    ///
    /// \param  policy      The execution policy specifying synchronous execution.
    /// \param  comm        A communicator object returned from \a create_communicator
    /// \param  result      The value to transmit to all
    ///                     participating sites from this call site.
    /// \param  op          Reduction operation to apply to all values supplied
    ///                     from all participating sites
    /// \param  this_site   The sequence number of this invocation (usually
    ///                     the locality id). This value is optional and
    ///                     defaults to whatever hpx::get_locality_id() returns.
    /// \param  generation  The generational counter identifying the sequence
    ///                     number of the all_reduce operation performed on the
    ///                     given base name. This is optional and needs to be
    ///                     supplied only if the all_reduce operation on the
    ///                     given base name has to be performed more than once.
    ///                     The generation number (if given) must be a positive
    ///                     number greater than zero.
    ///
    /// \returns    This function returns the result of combining the values
    ///             sent by all participating sites using \a op. This function
    ///             executes synchronously and directly returns the result.
    ///
    template <typename T, typename F>
    decltype(auto) all_reduce(hpx::launch::sync_policy policy,
        communicator comm, T&& result, F&& op,
        this_site_arg this_site = this_site_arg(),
        generation_arg generation = generation_arg());

    /// AllReduce a set of values from different call sites
    ///
    /// This function receives a set of values from all call sites operating on
    /// the given base name.
    ///
    /// \param  policy      The execution policy specifying synchronous execution.
    /// \param  comm        A communicator object returned from \a create_communicator
    /// \param  result      The value to transmit to all
    ///                     participating sites from this call site.
    /// \param  op          Reduction operation to apply to all values supplied
    ///                     from all participating sites
    /// \param  generation  The generational counter identifying the sequence
    ///                     number of the all_reduce operation performed on the
    ///                     given base name. This is optional and needs to be
    ///                     supplied only if the all_reduce operation on the
    ///                     given base name has to be performed more than once.
    ///                     The generation number (if given) must be a positive
    ///                     number greater than zero.
    /// \param  this_site   The sequence number of this invocation (usually
    ///                     the locality id). This value is optional and
    ///                     defaults to whatever hpx::get_locality_id() returns.
    ///
    /// \returns    This function returns the result of combining the values
    ///             sent by all participating sites using \a op. This function
    ///             executes synchronously and directly returns the result.
    ///
    template <typename T, typename F>
    std::decay_t<T> all_reduce(hpx::launch::sync_policy policy,
        communicator comm, T&& result, F&& op, generation_arg generation,
        this_site_arg this_site = this_site_arg());
}}    // namespace hpx::collectives

// clang-format on
#else

#include <hpx/config.hpp>

#include <hpx/assert.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/type_support.hpp>

#include <hpx/collectives/argument_types.hpp>
#include <hpx/collectives/broadcast.hpp>
#include <hpx/collectives/create_communicator.hpp>
#include <hpx/collectives/detail/engine/collectives.hpp>
#include <hpx/collectives/detail/hierarchical_helpers.hpp>
#include <hpx/collectives/reduce.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::traits {

    namespace communication {

        HPX_CXX_EXPORT struct all_reduce_tag;

        template <>
        struct communicator_data<all_reduce_tag>
        {
            HPX_EXPORT static char const* name() noexcept;
        };
    }    // namespace communication

    ///////////////////////////////////////////////////////////////////////////
    // support for all_reduce
    template <typename Communicator>
    struct communication_operation<Communicator, communication::all_reduce_tag>
    {
        template <typename Result, typename T, typename F>
        static Result get(Communicator& communicator, std::size_t which,
            std::size_t generation,
            hpx::collectives::detail::generation_mode num_generations, T&& t,
            F&& op)
        {
            return communicator.template handle_data<std::decay_t<T>>(
                communication::communicator_data<
                    communication::all_reduce_tag>::name(),
                which, generation,
                // step function (invoked for each get)
                [&t](auto& data, std::size_t which) {
                    data[which] = HPX_FORWARD(T, t);
                },
                // finalizer (invoked non-concurrently after all data has been
                // received)
                [op = HPX_FORWARD(F, op)](
                    auto& data, bool& data_available, std::size_t) mutable {
                    HPX_ASSERT(!data.empty());

                    if constexpr (!std::is_same_v<std::decay_t<T>, bool>)
                    {
                        if (!data_available && data.size() > 1)
                        {
                            // compute reduction result only once; the seed
                            // data[0] is excluded from the reduced range and
                            // can be moved into the fold
                            auto it = data.begin();
                            data[0] = hpx::reduce(++it, data.end(),
                                HPX_MOVE(data[0]), HPX_MOVE(op));
                            data_available = true;
                        }
                        return data[0];
                    }
                    else
                    {
                        if (!data_available && data.size() > 1)
                        {
                            // compute reduction result only once
                            auto it = data.begin();
                            data[0] = hpx::reduce(++it, data.end(),
                                static_cast<bool>(data[0]),
                                [&](auto lhs, auto rhs) {
                                    return op(static_cast<bool>(lhs),
                                        static_cast<bool>(rhs));
                                });
                            data_available = true;
                        }
                        return static_cast<bool>(data[0]);
                    }
                },
                num_generations);
        }
    };
}    // namespace hpx::traits

namespace hpx::collectives {

    ////////////////////////////////////////////////////////////////////////////
    namespace detail {

        // all_reduce plain values: detail entry point carrying the internal
        // generation step. The public overload forwards with single_step; the
        // hierarchical overload passes double_step where it collapses to a
        // single flat all_reduce.
        template <typename T, typename F>
        hpx::future<std::decay_t<T>> all_reduce(communicator fid,
            T&& local_result, F&& op, this_site_arg this_site,
            generation_arg const generation, generation_mode num_generations)
        {
            using arg_type = std::decay_t<T>;

            if (this_site.is_default())
            {
                this_site = agas::get_locality_id();
            }
            if (generation == 0)
            {
                return hpx::make_exceptional_future<arg_type>(HPX_GET_EXCEPTION(
                    hpx::error::bad_parameter, "hpx::collectives::all_reduce",
                    "the generation number shouldn't be zero"));
            }
            if (!fid.valid())
            {
                return hpx::make_exceptional_future<arg_type>(HPX_GET_EXCEPTION(
                    hpx::error::invalid_status, "hpx::collectives::all_reduce",
                    "the communicator is not valid"));
            }

            // Handle operation right away if there is only one value.
            if (auto [num_sites, comm_site] = fid.get_info(); num_sites == 1)
            {
                if (this_site != comm_site)
                {
                    return hpx::make_exceptional_future<arg_type>(
                        HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                            "hpx::collectives::all_reduce",
                            "the local site should be zero if only one site is "
                            "involved"));
                }

                return hpx::make_ready_future(HPX_FORWARD(T, local_result));
            }

            auto all_reduce_data =
                [local_result = HPX_FORWARD(T, local_result),
                    op = HPX_FORWARD(F, op), generation, num_generations,
                    this_site](
                    communicator&& c) mutable -> hpx::future<arg_type> {
                if (auto eng = detail::engine_of(c))
                {
                    auto result = detail::engine::all_reduce(HPX_MOVE(eng),
                        HPX_FORWARD(T, local_result), HPX_FORWARD(F, op),
                        this_site, generation);
                    if (!result.is_ready())
                    {
                        traits::detail::get_shared_state(result)
                            ->set_on_completed(
                                [client = HPX_MOVE(c)] { HPX_UNUSED(client); });
                    }
                    return result;
                }

                using func_type = std::decay_t<F>;
                using action_type =
                    communicator_server::communication_get_direct_action<
                        traits::communication::all_reduce_tag,
                        hpx::future<arg_type>, generation_mode, arg_type,
                        func_type>;

                // explicitly unwrap returned future
                hpx::future<arg_type> result =
                    hpx::async(action_type(), c, this_site, generation,
                        num_generations, HPX_MOVE(local_result), HPX_MOVE(op));

                if (!result.is_ready())
                {
                    // make sure id is kept alive as long as the returned future
                    traits::detail::get_shared_state(result)->set_on_completed(
                        [client = HPX_MOVE(c)] { HPX_UNUSED(client); });
                }

                return result;
            };

            return detail::then_on_communicator(fid, HPX_MOVE(all_reduce_data));
        }
    }    // namespace detail

    ////////////////////////////////////////////////////////////////////////////
    // all_reduce plain values
    HPX_CXX_EXPORT template <typename T, typename F>
    hpx::future<std::decay_t<T>> all_reduce(communicator fid, T&& local_result,
        F&& op, this_site_arg this_site = this_site_arg(),
        generation_arg const generation = generation_arg())
    {
        return detail::all_reduce(HPX_MOVE(fid), HPX_FORWARD(T, local_result),
            HPX_FORWARD(F, op), this_site, generation,
            detail::generation_mode::single_step);
    }

    HPX_CXX_EXPORT template <typename T, typename F>
    hpx::future<std::decay_t<T>> all_reduce(communicator fid, T&& local_result,
        F&& op, generation_arg const generation,
        this_site_arg const this_site = this_site_arg())
    {
        return all_reduce(HPX_MOVE(fid), HPX_FORWARD(T, local_result),
            HPX_FORWARD(F, op), this_site, generation);
    }

    HPX_CXX_EXPORT template <typename T, typename F>
    hpx::future<std::decay_t<T>> all_reduce(char const* basename,
        T&& local_result, F&& op,
        num_sites_arg const num_sites = num_sites_arg(),
        this_site_arg const this_site = this_site_arg(),
        generation_arg const generation = generation_arg(),
        root_site_arg const root_site = root_site_arg())
    {
        return all_reduce(detail::create_server_communicator(basename,
                              num_sites, this_site, generation, root_site),
            HPX_FORWARD(T, local_result), HPX_FORWARD(F, op), this_site);
    }

    ////////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename T, typename F>
    decltype(auto) all_reduce(hpx::launch::sync_policy, communicator fid,
        T&& local_result, F&& op,
        this_site_arg const this_site = this_site_arg(),
        generation_arg const generation = generation_arg())
    {
        return all_reduce(HPX_MOVE(fid), HPX_FORWARD(T, local_result),
            HPX_FORWARD(F, op), this_site, generation)
            .get();
    }

    HPX_CXX_EXPORT template <typename T, typename F>
    decltype(auto) all_reduce(hpx::launch::sync_policy, communicator fid,
        T&& local_result, F&& op, generation_arg const generation,
        this_site_arg const this_site = this_site_arg())
    {
        return all_reduce(HPX_MOVE(fid), HPX_FORWARD(T, local_result),
            HPX_FORWARD(F, op), this_site, generation)
            .get();
    }

    HPX_CXX_EXPORT template <typename T, typename F>
    decltype(auto) all_reduce(hpx::launch::sync_policy, char const* basename,
        T&& local_result, F&& op,
        num_sites_arg const num_sites = num_sites_arg(),
        this_site_arg this_site = this_site_arg(),
        generation_arg const generation = generation_arg(),
        root_site_arg const root_site = root_site_arg())
    {
        return all_reduce(detail::create_server_communicator(basename,
                              num_sites, this_site, generation, root_site),
            HPX_FORWARD(T, local_result), HPX_FORWARD(F, op), this_site)
            .get();
    }

    ////////////////////////////////////////////////////////////////////////////
    // Hierarchical all_reduce: reduce (bottom-up) + broadcast (top-down)
    // Uses 2k-1/2k generation mapping: user generation k maps to
    // internal generation 2k-1 (reduce phase) and 2k (broadcast phase)
    //
    // Every hierarchical collective advances each communicator by two
    // generations per call, so an instance may be shared freely across
    // collectives; see the note on create_hierarchical_communicator.
    HPX_CXX_EXPORT template <typename T, typename F>
    hpx::future<std::decay_t<T>> all_reduce(
        hierarchical_communicator const& communicators, T&& local_result,
        F&& op, this_site_arg this_site = this_site_arg(),
        generation_arg const generation = generation_arg(),
        root_site_arg root_site = root_site_arg())
    {
        using arg_type = std::decay_t<T>;

        if (generation.is_default() || generation == 0)
        {
            return hpx::make_exceptional_future<arg_type>(
                HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                    "hpx::collectives::all_reduce (hierarchical)",
                    "hierarchical all_reduce requires an explicit, positive "
                    "generation number for the 2k-1/2k internal mapping"));
        }

        if (!detail::is_valid_hierarchical_phase_generation(generation))
        {
            return hpx::make_exceptional_future<arg_type>(
                HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                    "hpx::collectives::all_reduce (hierarchical)",
                    "the generation number is too large for the internal "
                    "2k-1/2k generation mapping"));
        }

        if (this_site.is_default())
        {
            this_site = agas::get_locality_id();
        }

        if (auto const error =
                detail::validate_hierarchical_communicator(communicators,
                    this_site, "hpx::collectives::all_reduce (hierarchical)"))
        {
            return hpx::make_exceptional_future<arg_type>(error);
        }

        std::size_t const num_sites_val = hpx::get<0>(communicators.get_info());
        std::size_t const arity_val = communicators.get_arity();

        if (auto const error = detail::validate_hierarchical_root_site(
                communicators, root_site,
                "hpx::collectives::all_reduce (hierarchical)", "all_reduce"))
        {
            return hpx::make_exceptional_future<arg_type>(error);
        }

        auto const [reduce_gen, broadcast_gen] =
            detail::hierarchical_phase_generations(generation);

        // Flat fast path: when arity >= num_sites, the tree builder's leaf
        // condition (right - left < arity) fired at the root call and
        // produced a single flat communicator spanning all sites. The
        // reduce+broadcast decomposition then collapses to a single flat
        // all_reduce; dispatch directly to avoid the two separate gate
        // synchronizations, but still advance the gate by two (run at 2k-1,
        // double_step) so the flat instance stays shareable with
        // other collectives.
        if (arity_val >= num_sites_val)
        {
            HPX_ASSERT(communicators.size() == 1);
            return detail::all_reduce(communicators.get(0),
                HPX_FORWARD(T, local_result), HPX_FORWARD(F, op),
                communicators.site(0), reduce_gen,
                detail::generation_mode::double_step);
        }

        if (this_site == communicators.get_root_site())
        {
            // reduce phase advances each communicator by one (the broadcast
            // phase consumes 2k), so pass single_step.
            return detail::reduce_here(communicators,
                HPX_FORWARD(T, local_result), HPX_FORWARD(F, op), this_site,
                reduce_gen, detail::generation_mode::single_step)
                .then(hpx::launch::async,
                    [communicators, this_site, broadcast_gen](
                        hpx::future<arg_type>&& prev) {
                        // broadcast phase advances each communicator by one
                        // (the reduce phase already consumed 2k-1).
                        return detail::broadcast_to(communicators, prev.get(),
                            this_site, broadcast_gen,
                            detail::generation_mode::single_step);
                    });
        }
        else
        {
            return detail::reduce_there(communicators,
                HPX_FORWARD(T, local_result), HPX_FORWARD(F, op), this_site,
                reduce_gen, detail::generation_mode::single_step)
                .then(hpx::launch::async,
                    [communicators, this_site, broadcast_gen](
                        hpx::future<void>&& prev) {
                        prev.get();
                        return detail::broadcast_from<arg_type>(communicators,
                            this_site, broadcast_gen,
                            detail::generation_mode::single_step);
                    });
        }
    }

    // Sync version
    HPX_CXX_EXPORT template <typename T, typename F>
    std::decay_t<T> all_reduce(hpx::launch::sync_policy,
        hierarchical_communicator const& communicators, T&& local_result,
        F&& op, this_site_arg const this_site = this_site_arg(),
        generation_arg const generation = generation_arg(),
        root_site_arg root_site = root_site_arg())
    {
        return all_reduce(communicators, HPX_FORWARD(T, local_result),
            HPX_FORWARD(F, op), this_site, generation, root_site)
            .get();
    }
}    // namespace hpx::collectives

////////////////////////////////////////////////////////////////////////////////
#define HPX_REGISTER_ALLREDUCE_DECLARATION(...) /**/

////////////////////////////////////////////////////////////////////////////////
#define HPX_REGISTER_ALLREDUCE(...)             /**/

#endif    // DOXYGEN
