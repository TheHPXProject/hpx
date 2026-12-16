//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/collectives/config/defines.hpp>

#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)

#include <hpx/collectives/detail/engine/mailbox.hpp>
#include <hpx/collectives/detail/engine/shm_reduce_ops.hpp>
#include <hpx/collectives/detail/engine/shm_state.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::collectives::detail::engine::shm {

    namespace broadcast_detail {

        template <typename Payload>
        bool consume_value(
            shm_slot slot, std::uint64_t gen, op_kind kind, Payload& value)
        {
            msg_flags flags{};
            std::size_t bytes = 0;
            std::string error_msg;
            bool const ready = try_consume(
                slot, gen, kind, flags, bytes,
                [&](std::byte const* data, std::size_t size) {
                    value = shm_decode<Payload>(data, size);
                },
                &error_msg);
            if (ready && flags == msg_flags::error)
            {
                std::rethrow_exception(make_remote_error_exception(error_msg));
            }
            return ready;
        }

        template <typename Payload>
        void check_arrival(overflow_arrival<Payload> const& item, bool expected)
        {
            if (item.is_error)
            {
                std::rethrow_exception(
                    make_remote_error_exception(item.error_msg));
            }
            if (!expected || !item.value)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "shm::check_arrival",
                    "unexpected or duplicate contribution");
            }
        }

        inline void poison_leaders(collective_engine& eng,
            shm_topology const& topo, op_kind kind, std::uint64_t gen,
            std::string const& msg) noexcept
        {
            try
            {
                auto const prog = eng.leader_program_for(kind);
                for (auto const& round : prog->rounds)
                {
                    for (auto const peer : round.send_to)
                    {
                        try
                        {
                            msg_header header{};
                            header.comm = eng.key();
                            header.generation = gen;
                            header.sender = topo.this_node;
                            header.dest_site = eng.node_leader_site(peer);
                            header.kind = kind;
                            header.phase = msg_phase::inter_node;
                            header.flags = msg_flags::error;
                            post_error_message(
                                eng.node_leader_locality(peer), header, msg);
                        }
                        catch (...)
                        {
                            HPX_UNUSED(0);
                        }
                    }
                }
            }
            catch (...)
            {
                HPX_UNUSED(0);
            }
        }

        // The progress driver serializes advance and fail. Only immutable
        // routing data, atomics, and the overflow boxes are visible to the
        // poller.
        template <typename T>
        struct operation final : shm_op_base
        {
            enum class mode : std::uint8_t
            {
                root_leader,
                root_follower,
                root_node_leader,
                remote_leader,
                follower
            };

            std::shared_ptr<collective_engine> const eng;
            shm_state const& shm;
            shm_topology const& topo;
            std::uint64_t const gen;
            generation_claim claim_{*eng, gen, op_kind::broadcast};
            mode const mode_;
            std::uint32_t const root_local_rank;
            std::optional<T> value;
            std::shared_ptr<overflow_box<T>> up_;
            std::shared_ptr<overflow_box<T>> down_;
            std::atomic<bool> received_up_{false};
            std::atomic<bool> received_bcast_{false};
            std::atomic<bool> inter_node_done_{false};
            std::exception_ptr input_error_;
            std::exception_ptr inter_error_;
            std::optional<T> inter_result;
            std::uint32_t next_down_ = 1;
            bool up_done_ = false;
            bool started_ = false;
            bool finished_ = false;

            operation(std::shared_ptr<collective_engine> e,
                std::optional<T> value_in, std::uint64_t generation)
              : eng(HPX_MOVE(e))
              , shm(*eng->shm())
              , topo(shm.topo)
              , gen(generation)
              , mode_(classify(topo))
              , root_local_rank(topo.site_to_local_rank[topo.root_site])
              , value(HPX_MOVE(value_in))
            {
            }

            static mode classify(shm_topology const& topo) noexcept
            {
                if (topo.this_site == topo.root_site)
                {
                    return topo.local_rank == 0 ? mode::root_leader :
                                                  mode::root_follower;
                }
                if (topo.local_rank == 0)
                {
                    return topo.this_node == topo.root_node ?
                        mode::root_node_leader :
                        mode::remote_leader;
                }
                return mode::follower;
            }

            std::uint32_t site(std::uint32_t rank) const noexcept
            {
                return topo.node_members[topo.this_node][rank];
            }

            template <typename U>
            void listen(std::shared_ptr<overflow_box<U>>& box, msg_phase phase)
            {
                box = acquire_overflow_box<U>(eng->key(), eng->this_site(), gen,
                    op_kind::broadcast, phase);
                box->set_wakeup([weak = weak_from_this()] {
                    if (auto p = weak.lock())
                    {
                        notify_shm_op(p);
                    }
                });
            }

            hpx::future<T> start()
            {
                if (!claim_.acquire())
                {
                    return duplicate_generation<T>();
                }
                auto future = promise_.get_future();
                try
                {
                    if (mode_ == mode::root_leader && !value)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                            "engine::shm::broadcast",
                            "the root site must provide a broadcast value");
                    }
                    ensure_deliver_action_registered<T>();
                    if (topo.local_size > 1)
                    {
                        if (mode_ == mode::root_node_leader)
                        {
                            listen(up_, msg_phase::shm_up_overflow);
                        }
                        else if (mode_ == mode::root_follower ||
                            mode_ == mode::follower)
                        {
                            listen(down_, msg_phase::shm_down_overflow);
                        }
                    }
                    register_shm_op(shared_from_this());
                }
                catch (...)
                {
                    fail(std::current_exception());
                }
                return future;
            }

            bool is_ready() noexcept override
            {
                if (inter_node_done_.load(std::memory_order_acquire) ||
                    (up_ && up_->has_any()) || (down_ && down_->has_any()))
                {
                    return true;
                }
                if (mode_ == mode::root_node_leader)
                {
                    return !received_up_.load(std::memory_order_relaxed) &&
                        topo.local_size > 1 && root_local_rank > 0 &&
                        root_local_rank < topo.local_size &&
                        is_published(shm.up_slot(root_local_rank, gen), gen);
                }
                if (mode_ == mode::root_follower || mode_ == mode::follower)
                {
                    return !received_bcast_.load(std::memory_order_relaxed) &&
                        topo.local_size > 1 &&
                        is_published(shm.bcast_slot(gen), gen);
                }
                return false;
            }

            auto leader_callback()
            {
                return [weak = weak_from_this()](std::optional<T>&& result,
                           std::exception_ptr ep) noexcept {
                    if (auto p = weak.lock())
                    {
                        auto& self = static_cast<operation&>(*p);
                        try
                        {
                            self.inter_result = HPX_MOVE(result);
                        }
                        catch (...)
                        {
                            ep = std::current_exception();
                        }
                        self.inter_error_ = HPX_MOVE(ep);
                        self.inter_node_done_.store(
                            true, std::memory_order_release);
                        notify_shm_op(p);
                    }
                };
            }

            void publish_bcast()
            {
                if (topo.local_size == 1)
                {
                    return;
                }
                if (next_down_ != 1)
                {
                    return;
                }
                if (try_publish_value<T>(shm.bcast_slot(gen), gen,
                        op_kind::broadcast, *value, topo.local_size - 1))
                {
                    next_down_ = topo.local_size;
                    return;
                }
                auto shared = std::make_shared<T const>(*value);
                for (; next_down_ < topo.local_size; ++next_down_)
                {
                    send_overflow_shared<T>(*eng, site(next_down_), gen,
                        op_kind::broadcast, msg_phase::shm_down_overflow,
                        shared);
                }
            }

            bool receive_bcast()
            {
                T result{};
                bool ready = consume_value(
                    shm.bcast_slot(gen), gen, op_kind::broadcast, result);
                if (down_ && down_->has_any())
                {
                    for (auto& item : down_->take_all())
                    {
                        check_arrival(item, !ready && item.sender == site(0));
                        result = HPX_MOVE(*item.value);
                        ready = true;
                    }
                }
                if (!ready)
                {
                    return false;
                }
                received_bcast_.store(true, std::memory_order_relaxed);
                complete(HPX_MOVE(result));
                return true;
            }

            void send_root_input()
            {
                if (!value)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "engine::shm::broadcast",
                        "the root site must provide a broadcast value");
                }
                if (!try_publish_value<T>(shm.up_slot(topo.local_rank, gen),
                        gen, op_kind::broadcast, *value, 1))
                {
                    send_overflow<T>(*eng, site(0), gen, op_kind::broadcast,
                        msg_phase::shm_up_overflow, *value);
                }
            }

            bool advance_root_follower()
            {
                if (!up_done_)
                {
                    try
                    {
                        send_root_input();
                    }
                    catch (...)
                    {
                        // Still consume the leader's reply to free its slot.
                        input_error_ = std::current_exception();
                        poison_local(extract_error_message(input_error_));
                    }
                    up_done_ = true;
                }
                return receive_bcast();
            }

            bool advance_follower()
            {
                return receive_bcast();
            }

            bool advance_leader_common(bool has_up_wait)
            {
                if (has_up_wait &&
                    !received_up_.load(std::memory_order_acquire))
                {
                    T result{};
                    bool ready =
                        consume_value(shm.up_slot(root_local_rank, gen), gen,
                            op_kind::broadcast, result);
                    if (up_ && up_->has_any())
                    {
                        for (auto& item : up_->take_all())
                        {
                            check_arrival(
                                item, !ready && item.sender == topo.root_site);
                            result = HPX_MOVE(*item.value);
                            ready = true;
                        }
                    }
                    if (!ready)
                    {
                        return false;
                    }
                    received_up_.store(true, std::memory_order_relaxed);
                    value.emplace(HPX_MOVE(result));
                }
                if (topo.num_nodes > 1)
                {
                    if (!started_)
                    {
                        std::optional<T> leader_value;
                        if (topo.this_node == topo.root_node)
                        {
                            leader_value.emplace(HPX_MOVE(*value));
                            value.reset();
                        }
                        execute_leader_value<T>(eng,
                            eng->leader_program_for(op_kind::broadcast), gen,
                            op_kind::broadcast, HPX_MOVE(leader_value), {},
                            leader_callback());
                        started_ = true;
                    }
                    if (!inter_node_done_.load(std::memory_order_acquire))
                    {
                        return false;
                    }
                    if (inter_error_)
                    {
                        fail(inter_error_);
                        return true;
                    }
                    if (!inter_result)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                            "engine::shm::broadcast",
                            "broadcast leader returned no value");
                    }
                    value.emplace(HPX_MOVE(*inter_result));
                    inter_result.reset();
                }
                publish_bcast();
                complete(HPX_MOVE(*value));
                return true;
            }

            bool advance() override
            {
                switch (mode_)
                {
                case mode::root_leader:
                    return advance_leader_common(false);
                case mode::root_follower:
                    return advance_root_follower();
                case mode::root_node_leader:
                    return advance_leader_common(true);
                case mode::remote_leader:
                    return advance_leader_common(false);
                case mode::follower:
                    return advance_follower();
                }
                return true;
            }

            void release_boxes() noexcept
            {
                if (up_)
                {
                    up_->release();
                }
                if (down_)
                {
                    down_->release();
                }
                claim_.release();
            }

            template <typename... Args>
            void complete(Args&&... args)
            {
                release_boxes();
                promise_.set_value(HPX_FORWARD(Args, args)...);
                finished_ = true;
            }

            void send_error(std::uint32_t rank, msg_phase phase,
                std::string const& msg) noexcept
            {
                try
                {
                    send_overflow_error(
                        *eng, site(rank), gen, op_kind::broadcast, phase, msg);
                }
                catch (...)
                {
                    HPX_UNUSED(0);
                }
            }

            void poison_local(std::string const& msg) noexcept
            {
                if (topo.local_size == 1)
                {
                    return;
                }
                if (topo.local_rank != 0)
                {
                    if (mode_ == mode::root_follower && !up_done_ &&
                        !try_publish_error(shm.up_slot(topo.local_rank, gen),
                            gen, op_kind::broadcast, msg, 1))
                    {
                        send_error(0, msg_phase::shm_up_overflow, msg);
                    }
                    return;
                }
                if (mode_ != mode::root_leader &&
                    mode_ != mode::root_node_leader &&
                    mode_ != mode::remote_leader)
                {
                    return;
                }
                if (next_down_ == 1 &&
                    try_publish_error(shm.bcast_slot(gen), gen,
                        op_kind::broadcast, msg, topo.local_size - 1))
                {
                    return;
                }
                for (auto r = next_down_; r < topo.local_size; ++r)
                {
                    send_error(r, msg_phase::shm_down_overflow, msg);
                }
            }

            void fail(std::exception_ptr ep) noexcept override
            {
                if (finished_)
                {
                    return;
                }
                finished_ = true;
                if (input_error_)
                {
                    ep = input_error_;
                }
                release_boxes();
                auto const msg = extract_error_message(ep);
                poison_local(msg);
                if (!started_ && topo.local_rank == 0 && topo.num_nodes > 1)
                {
                    claim_.cancel_inter_node();
                    poison_leaders(*eng, topo, op_kind::broadcast, gen, msg);
                }
                try
                {
                    promise_.set_exception(HPX_MOVE(ep));
                }
                catch (...)
                {
                    HPX_UNUSED(0);
                }
            }

        private:
            hpx::promise<T> promise_;
        };
    }    // namespace broadcast_detail

    /// Publish a value at the communicator root and return the broadcast value.
    HPX_CXX_EXPORT template <typename T>
        requires is_shm_eligible_v<T>
    hpx::future<T> broadcast_to(
        std::shared_ptr<collective_engine> eng, T val, std::uint64_t gen)
    {
        if (!eng || !eng->has_shm() || !eng->shm() || gen == 0 ||
            gen == shm_slot_header::writing_state)
        {
            return hpx::make_exceptional_future<T>(HPX_GET_EXCEPTION(
                hpx::error::bad_parameter, "engine::shm::broadcast_to",
                "invalid SHM broadcast engine or generation"));
        }
        auto op = std::make_shared<broadcast_detail::operation<T>>(
            HPX_MOVE(eng), std::optional<T>(HPX_MOVE(val)), gen);
        return op->start();
    }

    /// Receive the value published by the communicator root.
    HPX_CXX_EXPORT template <typename T>
        requires is_shm_eligible_v<T>
    hpx::future<T> broadcast_from(
        std::shared_ptr<collective_engine> eng, std::uint64_t gen)
    {
        if (!eng || !eng->has_shm() || !eng->shm() || gen == 0 ||
            gen == shm_slot_header::writing_state)
        {
            return hpx::make_exceptional_future<T>(HPX_GET_EXCEPTION(
                hpx::error::bad_parameter, "engine::shm::broadcast_from",
                "invalid SHM broadcast engine or generation"));
        }
        auto op = std::make_shared<broadcast_detail::operation<T>>(
            HPX_MOVE(eng), std::optional<T>{}, gen);
        return op->start();
    }
}    // namespace hpx::collectives::detail::engine::shm

#endif    // HPX_COLLECTIVES_HAVE_SHARED_MEMORY
