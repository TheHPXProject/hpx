//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/collectives/config/defines.hpp>

#include <hpx/collectives/detail/engine/engine.hpp>
#include <hpx/collectives/detail/engine/fwd.hpp>
#include <hpx/collectives/detail/engine/message.hpp>
#include <hpx/collectives/detail/engine/op_state.hpp>
#include <hpx/collectives/detail/engine/schedule.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::collectives::detail::engine {

    ///////////////////////////////////////////////////////////////////////////
    /// One incoming message or error delivered to an SHM overflow mailbox.
    HPX_CXX_EXPORT template <typename T>
    struct overflow_arrival
    {
        std::uint32_t sender = 0;
        bool is_error = false;
        std::string error_msg;
        std::optional<T> value;
    };

    /// Type-safe point-to-point overflow mailbox backed by the sharded
    /// registry for msg_phase::shm_up_overflow and shm_down_overflow.
    HPX_CXX_EXPORT template <typename T>
    class overflow_box final : public registry_entry
    {
    public:
        explicit overflow_box(registry_key const& key) noexcept
          : key_(key)
        {
        }

        [[nodiscard]] registry_entry_kind entry_kind() const noexcept override
        {
            return registry_entry_kind::overflow;
        }

        [[nodiscard]] std::type_info const* payload_type()
            const noexcept override
        {
            return &typeid(T);
        }

        /// Install a wakeup callback (e.g. calling notify_shm_op). Invoked
        /// outside mtx_ on every arrival and immediately if arrivals are
        /// already buffered.
        void set_wakeup(std::function<void()> cb)
        {
            std::function<void()> notify_cb;
            {
                std::lock_guard lock(mtx_);
                if (released_)
                {
                    return;
                }
                wakeup_ = HPX_MOVE(cb);
                if (!arrivals_.empty())
                {
                    notify_cb = wakeup_;
                }
            }
            invoke_wakeup(notify_cb);
        }

        /// Detach the wakeup callback safely outside mtx_.
        void clear_wakeup() noexcept
        {
            std::function<void()> old;
            {
                std::lock_guard lock(mtx_);
                old = HPX_MOVE(wakeup_);
                wakeup_ = nullptr;
            }
        }

        /// Lock-free atomic check suitable for shm_op_base::is_ready().
        [[nodiscard]] bool has_any() const noexcept
        {
            return has_any_.load(std::memory_order_acquire);
        }

        /// Lock-free atomic check for whether an error arrival is buffered.
        [[nodiscard]] bool has_error() const noexcept
        {
            return has_error_.load(std::memory_order_acquire);
        }

        /// Check whether an arrival from \a sender is currently buffered.
        [[nodiscard]] bool has_arrival(std::uint32_t sender) const noexcept
        {
            if (!has_any_.load(std::memory_order_acquire))
            {
                return false;
            }
            std::lock_guard lock(mtx_);
            for (auto const& item : arrivals_)
            {
                if (item.sender == sender)
                {
                    return true;
                }
            }
            return false;
        }

        /// Drain all buffered arrivals under lock.
        [[nodiscard]] std::vector<overflow_arrival<T>> take_all()
        {
            std::vector<overflow_arrival<T>> out;
            {
                std::lock_guard lock(mtx_);
                out.swap(arrivals_);
                has_any_.store(false, std::memory_order_release);
                has_error_.store(false, std::memory_order_release);
            }
            return out;
        }

        /// Detach wakeup, clear buffered arrivals, and erase/retire from the
        /// sharded registry.
        void release() noexcept
        {
            std::function<void()> old;
            {
                std::lock_guard lock(mtx_);
                released_ = true;
                old = HPX_MOVE(wakeup_);
                wakeup_ = nullptr;
                arrivals_.clear();
                has_any_.store(false, std::memory_order_release);
                has_error_.store(false, std::memory_order_release);
            }
            registry_release_entry(key_, this, /*retire=*/true);
        }

        void post(std::uint32_t sender, message_payload<T>&& payload) noexcept
        {
            std::function<void()> cb;
            try
            {
                overflow_arrival<T> item{};
                item.sender = sender;
                item.is_error = false;
                item.value.emplace(payload.take());

                std::lock_guard lock(mtx_);
                if (released_)
                {
                    return;
                }
                arrivals_.push_back(HPX_MOVE(item));
                has_any_.store(true, std::memory_order_release);
                cb = wakeup_;
            }
            catch (...)
            {
                deliver_error(
                    0, sender, extract_error_message(std::current_exception()));
                return;
            }
            invoke_wakeup(cb);
        }

        void seed_pending_error(std::uint32_t /*round*/, std::uint32_t sender,
            std::string error_msg) noexcept override
        {
            try
            {
                overflow_arrival<T> item{};
                item.sender = sender;
                item.is_error = true;
                item.error_msg = HPX_MOVE(error_msg);
                arrivals_.push_back(HPX_MOVE(item));
                has_error_.store(true, std::memory_order_release);
                has_any_.store(true, std::memory_order_release);
            }
            catch (...)
            {
                has_error_.store(true, std::memory_order_release);
                has_any_.store(true, std::memory_order_release);
            }
        }

        void deliver_error(std::uint32_t /*round*/, std::uint32_t sender,
            std::string error_msg) noexcept override
        {
            std::function<void()> cb;
            try
            {
                overflow_arrival<T> item{};
                item.sender = sender;
                item.is_error = true;
                item.error_msg = HPX_MOVE(error_msg);

                std::lock_guard lock(mtx_);
                if (released_)
                {
                    return;
                }
                arrivals_.push_back(HPX_MOVE(item));
                has_error_.store(true, std::memory_order_release);
                has_any_.store(true, std::memory_order_release);
                cb = wakeup_;
            }
            catch (...)
            {
                std::lock_guard lock(mtx_);
                if (released_)
                {
                    return;
                }
                has_error_.store(true, std::memory_order_release);
                has_any_.store(true, std::memory_order_release);
                cb = wakeup_;
            }
            invoke_wakeup(cb);
        }

    private:
        static void invoke_wakeup(std::function<void()> const& cb) noexcept
        {
            if (!cb)
            {
                return;
            }
            try
            {
                cb();
            }
            catch (...)
            {
                return;
            }
        }

        registry_key const key_;
        mutable hpx::spinlock mtx_;
        std::vector<overflow_arrival<T>> arrivals_;
        std::function<void()> wakeup_;
        bool released_ = false;
        std::atomic<bool> has_any_{false};
        std::atomic<bool> has_error_{false};
    };

    ///////////////////////////////////////////////////////////////////////////
    namespace detail {

        template <typename T>
        std::shared_ptr<registry_entry> make_op_entry(registry_key const& key)
        {
            return std::make_shared<op_state<T>>(key);
        }

        template <typename T>
        std::shared_ptr<registry_entry> make_overflow_entry(
            registry_key const& key)
        {
            return std::make_shared<overflow_box<T>>(key);
        }

        template <typename T, typename U>
        void store_reduced_value(std::optional<T>& acc, U&& result)
        {
            if constexpr (std::is_assignable_v<T&, U&&>)
            {
                if (acc.has_value())
                {
                    *acc = HPX_FORWARD(U, result);
                    return;
                }
            }
            acc.emplace(HPX_FORWARD(U, result));
        }
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    /// Direct parcel entry point for typed mailbox and overflow messages.
    HPX_CXX_EXPORT template <typename T>
    void deliver(msg_header header, message_payload<T> payload)
    {
        std::shared_ptr<registry_entry> acquired;
        try
        {
            if (header.is_error())
            {
                registry_deliver_error(header, "remote collective error");
                return;
            }

            registry_key const key = header.key();
            if (header.phase == msg_phase::shm_up_overflow ||
                header.phase == msg_phase::shm_down_overflow)
            {
                auto res =
                    registry_acquire_entry(key, registry_entry_kind::overflow,
                        &typeid(T), &detail::make_overflow_entry<T>);
                if (res.status == acquire_status::retired)
                {
                    return;
                }
                acquired = res.entry;
                if (res.status == acquire_status::type_mismatch)
                {
                    if (acquired)
                    {
                        acquired->deliver_error(header.round, header.sender,
                            "collective overflow payload type mismatch");
                    }
                    return;
                }
                auto box = std::static_pointer_cast<overflow_box<T>>(
                    HPX_MOVE(res.entry));
                box->post(header.sender, HPX_MOVE(payload));
                return;
            }

            auto res = registry_acquire_entry(key, registry_entry_kind::op,
                &typeid(T), &detail::make_op_entry<T>);
            if (res.status == acquire_status::retired)
            {
                return;
            }
            acquired = res.entry;
            if (res.status == acquire_status::type_mismatch)
            {
                if (acquired)
                {
                    std::uint32_t const err_sender =
                        (acquired->entry_kind() == registry_entry_kind::op) ?
                        (std::numeric_limits<std::uint32_t>::max)() :
                        header.sender;
                    acquired->deliver_error(header.round, err_sender,
                        "collective payload type mismatch");
                }
                return;
            }
            auto state =
                std::static_pointer_cast<op_state<T>>(HPX_MOVE(res.entry));
            state->post(header.round, header.sender, HPX_MOVE(payload));
        }
        catch (...)
        {
            auto msg = extract_error_message(std::current_exception());
            if (acquired)
            {
                std::uint32_t const err_sender =
                    (acquired->entry_kind() == registry_entry_kind::op) ?
                    (std::numeric_limits<std::uint32_t>::max)() :
                    header.sender;
                acquired->deliver_error(
                    header.round, err_sender, HPX_MOVE(msg));
            }
            else
            {
                msg_header local_hdr = header;
                if (local_hdr.phase != msg_phase::shm_up_overflow &&
                    local_hdr.phase != msg_phase::shm_down_overflow)
                {
                    local_hdr.sender =
                        (std::numeric_limits<std::uint32_t>::max)();
                }
                registry_deliver_error(local_hdr, HPX_MOVE(msg));
            }
        }
    }

    HPX_CXX_EXPORT template <typename T>
    struct deliver_action
      : hpx::actions::make_direct_action_t<void (*)(
                                               msg_header, message_payload<T>),
            &deliver<T>, deliver_action<T>>
    {
    };

    /// Force action factory registration for \a deliver_action<T> even on
    /// localities that only receive \a T and never send it.
    HPX_CXX_EXPORT template <typename T>
    void ensure_deliver_action_registered() noexcept
    {
#if defined(HPX_HAVE_NETWORKING)
        (void)
            hpx::actions::detail::register_action<deliver_action<T>>::instance
                .instantiate();
#endif
    }

    /// Post a typed mailbox message to \a target.
    HPX_CXX_EXPORT template <typename T>
    void post_mailbox_message(hpx::id_type const& target,
        msg_header const& header, message_payload<T> payload)
    {
        ensure_deliver_action_registered<T>();
        hpx::post(deliver_action<T>(), target, header, HPX_MOVE(payload));
    }

    ///////////////////////////////////////////////////////////////////////////
    // SHM Overflow Point-to-Point Mailbox API

    /// Acquire or create the overflow box for \a (comm, dest_site, gen, kind,
    /// phase). Buffers early arrivals before registration.
    HPX_CXX_EXPORT template <typename T>
    [[nodiscard]] std::shared_ptr<overflow_box<T>> acquire_overflow_box(
        comm_key comm, std::uint32_t dest_site, std::uint64_t gen, op_kind kind,
        msg_phase phase)
    {
        if (phase != msg_phase::shm_up_overflow &&
            phase != msg_phase::shm_down_overflow)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "engine::acquire_overflow_box",
                "overflow box requires shm_up_overflow or shm_down_overflow "
                "phase");
        }
        ensure_deliver_action_registered<T>();
        registry_key const key{comm, dest_site, gen, kind, phase};
        auto res = registry_acquire_entry(key, registry_entry_kind::overflow,
            &typeid(T), &detail::make_overflow_entry<T>);
        if (res.status == acquire_status::type_mismatch)
        {
            if (res.entry)
            {
                res.entry->deliver_error(
                    0, dest_site, "collective overflow payload type mismatch");
            }
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "engine::acquire_overflow_box",
                "collective overflow payload type mismatch in registry");
        }
        if (res.status == acquire_status::retired)
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "engine::acquire_overflow_box",
                "duplicate or retired collective overflow generation");
        }
        return std::static_pointer_cast<overflow_box<T>>(HPX_MOVE(res.entry));
    }

    /// Send an owned overflow payload to \a dest_site.
    HPX_CXX_EXPORT template <typename T>
    void send_overflow(collective_engine const& eng, std::uint32_t dest_site,
        std::uint64_t gen, op_kind kind, msg_phase phase, T value)
    {
        if (dest_site >= eng.num_sites())
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "engine::send_overflow", "destination site out of range");
        }
        msg_header header{};
        header.comm = eng.key();
        header.generation = gen;
        header.round = 0;
        header.sender = eng.this_site();
        header.dest_site = dest_site;
        header.kind = kind;
        header.phase = phase;
        header.flags = msg_flags::none;
        header.reserved = 0;
        post_mailbox_message<T>(eng.locality_of_site(dest_site), header,
            message_payload<T>::from_owned(HPX_MOVE(value)));
    }

    /// Send an immutable shared overflow payload to \a dest_site (avoids deep
    /// copies during multi-follower downward overflow fan-out).
    HPX_CXX_EXPORT template <typename T>
    void send_overflow_shared(collective_engine const& eng,
        std::uint32_t dest_site, std::uint64_t gen, op_kind kind,
        msg_phase phase, std::shared_ptr<T const> value)
    {
        if (dest_site >= eng.num_sites())
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "engine::send_overflow_shared",
                "destination site out of range");
        }
        msg_header header{};
        header.comm = eng.key();
        header.generation = gen;
        header.round = 0;
        header.sender = eng.this_site();
        header.dest_site = dest_site;
        header.kind = kind;
        header.phase = phase;
        header.flags = msg_flags::none;
        header.reserved = 0;
        post_mailbox_message<T>(eng.locality_of_site(dest_site), header,
            message_payload<T>::from_shared(HPX_MOVE(value)));
    }

    /// Send an error notification to \a dest_site's overflow mailbox without
    /// requiring a dummy payload value.
    HPX_CXX_EXPORT inline void send_overflow_error(collective_engine const& eng,
        std::uint32_t dest_site, std::uint64_t gen, op_kind kind,
        msg_phase phase, std::string error_msg)
    {
        if (dest_site >= eng.num_sites())
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "engine::send_overflow_error", "destination site out of range");
        }
        msg_header header{};
        header.comm = eng.key();
        header.generation = gen;
        header.round = 0;
        header.sender = eng.this_site();
        header.dest_site = dest_site;
        header.kind = kind;
        header.phase = phase;
        header.flags = msg_flags::error;
        header.reserved = 0;
        post_error_message(
            eng.locality_of_site(dest_site), header, HPX_MOVE(error_msg));
    }

    HPX_CXX_EXPORT template <typename T>
    void send_overflow_error(collective_engine const& eng,
        std::uint32_t dest_site, std::uint64_t gen, op_kind kind,
        msg_phase phase, std::string error_msg)
    {
        send_overflow_error(
            eng, dest_site, gen, kind, phase, HPX_MOVE(error_msg));
    }

    ///////////////////////////////////////////////////////////////////////////
    // Reducer & Route Helpers

    /// Build a reducer adapter honoring explicit operand order without
    /// reordering operands. Supports rvalue, const-ref, by-value, lvalue-ref
    /// (e.g. int(int, int&)), move-only, and non-assignable payload types.
    HPX_CXX_EXPORT template <typename T, typename F>
    [[nodiscard]] typename op_state<T>::reducer_type make_reducer(F&& op)
    {
        using op_type = std::decay_t<F>;
        return [op = HPX_FORWARD(F, op)](std::optional<T>& acc,
                   message_payload<T>&& in, bool incoming_on_left) mutable {
            if (!acc.has_value())
            {
                acc.emplace(in.take());
                return;
            }

            if constexpr (std::is_invocable_v<op_type&, T&&, T&&>)
            {
                if (incoming_on_left)
                {
                    if (in.is_owned())
                    {
                        detail::store_reduced_value(
                            acc, HPX_INVOKE(op, in.take(), HPX_MOVE(*acc)));
                    }
                    else if constexpr (is_truly_copy_constructible_v<T> &&
                        std::is_invocable_v<op_type&, T const&, T&&>)
                    {
                        detail::store_reduced_value(
                            acc, HPX_INVOKE(op, in.get(), HPX_MOVE(*acc)));
                    }
                    else if constexpr (is_truly_copy_constructible_v<T>)
                    {
                        detail::store_reduced_value(
                            acc, HPX_INVOKE(op, in.take(), HPX_MOVE(*acc)));
                    }
                    else
                    {
                        HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                            "engine::make_reducer",
                            "cannot copy shared non-copyable payload for "
                            "reduction");
                    }
                }
                else
                {
                    if (in.is_owned())
                    {
                        detail::store_reduced_value(
                            acc, HPX_INVOKE(op, HPX_MOVE(*acc), in.take()));
                    }
                    else if constexpr (is_truly_copy_constructible_v<T> &&
                        std::is_invocable_v<op_type&, T&&, T const&>)
                    {
                        detail::store_reduced_value(
                            acc, HPX_INVOKE(op, HPX_MOVE(*acc), in.get()));
                    }
                    else if constexpr (is_truly_copy_constructible_v<T>)
                    {
                        detail::store_reduced_value(
                            acc, HPX_INVOKE(op, HPX_MOVE(*acc), in.take()));
                    }
                    else
                    {
                        HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                            "engine::make_reducer",
                            "cannot copy shared non-copyable payload for "
                            "reduction");
                    }
                }
            }
            else if constexpr (std::is_invocable_v<op_type&, T&, T&>)
            {
                if (incoming_on_left)
                {
                    if constexpr (is_truly_copy_constructible_v<T> &&
                        std::is_invocable_v<op_type&, T const&, T&>)
                    {
                        if (!in.is_owned())
                        {
                            detail::store_reduced_value(
                                acc, HPX_INVOKE(op, in.get(), *acc));
                            return;
                        }
                    }
                    T lhs = in.take();
                    detail::store_reduced_value(acc, HPX_INVOKE(op, lhs, *acc));
                }
                else
                {
                    if constexpr (is_truly_copy_constructible_v<T> &&
                        std::is_invocable_v<op_type&, T&, T const&>)
                    {
                        if (!in.is_owned())
                        {
                            detail::store_reduced_value(
                                acc, HPX_INVOKE(op, *acc, in.get()));
                            return;
                        }
                    }
                    T rhs = in.take();
                    detail::store_reduced_value(acc, HPX_INVOKE(op, *acc, rhs));
                }
            }
            else if constexpr (std::is_invocable_v<op_type&, T&&, T&>)
            {
                if (incoming_on_left)
                {
                    detail::store_reduced_value(
                        acc, HPX_INVOKE(op, in.take(), *acc));
                }
                else
                {
                    T rhs = in.take();
                    detail::store_reduced_value(
                        acc, HPX_INVOKE(op, HPX_MOVE(*acc), rhs));
                }
            }
            else if constexpr (std::is_invocable_v<op_type&, T&, T&&>)
            {
                if (incoming_on_left)
                {
                    T lhs = in.take();
                    detail::store_reduced_value(
                        acc, HPX_INVOKE(op, lhs, HPX_MOVE(*acc)));
                }
                else
                {
                    detail::store_reduced_value(
                        acc, HPX_INVOKE(op, *acc, in.take()));
                }
            }
            else
            {
                static_assert(std::is_invocable_v<op_type&, T&&, T&&> ||
                        std::is_invocable_v<op_type&, T&, T&>,
                    "collective reduction operator is not invocable with "
                    "payload type T");
            }
        };
    }

    /// Peer route for global flat collectives (peer site -> locality, peer).
    /// \pre eng stays alive via op_state keep_alive_ for the op's lifetime.
    HPX_CXX_EXPORT [[nodiscard]] inline route_fn_type make_flat_route(
        collective_engine const* eng)
    {
        return [eng](std::uint32_t peer) -> peer_route {
            if (eng == nullptr || peer >= eng->num_sites())
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "engine::make_flat_route", "peer site index out of range");
            }
            return peer_route{eng->locality_of_site(peer), peer};
        };
    }

