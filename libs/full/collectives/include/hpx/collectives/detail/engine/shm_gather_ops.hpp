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

    namespace gather_detail {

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
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter, "shm::gather",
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

        template <typename T, typename Result>
        struct gather_operation final : shm_op_base
        {
            enum class mode : std::uint8_t
            {
                root_here_leader,
                root_here_follower,
                root_node_leader,
                remote_leader,
                follower
            };

            std::shared_ptr<collective_engine> const eng;
            shm_state const& shm;
            shm_topology const& topo;
            std::uint64_t const gen;
            generation_claim claim_{*eng, gen, op_kind::gather};
            mode const mode_;
            std::uint32_t const root_local_rank;
            std::vector<T> inputs;
            std::vector<std::atomic<bool>> received;
            std::uint32_t remaining;
            std::shared_ptr<overflow_box<T>> up_;
            std::shared_ptr<overflow_box<std::vector<T>>> down_;
            std::atomic<bool> down_received_{false};
            std::atomic<bool> inter_node_done_{false};
            std::exception_ptr input_error_;
            std::exception_ptr inter_error_;
            std::vector<std::vector<T>> inter_parts;
            bool up_done_ = false;
            bool down_sent_ = false;
            bool started_ = false;
            bool finished_ = false;

            gather_operation(std::shared_ptr<collective_engine> e, T value,
                std::uint64_t generation)
              : eng(HPX_MOVE(e))
              , shm(*eng->shm())
              , topo(shm.topo)
              , gen(generation)
              , mode_(classify(topo))
              , root_local_rank(topo.site_to_local_rank[topo.root_site])
              , inputs(topo.local_rank == 0 ? topo.local_size : 1)
              , received(inputs.size())
              , remaining(topo.local_rank == 0 ? topo.local_size - 1 : 0)
            {
                inputs[0] = HPX_MOVE(value);
            }

            static mode classify(shm_topology const& topo) noexcept
            {
                if (topo.this_site == topo.root_site)
                {
                    return topo.local_rank == 0 ? mode::root_here_leader :
                                                  mode::root_here_follower;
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
                box = acquire_overflow_box<U>(
                    eng->key(), eng->this_site(), gen, op_kind::gather, phase);
                box->set_wakeup([weak = weak_from_this()] {
                    if (auto p = weak.lock())
                    {
                        notify_shm_op(p);
                    }
                });
            }

            hpx::future<Result> start()
            {
                if (!claim_.acquire())
                {
                    return duplicate_generation<Result>();
                }
                auto future = promise_.get_future();
                try
                {
                    ensure_deliver_action_registered<T>();
                    ensure_deliver_action_registered<std::vector<T>>();
                    if (topo.local_size > 1)
                    {
                        if (topo.local_rank == 0)
                        {
                            listen(up_, msg_phase::shm_up_overflow);
                        }
                        else if (mode_ == mode::root_here_follower)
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
                if (mode_ == mode::follower)
                {
                    return false;
                }
                if (mode_ == mode::root_here_follower)
                {
                    return !down_received_.load(std::memory_order_relaxed) &&
                        topo.local_size > 1 && topo.local_rank > 0 &&
                        is_published(shm.down_slot(topo.local_rank, gen), gen);
                }
                for (std::uint32_t r = 1; r < topo.local_size; ++r)
                {
                    if (!received[r].load(std::memory_order_relaxed) &&
                        is_published(shm.up_slot(r, gen), gen))
                    {
                        return true;
                    }
                }
                return false;
            }

            bool collect()
            {
                return reduction_detail::collect_inputs(shm, gen,
                    op_kind::gather, inputs, received, remaining, up_,
                    input_error_);
            }

            std::vector<T> assemble_global()
            {
                std::vector<std::vector<T>> parts;
                if (topo.num_nodes > 1)
                {
                    parts = HPX_MOVE(inter_parts);
                }
                else
                {
                    parts.resize(1);
                    parts[0] = HPX_MOVE(inputs);
                }
                if (parts.size() != topo.num_nodes)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "shm::gather", "invalid node contribution count");
                }
                std::vector<T> values(topo.num_sites);
                for (std::uint32_t n = 0; n < topo.num_nodes; ++n)
                {
                    auto const& members = topo.node_members[n];
                    auto& part = parts[n];
                    if (part.size() != members.size())
                    {
                        HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                            "shm::gather", "invalid local contribution count");
                    }
                    for (std::size_t r = 0; r < members.size(); ++r)
                    {
                        values[members[r]] = HPX_MOVE(part[r]);
                    }
                }
                return values;
            }

            auto parts_callback()
            {
                return [weak = weak_from_this()](
                           std::vector<std::vector<T>>&& result,
                           std::exception_ptr ep) noexcept {
                    if (auto p = weak.lock())
                    {
                        auto& self = static_cast<gather_operation&>(*p);
                        try
                        {
                            self.inter_parts = HPX_MOVE(result);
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

            auto void_callback()
            {
                return
                    [weak = weak_from_this()](std::exception_ptr ep) noexcept {
                        if (auto p = weak.lock())
                        {
                            auto& self = static_cast<gather_operation&>(*p);
                            self.inter_error_ = HPX_MOVE(ep);
                            self.inter_node_done_.store(
                                true, std::memory_order_release);
                            notify_shm_op(p);
                        }
                    };
            }

            bool advance_follower()
            {
                if (!up_done_)
                {
                    if (!try_publish_value<T>(shm.up_slot(topo.local_rank, gen),
                            gen, op_kind::gather, inputs[0], 1))
                    {
                        send_overflow<T>(*eng, site(0), gen, op_kind::gather,
                            msg_phase::shm_up_overflow, inputs[0]);
                    }
                    up_done_ = true;
                }
                finish_void();
                return true;
            }

            bool advance_root_here_follower()
            {
                if (!up_done_)
                {
                    try
                    {
                        if (!try_publish_value<T>(
                                shm.up_slot(topo.local_rank, gen), gen,
                                op_kind::gather, inputs[0], 1))
                        {
                            send_overflow<T>(*eng, site(0), gen,
                                op_kind::gather, msg_phase::shm_up_overflow,
                                inputs[0]);
                        }
                    }
                    catch (...)
                    {
                        input_error_ = std::current_exception();
                        poison_local(extract_error_message(input_error_));
                    }
                    up_done_ = true;
                }
                std::vector<T> result{};
                bool ready = consume_value(shm.down_slot(topo.local_rank, gen),
                    gen, op_kind::gather, result);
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
                if (input_error_)
                {
                    fail(input_error_);
                    return true;
                }
                if (result.size() != topo.num_sites)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "shm::gather", "invalid gathered result size");
                }
                down_received_.store(true, std::memory_order_relaxed);
                finish_vector(HPX_MOVE(result));
                return true;
            }

            void finish_leader()
            {
                if (mode_ == mode::remote_leader)
                {
                    finish_void();
                    return;
                }
                std::vector<T> global = assemble_global();
                if (mode_ == mode::root_here_leader)
                {
                    finish_vector(HPX_MOVE(global));
                    return;
                }
                if (down_sent_)
                {
                    finish_void();
                    return;
                }
                if (try_publish_value<std::vector<T>>(
                        shm.down_slot(root_local_rank, gen), gen,
                        op_kind::gather, global, 1))
                {
                    down_sent_ = true;
                    finish_void();
                    return;
                }
                send_overflow<std::vector<T>>(*eng, topo.root_site, gen,
                    op_kind::gather, msg_phase::shm_down_overflow,
                    HPX_MOVE(global));
                down_sent_ = true;
                finish_void();
            }

            bool advance_leader()
            {
                if (!collect())
                {
                    return false;
                }
                if (input_error_)
                {
                    fail(input_error_);
                    return true;
                }
                if (!started_)
                {
                    if (topo.num_nodes > 1)
                    {
                        if (mode_ == mode::root_here_leader ||
                            mode_ == mode::root_node_leader)
                        {
                            execute_leader_parts<std::vector<T>>(eng,
                                eng->leader_program_for(op_kind::gather), gen,
                                op_kind::gather, HPX_MOVE(inputs),
                                parts_callback());
                        }
                        else
                        {
                            // Only the star's center has a complete set of
                            // parts. Senders consume their accumulator on the
                            // last send.
                            execute_leader_void<std::vector<T>>(eng,
                                eng->leader_program_for(op_kind::gather), gen,
                                op_kind::gather, HPX_MOVE(inputs), {},
                                void_callback());
                        }
                    }
                    started_ = true;
                }
                if (topo.num_nodes > 1)
                {
                    if (!inter_node_done_.load(std::memory_order_acquire))
                    {
                        return false;
                    }
                    if (inter_error_)
                    {
                        fail(inter_error_);
                        return true;
                    }
                }
                finish_leader();
                return true;
            }

            bool advance() override
            {
                if (mode_ == mode::follower)
                {
                    return advance_follower();
                }
                if (mode_ == mode::root_here_follower)
                {
                    return advance_root_here_follower();
                }
                return advance_leader();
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

            void finish_void()
            {
                release_boxes();
                if constexpr (std::is_void_v<Result>)
                {
                    promise_.set_value();
                }
                else
                {
                    promise_.set_value(Result{});
                }
                finished_ = true;
            }

            void finish_vector(std::vector<T>&& value)
            {
                release_boxes();
                if constexpr (std::is_void_v<Result>)
                {
                    (void) value;
                    promise_.set_value();
                }
                else
                {
                    promise_.set_value(HPX_MOVE(value));
                }
                finished_ = true;
            }

            void send_error(std::uint32_t rank, msg_phase phase,
                std::string const& msg) noexcept
            {
                try
                {
                    send_overflow_error(
                        *eng, site(rank), gen, op_kind::gather, phase, msg);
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
                if (mode_ == mode::root_here_follower ||
                    mode_ == mode::follower)
                {
                    if (!up_done_ &&
                        !try_publish_error(shm.up_slot(topo.local_rank, gen),
                            gen, op_kind::gather, msg, 1))
                    {
                        send_error(0, msg_phase::shm_up_overflow, msg);
                    }
                    return;
                }
                if (mode_ == mode::root_node_leader && !down_sent_ &&
                    !try_publish_error(shm.down_slot(root_local_rank, gen), gen,
                        op_kind::gather, msg, 1))
                {
                    send_error(
                        root_local_rank, msg_phase::shm_down_overflow, msg);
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
                    poison_leaders(*eng, topo, op_kind::gather, gen, msg);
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
            hpx::promise<Result> promise_;
        };

        template <typename T>
        struct all_gather_operation final : shm_op_base
        {
            std::shared_ptr<collective_engine> const eng;
            shm_state const& shm;
            shm_topology const& topo;
            std::uint64_t const gen;
            generation_claim claim_{*eng, gen, op_kind::all_gather};
            std::vector<T> inputs;
            std::vector<std::atomic<bool>> received;
            std::uint32_t remaining;
            std::shared_ptr<overflow_box<T>> up_;
            std::shared_ptr<overflow_box<std::vector<T>>> down_;
            std::atomic<bool> inter_node_done_{false};
            std::exception_ptr input_error_;
            std::exception_ptr inter_error_;
            std::vector<std::vector<T>> inter_parts;
            std::uint32_t next_down_ = 1;
            bool up_done_ = false;
            bool started_ = false;
            bool finished_ = false;

            all_gather_operation(std::shared_ptr<collective_engine> e, T value,
                std::uint64_t generation)
              : eng(HPX_MOVE(e))
              , shm(*eng->shm())
              , topo(shm.topo)
              , gen(generation)
              , inputs(topo.local_rank == 0 ? topo.local_size : 1)
              , received(inputs.size())
              , remaining(topo.local_rank == 0 ? topo.local_size - 1 : 0)
            {
                inputs[0] = HPX_MOVE(value);
            }

            std::uint32_t site(std::uint32_t rank) const noexcept
            {
                return topo.node_members[topo.this_node][rank];
            }

            template <typename U>
            void listen(std::shared_ptr<overflow_box<U>>& box, msg_phase phase)
            {
                box = acquire_overflow_box<U>(eng->key(), eng->this_site(), gen,
                    op_kind::all_gather, phase);
                box->set_wakeup([weak = weak_from_this()] {
                    if (auto p = weak.lock())
                    {
                        notify_shm_op(p);
                    }
                });
            }

            hpx::future<std::vector<T>> start()
            {
                if (!claim_.acquire())
                {
                    return duplicate_generation<std::vector<T>>();
                }
                auto future = promise_.get_future();
                try
                {
                    ensure_deliver_action_registered<T>();
                    ensure_deliver_action_registered<std::vector<T>>();
                    if (topo.local_size > 1)
                    {
                        if (topo.local_rank == 0)
                        {
                            listen(up_, msg_phase::shm_up_overflow);
                        }
                        else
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
                if (topo.local_rank != 0)
                {
                    return !received[0].load(std::memory_order_relaxed) &&
                        topo.local_size > 1 &&
                        is_published(shm.bcast_slot(gen), gen);
                }
                for (std::uint32_t r = 1; r < topo.local_size; ++r)
                {
                    if (!received[r].load(std::memory_order_relaxed) &&
                        is_published(shm.up_slot(r, gen), gen))
                    {
                        return true;
                    }
                }
                return false;
            }

            bool collect()
            {
                return reduction_detail::collect_inputs(shm, gen,
                    op_kind::all_gather, inputs, received, remaining, up_,
                    input_error_);
            }

            auto parts_callback()
            {
                return [weak = weak_from_this()](
                           std::vector<std::vector<T>>&& result,
                           std::exception_ptr ep) noexcept {
                    if (auto p = weak.lock())
                    {
                        auto& self = static_cast<all_gather_operation&>(*p);
                        try
                        {
                            self.inter_parts = HPX_MOVE(result);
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

            std::vector<T> assemble_global()
            {
                if (inter_parts.size() != topo.num_nodes)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "shm::all_gather", "invalid node contribution count");
                }
                std::vector<T> values(topo.num_sites);
                for (std::uint32_t n = 0; n < topo.num_nodes; ++n)
                {
                    auto const& members = topo.node_members[n];
                    auto& part = inter_parts[n];
                    if (part.size() != members.size())
                    {
                        HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                            "shm::all_gather",
                            "invalid local contribution count");
                    }
                    for (std::size_t r = 0; r < members.size(); ++r)
                    {
                        values[members[r]] = HPX_MOVE(part[r]);
                    }
                }
                return values;
            }

            void fan_out(std::vector<T>& value)
            {
                if (topo.local_size == 1 || next_down_ != 1)
                {
                    return;
                }
                if (try_publish_value<std::vector<T>>(shm.bcast_slot(gen), gen,
                        op_kind::all_gather, value, topo.local_size - 1))
                {
                    next_down_ = topo.local_size;
                    return;
                }
                auto shared = std::make_shared<std::vector<T> const>(value);
                for (; next_down_ < topo.local_size; ++next_down_)
                {
                    send_overflow_shared<std::vector<T>>(*eng, site(next_down_),
                        gen, op_kind::all_gather, msg_phase::shm_down_overflow,
                        shared);
                }
            }

            bool advance_leader()
            {
                if (!collect())
                {
                    return false;
                }
                if (input_error_)
                {
                    fail(input_error_);
                    return true;
                }
                if (!started_)
                {
                    if (topo.num_nodes > 1)
                    {
                        execute_leader_parts<std::vector<T>>(eng,
                            eng->leader_program_for(op_kind::all_gather), gen,
                            op_kind::all_gather, HPX_MOVE(inputs),
                            parts_callback());
                    }
                    else
                    {
                        inter_parts.clear();
                        inter_parts.push_back(HPX_MOVE(inputs));
                    }
                    started_ = true;
                }
                if (topo.num_nodes > 1)
                {
                    if (!inter_node_done_.load(std::memory_order_acquire))
                    {
                        return false;
                    }
                    if (inter_error_)
                    {
                        fail(inter_error_);
                        return true;
                    }
                }
                std::vector<T> global = assemble_global();
                fan_out(global);
                finish_result(HPX_MOVE(global));
                return true;
            }

            bool advance_follower()
            {
                if (!up_done_)
                {
                    try
                    {
                        if (!try_publish_value<T>(
                                shm.up_slot(topo.local_rank, gen), gen,
                                op_kind::all_gather, inputs[0], 1))
                        {
                            send_overflow<T>(*eng, site(0), gen,
                                op_kind::all_gather, msg_phase::shm_up_overflow,
                                inputs[0]);
                        }
                    }
                    catch (...)
                    {
                        input_error_ = std::current_exception();
                        poison_local(extract_error_message(input_error_));
                    }
                    up_done_ = true;
                }
                std::vector<T> result{};
                bool ready = consume_value(
                    shm.bcast_slot(gen), gen, op_kind::all_gather, result);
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
                if (input_error_)
                {
                    fail(input_error_);
                    return true;
                }
                if (result.size() != topo.num_sites)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "shm::all_gather", "invalid gathered result size");
                }
                received[0].store(true, std::memory_order_relaxed);
                finish_result(HPX_MOVE(result));
                return true;
            }

            bool advance() override
            {
                if (topo.local_rank != 0)
                {
                    return advance_follower();
                }
                return advance_leader();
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

            void finish_result(std::vector<T>&& value)
            {
                release_boxes();
                promise_.set_value(HPX_MOVE(value));
                finished_ = true;
            }

            void send_error(std::uint32_t rank, msg_phase phase,
                std::string const& msg) noexcept
            {
                try
                {
                    send_overflow_error(
                        *eng, site(rank), gen, op_kind::all_gather, phase, msg);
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
                    if (!up_done_ &&
                        !try_publish_error(shm.up_slot(topo.local_rank, gen),
                            gen, op_kind::all_gather, msg, 1))
                    {
                        send_error(0, msg_phase::shm_up_overflow, msg);
                    }
                    return;
                }
                if (next_down_ == 1 &&
                    try_publish_error(shm.bcast_slot(gen), gen,
                        op_kind::all_gather, msg, topo.local_size - 1))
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
                    poison_leaders(*eng, topo, op_kind::all_gather, gen, msg);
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
            hpx::promise<std::vector<T>> promise_;
        };
    }    // namespace gather_detail

    /// Collect contributions in logical site order at the communicator root.
    HPX_CXX_EXPORT template <typename T>
        requires is_shm_bitwise_scalar_v<T>
    hpx::future<std::vector<T>> gather_here(
        std::shared_ptr<collective_engine> eng, T val, std::uint64_t gen)
    {
        if (!eng || !eng->has_shm() || !eng->shm() || gen == 0 ||
            gen == shm_slot_header::writing_state)
        {
            return hpx::make_exceptional_future<std::vector<T>>(
                HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                    "engine::shm::gather_here",
                    "invalid SHM gather engine or generation"));
        }
        auto op = std::make_shared<
            gather_detail::gather_operation<T, std::vector<T>>>(
            HPX_MOVE(eng), HPX_MOVE(val), gen);
        return op->start();
    }

    /// Contribute one value to the communicator root.
    HPX_CXX_EXPORT template <typename T>
        requires is_shm_bitwise_scalar_v<T>
    hpx::future<void> gather_there(
        std::shared_ptr<collective_engine> eng, T val, std::uint64_t gen)
    {
        if (!eng || !eng->has_shm() || !eng->shm() || gen == 0 ||
            gen == shm_slot_header::writing_state)
        {
            return hpx::make_exceptional_future<void>(HPX_GET_EXCEPTION(
                hpx::error::bad_parameter, "engine::shm::gather_there",
                "invalid SHM gather engine or generation"));
        }
        auto op = std::make_shared<gather_detail::gather_operation<T, void>>(
            HPX_MOVE(eng), HPX_MOVE(val), gen);
        return op->start();
    }

    /// Collect contributions in logical site order at every site.
    HPX_CXX_EXPORT template <typename T>
        requires is_shm_bitwise_scalar_v<T>
    hpx::future<std::vector<T>> all_gather(
        std::shared_ptr<collective_engine> eng, T val, std::uint64_t gen)
    {
        if (!eng || !eng->has_shm() || !eng->shm() || gen == 0 ||
            gen == shm_slot_header::writing_state)
        {
            return hpx::make_exceptional_future<std::vector<T>>(
                HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                    "engine::shm::all_gather",
                    "invalid SHM all_gather engine or generation"));
        }
        auto op = std::make_shared<gather_detail::all_gather_operation<T>>(
            HPX_MOVE(eng), HPX_MOVE(val), gen);
        return op->start();
    }
}    // namespace hpx::collectives::detail::engine::shm

#endif    // HPX_COLLECTIVES_HAVE_SHARED_MEMORY
