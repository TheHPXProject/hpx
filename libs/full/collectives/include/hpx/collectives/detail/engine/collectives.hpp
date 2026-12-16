//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/collectives/config/defines.hpp>

#include <hpx/collectives/argument_types.hpp>
#include <hpx/collectives/detail/engine/engine.hpp>
#include <hpx/collectives/detail/engine/fwd.hpp>
#include <hpx/collectives/detail/engine/mailbox.hpp>
#include <hpx/collectives/detail/engine/message.hpp>
#include <hpx/collectives/detail/engine/op_state.hpp>
#include <hpx/collectives/detail/engine/schedule.hpp>
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
#include <hpx/collectives/detail/engine/shm_broadcast_ops.hpp>
#include <hpx/collectives/detail/engine/shm_exchange_ops.hpp>
#include <hpx/collectives/detail/engine/shm_gather_ops.hpp>
#include <hpx/collectives/detail/engine/shm_reduce_ops.hpp>
#include <hpx/collectives/detail/engine/shm_scan_ops.hpp>
#endif
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <concepts>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::collectives::detail::engine {

    namespace detail {

        enum class site_role : std::uint8_t
        {
            any = 0,
            root_only = 1,
            non_root_only = 2
        };

        /// Validate engine state, logical site identity, and root role, then
        /// resolve the operation's generation before dispatching.
        inline std::uint64_t validate_and_resolve(
            std::shared_ptr<collective_engine> const& eng,
            this_site_arg this_site, generation_arg generation, site_role role,
            char const* op_name)
        {
            if (!eng)
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status, op_name,
                    "the collective engine is not valid");
            }

            if (eng->num_sites() == 0 || eng->this_site() >= eng->num_sites() ||
                eng->root_site() >= eng->num_sites())
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status, op_name,
                    "the collective engine has invalid site metadata");
            }

            if (!this_site.is_default() &&
                static_cast<std::size_t>(this_site) !=
                    static_cast<std::size_t>(eng->this_site()))
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter, op_name,
                    "this_site does not match the communicator site");
            }

            if (role == site_role::root_only &&
                eng->this_site() != eng->root_site())
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter, op_name,
                    "root collective operation must be called on the root "
                    "site");
            }

            if (role == site_role::non_root_only &&
                eng->this_site() == eng->root_site())
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter, op_name,
                    "non-root collective operation must not be called on the "
                    "root site");
            }

            return eng->resolve_generation(generation, op_name);
        }

        /// Defer collective dispatch until lazy engine setup completes, with a
        /// direct call once setup is already ready.
        template <typename Result, typename Fn>
        hpx::future<Result> with_ready_engine(
            std::shared_ptr<collective_engine> eng, Fn&& fn)
        {
            if (eng->is_setup_ready())
            {
                return HPX_FORWARD(Fn, fn)(HPX_MOVE(eng));
            }

            auto sf = eng->ensure_setup_async();
            return sf.then(hpx::launch::sync,
                [eng = HPX_MOVE(eng), fn = HPX_FORWARD(Fn, fn)](
                    hpx::shared_future<void>&& f) mutable
                    -> hpx::future<Result> {
                    f.get();
                    return HPX_MOVE(fn)(HPX_MOVE(eng));
                });
        }

        /// Send error notifications to every downstream send peer in \a prog so
        /// peers fail promptly if local setup throws after claiming \a gen.
        inline void poison_flat_peers(collective_engine const& eng,
            program const& prog, std::uint64_t gen, op_kind kind,
            std::string const& error_msg) noexcept
        {
            try
            {
                std::vector<std::uint32_t> peers;
                for (auto const& s : prog.rounds)
                {
                    for (std::uint32_t const peer : s.send_to)
                    {
                        if (peer != prog.this_site && peer < eng.num_sites())
                        {
                            peers.push_back(peer);
                        }
                    }
                }
                std::sort(peers.begin(), peers.end());
                peers.erase(
                    std::unique(peers.begin(), peers.end()), peers.end());

                for (std::uint32_t const peer : peers)
                {
                    try
                    {
                        msg_header header{};
                        header.comm = eng.key();
                        header.generation = gen;
                        header.round = 0;
                        header.sender = prog.this_site;
                        header.dest_site = peer;
                        header.kind = kind;
                        header.phase = msg_phase::mailbox;
                        header.flags = msg_flags::error;
                        header.reserved = 0;
                        post_error_message(
                            eng.locality_of_site(peer), header, error_msg);
                    }
                    catch (...)
                    {
                        // Continue poisoning remaining peers.
                        HPX_UNUSED(0);
                    }
                }
            }
            catch (...)
            {
                HPX_UNUSED(0);
            }
        }
    }    // namespace detail

    // Each operation owns its handle until completion. The trailing arguments
    // are the resolved logical site and the caller's generation, in that order.
    // Root roles use the engine's fixed communicator root.

    /// Reduce contributions and return the result at every site.
    HPX_CXX_EXPORT template <typename T, typename F>
    hpx::future<std::decay_t<T>> all_reduce(
        std::shared_ptr<collective_engine> eng, T&& val, F&& op,
        this_site_arg this_site, generation_arg generation)
    {
        using value_t = std::decay_t<T>;
        try
        {
            std::uint64_t const gen =
                detail::validate_and_resolve(eng, this_site, generation,
                    detail::site_role::any, "engine::all_reduce");

            if (eng->num_sites() == 1)
            {
                return hpx::make_ready_future<value_t>(HPX_FORWARD(T, val));
            }

            return detail::with_ready_engine<value_t>(HPX_MOVE(eng),
                [local_val = value_t(HPX_FORWARD(T, val)),
                    local_op = HPX_FORWARD(F, op),
                    gen](std::shared_ptr<collective_engine> ready_eng) mutable
                    -> hpx::future<value_t> {
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
                    if constexpr (is_shm_eligible_v<value_t>)
                    {
                        if (ready_eng->has_shm() &&
                            ready_eng->shm_nodes_contiguous())
                        {
                            return shm::all_reduce(HPX_MOVE(ready_eng),
                                HPX_MOVE(local_val), HPX_MOVE(local_op), gen);
                        }
                    }
#endif

                    auto prog = ready_eng->program_for(op_kind::all_reduce);
                    return execute_flat_value<value_t>(HPX_MOVE(ready_eng),
                        HPX_MOVE(prog), gen, op_kind::all_reduce,
                        std::optional<value_t>(
                            std::in_place, HPX_MOVE(local_val)),
                        make_reducer<value_t>(HPX_MOVE(local_op)));
                });
        }
        catch (...)
        {
            return hpx::make_exceptional_future<value_t>(
                std::current_exception());
        }
    }

    /// Gather contributions and fold them at the root.
    HPX_CXX_EXPORT template <typename T, typename F>
    hpx::future<std::decay_t<T>> reduce_here(
        std::shared_ptr<collective_engine> eng, T&& val, F&& op,
        this_site_arg this_site, generation_arg generation)
    {
        using value_t = std::decay_t<T>;
        try
        {
            std::uint64_t const gen =
                detail::validate_and_resolve(eng, this_site, generation,
                    detail::site_role::root_only, "engine::reduce_here");

            if (eng->num_sites() == 1)
            {
                return hpx::make_ready_future<value_t>(HPX_FORWARD(T, val));
            }

            return detail::with_ready_engine<value_t>(HPX_MOVE(eng),
                [local_val = value_t(HPX_FORWARD(T, val)),
                    local_op = HPX_FORWARD(F, op),
                    gen](std::shared_ptr<collective_engine> ready_eng) mutable
                    -> hpx::future<value_t> {
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
                    if constexpr (is_shm_bitwise_scalar_v<value_t>)
                    {
                        if (ready_eng->has_shm())
                        {
                            return shm::reduce_here(HPX_MOVE(ready_eng),
                                HPX_MOVE(local_val), HPX_MOVE(local_op), gen);
                        }
                    }
#endif

                    auto prog = ready_eng->program_for(op_kind::reduce);
                    return execute_flat_parts<value_t>(HPX_MOVE(ready_eng),
                        HPX_MOVE(prog), gen, op_kind::reduce,
                        std::optional<value_t>(
                            std::in_place, HPX_MOVE(local_val)))
                        .then(hpx::launch::sync,
                            [local_op = HPX_MOVE(local_op)](
                                hpx::future<std::vector<value_t>>&& f) mutable
                                -> value_t {
                                std::vector<value_t> parts = f.get();
                                if (parts.empty())
                                {
                                    HPX_THROW_EXCEPTION(
                                        hpx::error::invalid_status,
                                        "engine::reduce_here",
                                        "reduce completed without "
                                        "contributions");
                                }
                                std::optional<value_t> acc(std::in_place,
                                    take_vector_element(parts, 0));
                                auto invoke_fold =
                                    [&](value_t& lhs, value_t& rhs) -> value_t {
                                    using op_t = std::decay_t<F>;
                                    if constexpr (std::is_invocable_v<op_t&,
                                                      value_t&&, value_t&&>)
                                    {
                                        return HPX_INVOKE(local_op,
                                            HPX_MOVE(lhs), HPX_MOVE(rhs));
                                    }
                                    else if constexpr (std::is_invocable_v<
                                                           op_t&, value_t&,
                                                           value_t&>)
                                    {
                                        return HPX_INVOKE(local_op, lhs, rhs);
                                    }
                                    else if constexpr (std::is_invocable_v<
                                                           op_t&, value_t&,
                                                           value_t&&>)
                                    {
                                        return HPX_INVOKE(
                                            local_op, lhs, HPX_MOVE(rhs));
                                    }
                                    else
                                    {
                                        return HPX_INVOKE(
                                            local_op, HPX_MOVE(lhs), rhs);
                                    }
                                };
                                for (std::size_t i = 1; i < parts.size(); ++i)
                                {
                                    value_t elem =
                                        take_vector_element(parts, i);
                                    value_t next = invoke_fold(*acc, elem);
                                    if constexpr (std::is_move_assignable_v<
                                                      value_t>)
                                    {
                                        *acc = HPX_MOVE(next);
                                    }
                                    else
                                    {
                                        acc.emplace(HPX_MOVE(next));
                                    }
                                }
                                return HPX_MOVE(*acc);
                            });
                });
        }
        catch (...)
        {
            return hpx::make_exceptional_future<value_t>(
                std::current_exception());
        }
    }

    /// Send a contribution without supplying a reduction operator.
    HPX_CXX_EXPORT template <typename T>
    hpx::future<void> reduce_there(std::shared_ptr<collective_engine> eng,
        T&& val, this_site_arg this_site, generation_arg generation)
    {
        using value_t = std::decay_t<T>;
        try
        {
            std::uint64_t const gen =
                detail::validate_and_resolve(eng, this_site, generation,
                    detail::site_role::non_root_only, "engine::reduce_there");

            return detail::with_ready_engine<void>(HPX_MOVE(eng),
                [local_val = value_t(HPX_FORWARD(T, val)), gen](
                    std::shared_ptr<collective_engine> ready_eng) mutable
                    -> hpx::future<void> {
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
                    if constexpr (is_shm_bitwise_scalar_v<value_t>)
                    {
                        if (ready_eng->has_shm())
                        {
                            return shm::reduce_there(
                                HPX_MOVE(ready_eng), HPX_MOVE(local_val), gen);
                        }
                    }
#endif

                    auto prog = ready_eng->program_for(op_kind::reduce);
                    return execute_flat_void<value_t>(HPX_MOVE(ready_eng),
                        HPX_MOVE(prog), gen, op_kind::reduce,
                        std::optional<value_t>(
                            std::in_place, HPX_MOVE(local_val)));
                });
        }
        catch (...)
        {
            return hpx::make_exceptional_future<void>(std::current_exception());
        }
    }

    /// Publish the root value and return it locally.
    HPX_CXX_EXPORT template <typename T>
    hpx::future<std::decay_t<T>> broadcast_to(
        std::shared_ptr<collective_engine> eng, T&& val,
        this_site_arg this_site, generation_arg generation)
    {
        using value_t = std::decay_t<T>;
        try
        {
            std::uint64_t const gen =
                detail::validate_and_resolve(eng, this_site, generation,
                    detail::site_role::root_only, "engine::broadcast_to");

            if (eng->num_sites() == 1)
            {
                return hpx::make_ready_future<value_t>(HPX_FORWARD(T, val));
            }

            return detail::with_ready_engine<value_t>(HPX_MOVE(eng),
                [local_val = value_t(HPX_FORWARD(T, val)), gen](
                    std::shared_ptr<collective_engine> ready_eng) mutable
                    -> hpx::future<value_t> {
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
                    if constexpr (is_shm_eligible_v<value_t>)
                    {
                        if (ready_eng->has_shm())
                        {
                            return shm::broadcast_to(
                                HPX_MOVE(ready_eng), HPX_MOVE(local_val), gen);
                        }
                    }
#endif

                    auto prog = ready_eng->program_for(op_kind::broadcast);
                    return execute_flat_value<value_t>(HPX_MOVE(ready_eng),
                        HPX_MOVE(prog), gen, op_kind::broadcast,
                        std::optional<value_t>(
                            std::in_place, HPX_MOVE(local_val)));
                });
        }
        catch (...)
        {
            return hpx::make_exceptional_future<value_t>(
                std::current_exception());
        }
    }

    /// Receive the value published by the root.
    HPX_CXX_EXPORT template <typename T>
    hpx::future<T> broadcast_from(std::shared_ptr<collective_engine> eng,
        this_site_arg this_site, generation_arg generation)
    {
        try
        {
            std::uint64_t const gen =
                detail::validate_and_resolve(eng, this_site, generation,
                    detail::site_role::non_root_only, "engine::broadcast_from");

            return detail::with_ready_engine<T>(HPX_MOVE(eng),
                [gen](std::shared_ptr<collective_engine> ready_eng)
                    -> hpx::future<T> {
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
                    if constexpr (is_shm_eligible_v<T>)
                    {
                        if (ready_eng->has_shm())
                        {
                            return shm::broadcast_from<T>(
                                HPX_MOVE(ready_eng), gen);
                        }
                    }
#endif

                    auto prog = ready_eng->program_for(op_kind::broadcast);
                    return execute_flat_value<T>(HPX_MOVE(ready_eng),
                        HPX_MOVE(prog), gen, op_kind::broadcast,
                        std::optional<T>{});
                });
        }
        catch (...)
        {
            return hpx::make_exceptional_future<T>(std::current_exception());
        }
    }

    /// Collect contributions in logical site order at the root.
    HPX_CXX_EXPORT template <typename T>
    hpx::future<std::vector<std::decay_t<T>>> gather_here(
        std::shared_ptr<collective_engine> eng, T&& val,
        this_site_arg this_site, generation_arg generation)
    {
        using value_t = std::decay_t<T>;
        try
        {
            std::uint64_t const gen =
                detail::validate_and_resolve(eng, this_site, generation,
                    detail::site_role::root_only, "engine::gather_here");

            if (eng->num_sites() == 1)
            {
                std::vector<value_t> out;
                out.emplace_back(HPX_FORWARD(T, val));
                return hpx::make_ready_future(HPX_MOVE(out));
            }

            return detail::with_ready_engine<std::vector<value_t>>(
                HPX_MOVE(eng),
                [local_val = value_t(HPX_FORWARD(T, val)), gen](
                    std::shared_ptr<collective_engine> ready_eng) mutable
                    -> hpx::future<std::vector<value_t>> {
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
                    if constexpr (is_shm_bitwise_scalar_v<value_t>)
                    {
                        if (ready_eng->has_shm())
                        {
                            return shm::gather_here(
                                HPX_MOVE(ready_eng), HPX_MOVE(local_val), gen);
                        }
                    }
#endif

                    auto prog = ready_eng->program_for(op_kind::gather);
                    return execute_flat_parts<value_t>(HPX_MOVE(ready_eng),
                        HPX_MOVE(prog), gen, op_kind::gather,
                        std::optional<value_t>(
                            std::in_place, HPX_MOVE(local_val)));
                });
        }
        catch (...)
        {
            return hpx::make_exceptional_future<std::vector<value_t>>(
                std::current_exception());
        }
    }

    /// Contribute one value to the root.
    HPX_CXX_EXPORT template <typename T>
    hpx::future<void> gather_there(std::shared_ptr<collective_engine> eng,
        T&& val, this_site_arg this_site, generation_arg generation)
    {
        using value_t = std::decay_t<T>;
        try
        {
            std::uint64_t const gen =
                detail::validate_and_resolve(eng, this_site, generation,
                    detail::site_role::non_root_only, "engine::gather_there");

            return detail::with_ready_engine<void>(HPX_MOVE(eng),
                [local_val = value_t(HPX_FORWARD(T, val)), gen](
                    std::shared_ptr<collective_engine> ready_eng) mutable
                    -> hpx::future<void> {
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
                    if constexpr (is_shm_bitwise_scalar_v<value_t>)
                    {
                        if (ready_eng->has_shm())
                        {
                            return shm::gather_there(
                                HPX_MOVE(ready_eng), HPX_MOVE(local_val), gen);
                        }
                    }
#endif

                    auto prog = ready_eng->program_for(op_kind::gather);
                    return execute_flat_void<value_t>(HPX_MOVE(ready_eng),
                        HPX_MOVE(prog), gen, op_kind::gather,
                        std::optional<value_t>(
                            std::in_place, HPX_MOVE(local_val)));
                });
        }
        catch (...)
        {
            return hpx::make_exceptional_future<void>(std::current_exception());
        }
    }

    /// Collect contributions in site order at every site.
    HPX_CXX_EXPORT template <typename T>
    hpx::future<std::vector<std::decay_t<T>>> all_gather(
        std::shared_ptr<collective_engine> eng, T&& val,
        this_site_arg this_site, generation_arg generation)
    {
        using value_t = std::decay_t<T>;
        try
        {
            std::uint64_t const gen =
                detail::validate_and_resolve(eng, this_site, generation,
                    detail::site_role::any, "engine::all_gather");

            if (eng->num_sites() == 1)
            {
                std::vector<value_t> out;
                out.emplace_back(HPX_FORWARD(T, val));
                return hpx::make_ready_future(HPX_MOVE(out));
            }

            return detail::with_ready_engine<std::vector<value_t>>(
                HPX_MOVE(eng),
                [local_val = value_t(HPX_FORWARD(T, val)), gen](
                    std::shared_ptr<collective_engine> ready_eng) mutable
                    -> hpx::future<std::vector<value_t>> {
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
                    if constexpr (is_shm_bitwise_scalar_v<value_t>)
                    {
                        if (ready_eng->has_shm())
                        {
                            return shm::all_gather(
                                HPX_MOVE(ready_eng), HPX_MOVE(local_val), gen);
                        }
                    }
#endif

                    auto prog = ready_eng->program_for(op_kind::all_gather);
                    return execute_flat_parts<value_t>(HPX_MOVE(ready_eng),
                        HPX_MOVE(prog), gen, op_kind::all_gather,
                        std::optional<value_t>(
                            std::in_place, HPX_MOVE(local_val)));
                });
        }
        catch (...)
        {
            return hpx::make_exceptional_future<std::vector<value_t>>(
                std::current_exception());
        }
    }

    /// Distribute one element per site and return the root element.
    HPX_CXX_EXPORT template <typename T>
    hpx::future<T> scatter_to(std::shared_ptr<collective_engine> eng,
        std::vector<T>&& vals, this_site_arg this_site,
        generation_arg generation)
    {
        try
        {
            std::uint64_t const gen =
                detail::validate_and_resolve(eng, this_site, generation,
                    detail::site_role::root_only, "engine::scatter_to");

            if (eng->num_sites() == 1)
            {
                if (vals.size() != 1)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "engine::scatter_to",
                        "the number of values to scatter must be equal to the "
                        "number of participating sites");
                }
                return hpx::make_ready_future<T>(take_vector_element(vals, 0));
            }

            return detail::with_ready_engine<T>(HPX_MOVE(eng),
                [local_vals = HPX_MOVE(vals), gen](
                    std::shared_ptr<collective_engine> ready_eng) mutable
                    -> hpx::future<T> {
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
                    if constexpr (is_shm_bitwise_scalar_v<T>)
                    {
                        if (ready_eng->has_shm())
                        {
                            return shm::scatter_to(
                                HPX_MOVE(ready_eng), HPX_MOVE(local_vals), gen);
                        }
                    }
#endif

                    auto prog = ready_eng->program_for(op_kind::scatter);
                    return execute_flat_value<T>(HPX_MOVE(ready_eng),
                        HPX_MOVE(prog), gen, op_kind::scatter,
                        std::optional<T>{}, {}, HPX_MOVE(local_vals), true);
                });
        }
        catch (...)
        {
            return hpx::make_exceptional_future<T>(std::current_exception());
        }
    }

    /// Receive the element addressed to this site.
    HPX_CXX_EXPORT template <typename T>
    hpx::future<T> scatter_from(std::shared_ptr<collective_engine> eng,
        this_site_arg this_site, generation_arg generation)
    {
        try
        {
            std::uint64_t const gen =
                detail::validate_and_resolve(eng, this_site, generation,
                    detail::site_role::non_root_only, "engine::scatter_from");

            return detail::with_ready_engine<T>(HPX_MOVE(eng),
                [gen](std::shared_ptr<collective_engine> ready_eng)
                    -> hpx::future<T> {
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
                    if constexpr (is_shm_bitwise_scalar_v<T>)
                    {
                        if (ready_eng->has_shm())
                        {
                            return shm::scatter_from<T>(
                                HPX_MOVE(ready_eng), gen);
                        }
                    }
#endif

                    auto prog = ready_eng->program_for(op_kind::scatter);
                    return execute_flat_value<T>(HPX_MOVE(ready_eng),
                        HPX_MOVE(prog), gen, op_kind::scatter,
                        std::optional<T>{});
                });
        }
        catch (...)
        {
            return hpx::make_exceptional_future<T>(std::current_exception());
        }
    }

    /// Exchange one element per destination and return in sender order.
    HPX_CXX_EXPORT template <typename T>
    hpx::future<std::vector<T>> all_to_all(
        std::shared_ptr<collective_engine> eng, std::vector<T>&& vals,
        this_site_arg this_site, generation_arg generation)
    {
        try
        {
            std::uint64_t const gen =
                detail::validate_and_resolve(eng, this_site, generation,
                    detail::site_role::any, "engine::all_to_all");

            if (eng->num_sites() == 1)
            {
                if (vals.size() != 1)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "engine::all_to_all",
                        "the number of values for all_to_all must be equal to "
                        "the number of participating sites");
                }
                return hpx::make_ready_future<std::vector<T>>(HPX_MOVE(vals));
            }

            return detail::with_ready_engine<std::vector<T>>(HPX_MOVE(eng),
                [local_vals = HPX_MOVE(vals), gen](
                    std::shared_ptr<collective_engine> ready_eng) mutable
                    -> hpx::future<std::vector<T>> {
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
                    if constexpr (is_shm_bitwise_scalar_v<T>)
                    {
                        if (ready_eng->has_shm())
                        {
                            return shm::all_to_all(
                                HPX_MOVE(ready_eng), HPX_MOVE(local_vals), gen);
                        }
                    }
#endif

                    auto prog = ready_eng->program_for(op_kind::all_to_all);
                    return execute_flat_parts<T>(HPX_MOVE(ready_eng),
                        HPX_MOVE(prog), gen, op_kind::all_to_all,
                        std::optional<T>{}, HPX_MOVE(local_vals), true);
                });
        }
        catch (...)
        {
            return hpx::make_exceptional_future<std::vector<T>>(
                std::current_exception());
        }
    }

    /// Compute the ordered prefix through this site.
    HPX_CXX_EXPORT template <typename T, typename F>
    hpx::future<std::decay_t<T>> inclusive_scan(
        std::shared_ptr<collective_engine> eng, T&& val, F&& op,
        this_site_arg this_site, generation_arg generation)
    {
        using value_t = std::decay_t<T>;
        try
        {
            std::uint64_t const gen =
                detail::validate_and_resolve(eng, this_site, generation,
                    detail::site_role::any, "engine::inclusive_scan");

            if (eng->num_sites() == 1)
            {
                return hpx::make_ready_future<value_t>(HPX_FORWARD(T, val));
            }

            return detail::with_ready_engine<value_t>(HPX_MOVE(eng),
                [local_val = value_t(HPX_FORWARD(T, val)),
                    local_op = HPX_FORWARD(F, op),
                    gen](std::shared_ptr<collective_engine> ready_eng) mutable
                    -> hpx::future<value_t> {
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
                    if constexpr (is_shm_eligible_v<value_t>)
                    {
                        if (ready_eng->has_shm() &&
                            ready_eng->shm_nodes_contiguous())
                        {
                            return shm::inclusive_scan(HPX_MOVE(ready_eng),
                                HPX_MOVE(local_val), HPX_MOVE(local_op), gen);
                        }
                    }
#endif

                    auto prog = ready_eng->program_for(op_kind::inclusive_scan);
                    return execute_flat_value<value_t>(HPX_MOVE(ready_eng),
                        HPX_MOVE(prog), gen, op_kind::inclusive_scan,
                        std::optional<value_t>(
                            std::in_place, HPX_MOVE(local_val)),
                        make_reducer<value_t>(HPX_MOVE(local_op)));
                });
        }
        catch (...)
        {
            return hpx::make_exceptional_future<value_t>(
                std::current_exception());
        }
    }

    /// Exclude this site and return a default value at site zero.
    HPX_CXX_EXPORT template <typename T, typename F>
        requires(std::default_initializable<std::decay_t<T>>)
    hpx::future<std::decay_t<T>> exclusive_scan(
        std::shared_ptr<collective_engine> eng, T&& val, F&& op,
        this_site_arg this_site, generation_arg generation)
    {
        using value_t = std::decay_t<T>;
        try
        {
            std::uint64_t const gen =
                detail::validate_and_resolve(eng, this_site, generation,
                    detail::site_role::any, "engine::exclusive_scan");

            if (eng->num_sites() == 1)
            {
                return hpx::make_ready_future<value_t>(value_t{});
            }

            return detail::with_ready_engine<value_t>(HPX_MOVE(eng),
                [local_val = value_t(HPX_FORWARD(T, val)),
                    local_op = HPX_FORWARD(F, op),
                    gen](std::shared_ptr<collective_engine> ready_eng) mutable
                    -> hpx::future<value_t> {
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
                    if constexpr (is_shm_eligible_v<value_t>)
                    {
                        if (ready_eng->has_shm() &&
                            ready_eng->shm_nodes_contiguous())
                        {
                            return shm::exclusive_scan(HPX_MOVE(ready_eng),
                                HPX_MOVE(local_val), HPX_MOVE(local_op), gen);
                        }
                    }
#endif

                    auto prog = ready_eng->program_for(op_kind::exclusive_scan);
                    if (ready_eng->this_site() == 0)
                    {
                        return execute_flat_void<value_t>(HPX_MOVE(ready_eng),
                            HPX_MOVE(prog), gen, op_kind::exclusive_scan,
                            std::optional<value_t>(
                                std::in_place, HPX_MOVE(local_val)))
                            .then(hpx::launch::sync,
                                [](hpx::future<void>&& f) -> value_t {
                                    f.get();
                                    return value_t{};
                                });
                    }

                    return execute_flat_value<value_t>(HPX_MOVE(ready_eng),
                        HPX_MOVE(prog), gen, op_kind::exclusive_scan,
                        std::optional<value_t>(
                            std::in_place, HPX_MOVE(local_val)),
                        make_reducer<value_t>(HPX_MOVE(local_op)));
                });
        }
        catch (...)
        {
            return hpx::make_exceptional_future<value_t>(
                std::current_exception());
        }
    }

    /// Seed the ordered exclusive prefix with the initial value.
    HPX_CXX_EXPORT template <typename T, typename Init, typename F>
        requires(!std::same_as<this_site_arg, std::decay_t<F>> &&
            std::constructible_from<std::decay_t<T>, Init&&>)
    hpx::future<std::decay_t<T>> exclusive_scan_init(
        std::shared_ptr<collective_engine> eng, T&& val, Init&& init, F&& op,
        this_site_arg this_site, generation_arg generation)
    {
        using value_t = std::decay_t<T>;
        try
        {
            std::uint64_t const gen =
                detail::validate_and_resolve(eng, this_site, generation,
                    detail::site_role::any, "engine::exclusive_scan_init");

            if (eng->num_sites() == 1)
            {
                return hpx::make_ready_future<value_t>(
                    value_t(HPX_FORWARD(Init, init)));
            }

            return detail::with_ready_engine<value_t>(HPX_MOVE(eng),
                [local_val = value_t(HPX_FORWARD(T, val)),
                    init_val = value_t(HPX_FORWARD(Init, init)),
                    local_op = HPX_FORWARD(F, op),
                    gen](std::shared_ptr<collective_engine> ready_eng) mutable
                    -> hpx::future<value_t> {
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
                    if constexpr (is_shm_eligible_v<value_t>)
                    {
                        if (ready_eng->has_shm() &&
                            ready_eng->shm_nodes_contiguous())
                        {
                            return shm::exclusive_scan_init(HPX_MOVE(ready_eng),
                                HPX_MOVE(local_val), HPX_MOVE(init_val),
                                HPX_MOVE(local_op), gen);
                        }
                    }
#endif

                    auto prog = ready_eng->program_for(op_kind::exclusive_scan);
                    if (ready_eng->this_site() == 0)
                    {
                        std::optional<value_t> seeded;
                        try
                        {
                            using op_t = std::decay_t<F>;
                            if constexpr (std::is_invocable_v<op_t&,
                                              value_t const&, value_t&&>)
                            {
                                seeded.emplace(HPX_INVOKE(local_op,
                                    static_cast<value_t const&>(init_val),
                                    HPX_MOVE(local_val)));
                            }
                            else if constexpr (std::is_invocable_v<op_t&,
                                                   value_t const&, value_t&>)
                            {
                                seeded.emplace(HPX_INVOKE(local_op,
                                    static_cast<value_t const&>(init_val),
                                    local_val));
                            }
                            else if constexpr (std::is_copy_constructible_v<
                                                   value_t> &&
                                std::is_invocable_v<op_t&, value_t&&,
                                    value_t&&>)
                            {
                                seeded.emplace(HPX_INVOKE(local_op,
                                    value_t(init_val), HPX_MOVE(local_val)));
                            }
                            else if constexpr (std::is_copy_constructible_v<
                                                   value_t> &&
                                std::is_invocable_v<op_t&, value_t&, value_t&>)
                            {
                                value_t init_copy(init_val);
                                seeded.emplace(
                                    HPX_INVOKE(local_op, init_copy, local_val));
                            }
                            else if constexpr (std::is_copy_constructible_v<
                                                   value_t> &&
                                std::is_invocable_v<op_t&, value_t&, value_t&&>)
                            {
                                value_t init_copy(init_val);
                                seeded.emplace(HPX_INVOKE(
                                    local_op, init_copy, HPX_MOVE(local_val)));
                            }
                            else if constexpr (std::is_copy_constructible_v<
                                                   value_t> &&
                                std::is_invocable_v<op_t&, value_t&&, value_t&>)
                            {
                                seeded.emplace(HPX_INVOKE(
                                    local_op, value_t(init_val), local_val));
                            }
                            else if constexpr (std::is_invocable_v<op_t&,
                                                   value_t&, value_t&>)
                            {
                                seeded.emplace(
                                    HPX_INVOKE(local_op, init_val, local_val));
                            }
                            else if constexpr (std::is_invocable_v<op_t&,
                                                   value_t&, value_t&&>)
                            {
                                seeded.emplace(HPX_INVOKE(
                                    local_op, init_val, HPX_MOVE(local_val)));
                            }
                            else
                            {
                                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                                    "engine::exclusive_scan_init",
                                    "exclusive_scan_init operator requires a "
                                    "copyable initial value");
                            }
                        }
                        catch (...)
                        {
                            auto ep = std::current_exception();
                            detail::poison_flat_peers(*ready_eng, *prog, gen,
                                op_kind::exclusive_scan,
                                extract_error_message(ep));
                            return hpx::make_exceptional_future<value_t>(
                                HPX_MOVE(ep));
                        }

                        return execute_flat_void<value_t>(HPX_MOVE(ready_eng),
                            HPX_MOVE(prog), gen, op_kind::exclusive_scan,
                            HPX_MOVE(seeded))
                            .then(hpx::launch::sync,
                                [init_val = HPX_MOVE(init_val)](
                                    hpx::future<void>&& f) mutable -> value_t {
                                    f.get();
                                    return HPX_MOVE(init_val);
                                });
                    }

                    return execute_flat_value<value_t>(HPX_MOVE(ready_eng),
                        HPX_MOVE(prog), gen, op_kind::exclusive_scan,
                        std::optional<value_t>(
                            std::in_place, HPX_MOVE(local_val)),
                        make_reducer<value_t>(HPX_MOVE(local_op)));
                });
        }
        catch (...)
        {
            return hpx::make_exceptional_future<value_t>(
                std::current_exception());
        }
    }

    /// Complete once every participating site has arrived.
    HPX_CXX_EXPORT inline hpx::future<void> barrier(
        std::shared_ptr<collective_engine> eng, this_site_arg this_site,
        generation_arg generation)
    {
        try
        {
            std::uint64_t const gen =
                detail::validate_and_resolve(eng, this_site, generation,
                    detail::site_role::any, "engine::barrier");

            if (eng->num_sites() == 1)
            {
                return hpx::make_ready_future();
            }

            return detail::with_ready_engine<void>(HPX_MOVE(eng),
                [gen](std::shared_ptr<collective_engine> ready_eng)
                    -> hpx::future<void> {
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
                    if (ready_eng->has_shm())
                    {
                        return shm::barrier(HPX_MOVE(ready_eng), gen);
                    }
#endif

                    auto prog = ready_eng->program_for(op_kind::barrier);
                    return execute_flat_void<empty_payload>(HPX_MOVE(ready_eng),
                        HPX_MOVE(prog), gen, op_kind::barrier,
                        std::optional<empty_payload>(empty_payload{}));
                });
        }
        catch (...)
        {
            return hpx::make_exceptional_future<void>(std::current_exception());
        }
    }
}    // namespace hpx::collectives::detail::engine

#include <hpx/config/warnings_suffix.hpp>