#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
    /// Peer route for inter-node leader collectives (peer node -> leader
    /// locality, leader global site).
    /// \pre eng stays alive via op_state keep_alive_ for the op's lifetime.
    HPX_CXX_EXPORT [[nodiscard]] inline route_fn_type make_leader_route(
        collective_engine const* eng)
    {
        return [eng](std::uint32_t peer_node) -> peer_route {
            if (eng == nullptr || peer_node >= eng->num_nodes())
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "engine::make_leader_route",
                    "peer node index out of range");
            }
            return peer_route{eng->node_leader_locality(peer_node),
                eng->node_leader_site(peer_node)};
        };
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    namespace detail {

        template <typename T>
        struct op_acquire_outcome
        {
            std::shared_ptr<op_state<T>> state;
            std::exception_ptr error;
        };

        template <typename T>
        op_acquire_outcome<T> acquire_op_state(
            registry_key const& key, std::uint32_t logical_sender)
        {
            ensure_deliver_action_registered<T>();
            auto res = registry_acquire_entry(
                key, registry_entry_kind::op, &typeid(T), &make_op_entry<T>);
            if (res.status == acquire_status::type_mismatch)
            {
                if (res.entry)
                {
                    res.entry->deliver_error(
                        0, logical_sender, "collective payload type mismatch");
                }
                return {nullptr,
                    HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                        "engine::acquire_op_state",
                        "collective payload type mismatch in registry")};
            }
            if (res.status == acquire_status::retired)
            {
                return {nullptr,
                    HPX_GET_EXCEPTION(hpx::error::invalid_status,
                        "engine::acquire_op_state",
                        "duplicate or retired collective generation")};
            }
            return {
                std::static_pointer_cast<op_state<T>>(HPX_MOVE(res.entry)), {}};
        }
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    // Generic Program Execution (Callback-based, non-throwing)

    /// Execute any custom schedule program and invoke
    /// \a on_done(std::optional<T>&&, std::exception_ptr). Never rethrows.
    HPX_CXX_EXPORT template <typename T, typename OnDone>
    void execute_on_program_value(std::shared_ptr<collective_engine> eng,
        std::shared_ptr<program const> prog, std::uint64_t gen, op_kind kind,
        msg_phase phase, std::uint32_t dest_site, route_fn_type route,
        std::optional<T> value, typename op_state<T>::reducer_type reducer,
        OnDone&& on_done, std::vector<T> slice_source = {},
        bool expect_slice_source = false) noexcept
    {
        auto invoke_fail = [&](std::exception_ptr ep) noexcept {
            try
            {
                on_done(std::optional<T>{}, HPX_MOVE(ep));
            }
            catch (...)
            {
                return;
            }
        };

        if (!eng || !prog)
        {
            invoke_fail(HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                "engine::execute_on_program_value",
                "engine and program handles must not be null"));
            return;
        }

        typename op_state<T>::start_config cfg{};
        try
        {
            cfg.completion = [done = HPX_FORWARD(OnDone, on_done)](
                                 op_state<T>* s,
                                 std::exception_ptr ep) mutable noexcept {
                try
                {
                    if (ep)
                    {
                        done(std::optional<T>{}, HPX_MOVE(ep));
                        return;
                    }
                    std::optional<T> out;
                    try
                    {
                        out.emplace(s->take_value());
                    }
                    catch (...)
                    {
                        done(std::optional<T>{}, std::current_exception());
                        return;
                    }
                    done(HPX_MOVE(out), std::exception_ptr{});
                }
                catch (...)
                {
                    return;
                }
            };

            registry_key const key{eng->key(), dest_site, gen, kind, phase};
            auto outcome = detail::acquire_op_state<T>(key, prog->this_site);
            if (!outcome.state)
            {
                cfg.completion(nullptr, HPX_MOVE(outcome.error));
                return;
            }

            cfg.key = key;
            cfg.keep_alive = HPX_MOVE(eng);
            cfg.prog = HPX_MOVE(prog);
            cfg.route = HPX_MOVE(route);
            cfg.send_fn = &post_mailbox_message<T>;
            cfg.value_ptr = &value;
            cfg.slice_source = HPX_MOVE(slice_source);
            cfg.reducer = HPX_MOVE(reducer);
            cfg.gather_parts = false;
            cfg.consume_acc_on_send = false;
            cfg.expect_slice_source = expect_slice_source;

            outcome.state->start(HPX_MOVE(cfg));
        }
        catch (...)
        {
            if (cfg.completion)
            {
                cfg.completion(nullptr, std::current_exception());
            }
            else
            {
                invoke_fail(std::current_exception());
            }
        }
    }

    /// Execute any custom schedule program gathering per-rank parts and invoke
    /// \a on_done(std::vector<T>&&, std::exception_ptr). Never rethrows.
    HPX_CXX_EXPORT template <typename T, typename OnDone>
    void execute_on_program_parts(std::shared_ptr<collective_engine> eng,
        std::shared_ptr<program const> prog, std::uint64_t gen, op_kind kind,
        msg_phase phase, std::uint32_t dest_site, route_fn_type route,
        std::optional<T> value, OnDone&& on_done,
        std::vector<T> slice_source = {},
        bool expect_slice_source = false) noexcept
    {
        auto invoke_fail = [&](std::exception_ptr ep) noexcept {
            try
            {
                on_done(std::vector<T>{}, HPX_MOVE(ep));
            }
            catch (...)
            {
                return;
            }
        };

        if (!eng || !prog)
        {
            invoke_fail(HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                "engine::execute_on_program_parts",
                "engine and program handles must not be null"));
            return;
        }

        typename op_state<T>::start_config cfg{};
        try
        {
            cfg.completion = [done = HPX_FORWARD(OnDone, on_done)](
                                 op_state<T>* s,
                                 std::exception_ptr ep) mutable noexcept {
                try
                {
                    if (ep)
                    {
                        done(std::vector<T>{}, HPX_MOVE(ep));
                        return;
                    }
                    std::vector<T> out;
                    try
                    {
                        out = s->take_parts();
                    }
                    catch (...)
                    {
                        done(std::vector<T>{}, std::current_exception());
                        return;
                    }
                    done(HPX_MOVE(out), std::exception_ptr{});
                }
                catch (...)
                {
                    return;
                }
            };

            registry_key const key{eng->key(), dest_site, gen, kind, phase};
            auto outcome = detail::acquire_op_state<T>(key, prog->this_site);
            if (!outcome.state)
            {
                cfg.completion(nullptr, HPX_MOVE(outcome.error));
                return;
            }

            cfg.key = key;
            cfg.keep_alive = HPX_MOVE(eng);
            cfg.prog = HPX_MOVE(prog);
            cfg.route = HPX_MOVE(route);
            cfg.send_fn = &post_mailbox_message<T>;
            cfg.value_ptr = &value;
            cfg.slice_source = HPX_MOVE(slice_source);
            cfg.gather_parts = true;
            cfg.consume_acc_on_send = false;
            cfg.expect_slice_source = expect_slice_source;

            outcome.state->start(HPX_MOVE(cfg));
        }
        catch (...)
        {
            if (cfg.completion)
            {
                cfg.completion(nullptr, std::current_exception());
            }
            else
            {
                invoke_fail(std::current_exception());
            }
        }
    }

    /// Execute any custom schedule program with no return payload and invoke
    /// \a on_done(std::exception_ptr). Never rethrows.
    HPX_CXX_EXPORT template <typename T, typename OnDone>
    void execute_on_program_void(std::shared_ptr<collective_engine> eng,
        std::shared_ptr<program const> prog, std::uint64_t gen, op_kind kind,
        msg_phase phase, std::uint32_t dest_site, route_fn_type route,
        std::optional<T> value, typename op_state<T>::reducer_type reducer,
        OnDone&& on_done) noexcept
    {
        auto invoke_fail = [&](std::exception_ptr ep) noexcept {
            try
            {
                on_done(HPX_MOVE(ep));
            }
            catch (...)
            {
                return;
            }
        };

        if (!eng || !prog)
        {
            invoke_fail(HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                "engine::execute_on_program_void",
                "engine and program handles must not be null"));
            return;
        }

        typename op_state<T>::start_config cfg{};
        try
        {
            cfg.completion = [done = HPX_FORWARD(OnDone, on_done)](op_state<T>*,
                                 std::exception_ptr ep) mutable noexcept {
                try
                {
                    done(HPX_MOVE(ep));
                }
                catch (...)
                {
                    return;
                }
            };

            registry_key const key{eng->key(), dest_site, gen, kind, phase};
            auto outcome = detail::acquire_op_state<T>(key, prog->this_site);
            if (!outcome.state)
            {
                cfg.completion(nullptr, HPX_MOVE(outcome.error));
                return;
            }

            cfg.key = key;
            cfg.keep_alive = HPX_MOVE(eng);
            cfg.prog = HPX_MOVE(prog);
            cfg.route = HPX_MOVE(route);
            cfg.send_fn = &post_mailbox_message<T>;
            cfg.value_ptr = &value;
            cfg.reducer = HPX_MOVE(reducer);
            cfg.gather_parts = false;
            cfg.consume_acc_on_send = true;
            cfg.expect_slice_source = false;

            outcome.state->start(HPX_MOVE(cfg));
        }
        catch (...)
        {
            if (cfg.completion)
            {
                cfg.completion(nullptr, std::current_exception());
            }
            else
            {
                invoke_fail(std::current_exception());
            }
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // Future-Returning Execution Helpers (Custom & Flat)

    HPX_CXX_EXPORT template <typename T>
    [[nodiscard]] hpx::future<T> execute_value(
        std::shared_ptr<collective_engine> eng,
        std::shared_ptr<program const> prog, std::uint64_t gen, op_kind kind,
        msg_phase phase, std::uint32_t dest_site, route_fn_type route,
        std::optional<T> value, typename op_state<T>::reducer_type reducer = {},
        std::vector<T> slice_source = {}, bool expect_slice_source = false)
    {
        hpx::promise<T> p;
        hpx::future<T> f = p.get_future();
        execute_on_program_value<T>(
            HPX_MOVE(eng), HPX_MOVE(prog), gen, kind, phase, dest_site,
            HPX_MOVE(route), HPX_MOVE(value), HPX_MOVE(reducer),
            [p = HPX_MOVE(p)](
                std::optional<T>&& res, std::exception_ptr ep) mutable {
                if (ep)
                {
                    p.set_exception(HPX_MOVE(ep));
                    return;
                }
                try
                {
                    if (!res.has_value())
                    {
                        p.set_exception(HPX_GET_EXCEPTION(
                            hpx::error::invalid_status, "engine::execute_value",
                            "collective completed without a result value"));
                        return;
                    }
                    p.set_value(HPX_MOVE(*res));
                }
                catch (...)
                {
                    p.set_exception(std::current_exception());
                }
            },
            HPX_MOVE(slice_source), expect_slice_source);
        return f;
    }

    HPX_CXX_EXPORT template <typename T>
    [[nodiscard]] hpx::future<std::vector<T>> execute_parts(
        std::shared_ptr<collective_engine> eng,
        std::shared_ptr<program const> prog, std::uint64_t gen, op_kind kind,
        msg_phase phase, std::uint32_t dest_site, route_fn_type route,
        std::optional<T> value, std::vector<T> slice_source = {},
        bool expect_slice_source = false)
    {
        hpx::promise<std::vector<T>> p;
        hpx::future<std::vector<T>> f = p.get_future();
        execute_on_program_parts<T>(
            HPX_MOVE(eng), HPX_MOVE(prog), gen, kind, phase, dest_site,
            HPX_MOVE(route), HPX_MOVE(value),
            [p = HPX_MOVE(p)](
                std::vector<T>&& parts, std::exception_ptr ep) mutable {
                if (ep)
                {
                    p.set_exception(HPX_MOVE(ep));
                    return;
                }
                try
                {
                    p.set_value(HPX_MOVE(parts));
                }
                catch (...)
                {
                    p.set_exception(std::current_exception());
                }
            },
            HPX_MOVE(slice_source), expect_slice_source);
        return f;
    }

    HPX_CXX_EXPORT template <typename T>
    [[nodiscard]] hpx::future<void> execute_void(
        std::shared_ptr<collective_engine> eng,
        std::shared_ptr<program const> prog, std::uint64_t gen, op_kind kind,
        msg_phase phase, std::uint32_t dest_site, route_fn_type route,
        std::optional<T> value, typename op_state<T>::reducer_type reducer = {})
    {
        hpx::promise<void> p;
        hpx::future<void> f = p.get_future();
        execute_on_program_void<T>(HPX_MOVE(eng), HPX_MOVE(prog), gen, kind,
            phase, dest_site, HPX_MOVE(route), HPX_MOVE(value),
            HPX_MOVE(reducer),
            [p = HPX_MOVE(p)](std::exception_ptr ep) mutable {
                if (ep)
                {
                    p.set_exception(HPX_MOVE(ep));
                }
                else
                {
                    p.set_value();
                }
            });
        return f;
    }

    /// Flat global collective execution returning a single value.
    HPX_CXX_EXPORT template <typename T>
    [[nodiscard]] hpx::future<T> execute_flat_value(
        std::shared_ptr<collective_engine> eng,
        std::shared_ptr<program const> prog, std::uint64_t gen, op_kind kind,
        std::optional<T> value, typename op_state<T>::reducer_type reducer = {},
        std::vector<T> slice_source = {}, bool expect_slice_source = false)
    {
        if (!eng)
        {
            return hpx::make_exceptional_future<T>(HPX_GET_EXCEPTION(
                hpx::error::bad_parameter, "engine::execute_flat_value",
                "engine handle must not be null"));
        }
        auto const* raw_eng = eng.get();
        std::uint32_t const site = raw_eng->this_site();
        return execute_value<T>(HPX_MOVE(eng), HPX_MOVE(prog), gen, kind,
            msg_phase::mailbox, site, make_flat_route(raw_eng), HPX_MOVE(value),
            HPX_MOVE(reducer), HPX_MOVE(slice_source), expect_slice_source);
    }

    /// Flat global collective execution returning gathered per-site parts.
    HPX_CXX_EXPORT template <typename T>
    [[nodiscard]] hpx::future<std::vector<T>> execute_flat_parts(
        std::shared_ptr<collective_engine> eng,
        std::shared_ptr<program const> prog, std::uint64_t gen, op_kind kind,
        std::optional<T> value, std::vector<T> slice_source = {},
        bool expect_slice_source = false)
    {
        if (!eng)
        {
            return hpx::make_exceptional_future<std::vector<T>>(
                HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                    "engine::execute_flat_parts",
                    "engine handle must not be null"));
        }
        auto const* raw_eng = eng.get();
        std::uint32_t const site = raw_eng->this_site();
        return execute_parts<T>(HPX_MOVE(eng), HPX_MOVE(prog), gen, kind,
            msg_phase::mailbox, site, make_flat_route(raw_eng), HPX_MOVE(value),
            HPX_MOVE(slice_source), expect_slice_source);
    }

    /// Flat global collective execution returning void.
    HPX_CXX_EXPORT template <typename T>
    [[nodiscard]] hpx::future<void> execute_flat_void(
        std::shared_ptr<collective_engine> eng,
        std::shared_ptr<program const> prog, std::uint64_t gen, op_kind kind,
        std::optional<T> value, typename op_state<T>::reducer_type reducer = {})
    {
        if (!eng)
        {
            return hpx::make_exceptional_future<void>(HPX_GET_EXCEPTION(
                hpx::error::bad_parameter, "engine::execute_flat_void",
                "engine handle must not be null"));
        }
        auto const* raw_eng = eng.get();
        std::uint32_t const site = raw_eng->this_site();
        return execute_void<T>(HPX_MOVE(eng), HPX_MOVE(prog), gen, kind,
            msg_phase::mailbox, site, make_flat_route(raw_eng), HPX_MOVE(value),
            HPX_MOVE(reducer));
    }

    ///////////////////////////////////////////////////////////////////////////
    // Inter-Node Leader Mailbox Helpers (msg_phase::inter_node, for W5a/W5b)

#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
    /// Run a leader-only program over msg_phase::inter_node and invoke
    /// \a on_done(std::optional<T>&&, std::exception_ptr).
    HPX_CXX_EXPORT template <typename T, typename OnDone>
    void execute_leader_value(std::shared_ptr<collective_engine> eng,
        std::shared_ptr<program const> prog, std::uint64_t gen, op_kind kind,
        std::optional<T> value, typename op_state<T>::reducer_type reducer,
        OnDone&& on_done, std::vector<T> slice_source = {},
        bool expect_slice_source = false) noexcept
    {
        if (!eng)
        {
            try
            {
                on_done(std::optional<T>{},
                    HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                        "engine::execute_leader_value",
                        "engine handle must not be null"));
            }
            catch (...)
            {
                return;
            }
            return;
        }
        auto const* raw_eng = eng.get();
        std::uint32_t const dest_site =
            raw_eng->node_leader_site(raw_eng->this_node());
        execute_on_program_value<T>(HPX_MOVE(eng), HPX_MOVE(prog), gen, kind,
            msg_phase::inter_node, dest_site, make_leader_route(raw_eng),
            HPX_MOVE(value), HPX_MOVE(reducer), HPX_FORWARD(OnDone, on_done),
            HPX_MOVE(slice_source), expect_slice_source);
    }

    /// Run a leader-only program gathering per-node parts over
    /// msg_phase::inter_node and invoke
    /// \a on_done(std::vector<T>&&, std::exception_ptr).
    HPX_CXX_EXPORT template <typename T, typename OnDone>
    void execute_leader_parts(std::shared_ptr<collective_engine> eng,
        std::shared_ptr<program const> prog, std::uint64_t gen, op_kind kind,
        std::optional<T> value, OnDone&& on_done,
        std::vector<T> slice_source = {},
        bool expect_slice_source = false) noexcept
    {
        if (!eng)
        {
            try
            {
                on_done(std::vector<T>{},
                    HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                        "engine::execute_leader_parts",
                        "engine handle must not be null"));
            }
            catch (...)
            {
                return;
            }
            return;
        }
        auto const* raw_eng = eng.get();
        std::uint32_t const dest_site =
            raw_eng->node_leader_site(raw_eng->this_node());
        execute_on_program_parts<T>(HPX_MOVE(eng), HPX_MOVE(prog), gen, kind,
            msg_phase::inter_node, dest_site, make_leader_route(raw_eng),
            HPX_MOVE(value), HPX_FORWARD(OnDone, on_done),
            HPX_MOVE(slice_source), expect_slice_source);
    }

    /// Run a leader-only program with no return payload over
    /// msg_phase::inter_node and invoke \a on_done(std::exception_ptr).
    HPX_CXX_EXPORT template <typename T, typename OnDone>
    void execute_leader_void(std::shared_ptr<collective_engine> eng,
        std::shared_ptr<program const> prog, std::uint64_t gen, op_kind kind,
        std::optional<T> value, typename op_state<T>::reducer_type reducer,
        OnDone&& on_done) noexcept
    {
        if (!eng)
        {
            try
            {
                on_done(HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                    "engine::execute_leader_void",
                    "engine handle must not be null"));
            }
            catch (...)
            {
                return;
            }
            return;
        }
        auto const* raw_eng = eng.get();
        std::uint32_t const dest_site =
            raw_eng->node_leader_site(raw_eng->this_node());
        execute_on_program_void<T>(HPX_MOVE(eng), HPX_MOVE(prog), gen, kind,
            msg_phase::inter_node, dest_site, make_leader_route(raw_eng),
            HPX_MOVE(value), HPX_MOVE(reducer), HPX_FORWARD(OnDone, on_done));
    }
#endif
}    // namespace hpx::collectives::detail::engine

#include <hpx/config/warnings_suffix.hpp>
