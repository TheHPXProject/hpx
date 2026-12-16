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

    namespace exchange_detail {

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
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter, "shm::exchange",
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

        template <typename T>
        struct scatter_operation final : shm_op_base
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
            generation_claim claim_{*eng, gen, op_kind::scatter};
            mode const mode_;
            std::uint32_t const root_local_rank;
            std::optional<std::vector<T>> vals;
            std::vector<std::vector<T>> chunks;
            std::optional<std::vector<T>> node_vals;
            std::shared_ptr<overflow_box<std::vector<T>>> up_;
            std::shared_ptr<overflow_box<T>> down_;
            std::atomic<bool> received_up_{false};
            std::atomic<bool> received_down_{false};
            std::atomic<bool> inter_node_done_{false};
            std::exception_ptr inter_error_;
            std::optional<std::vector<T>> inter_result;
            std::uint32_t next_down_ = 1;
            bool chunks_built_ = false;
            bool up_done_ = false;
            bool started_ = false;
            bool finished_ = false;
            std::exception_ptr input_error_;

            scatter_operation(std::shared_ptr<collective_engine> e,
                std::optional<std::vector<T>> vals_in, std::uint64_t generation)
              : eng(HPX_MOVE(e))
              , shm(*eng->shm())
              , topo(shm.topo)
              , gen(generation)
              , mode_(classify(topo))
              , root_local_rank(topo.site_to_local_rank[topo.root_site])
              , vals(HPX_MOVE(vals_in))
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
                box = acquire_overflow_box<U>(
                    eng->key(), eng->this_site(), gen, op_kind::scatter, phase);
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
                    if (mode_ == mode::root_leader ||
                        mode_ == mode::root_follower)
                    {
                        if (!vals || vals->size() != topo.num_sites)
                        {
                            input_error_ = HPX_GET_EXCEPTION(
                                hpx::error::bad_parameter,
                                "engine::shm::scatter",
                                "scatter input size must match the number of "
                                "sites");
                        }
                    }
                    ensure_deliver_action_registered<T>();
                    ensure_deliver_action_registered<std::vector<T>>();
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
                    return !received_down_.load(std::memory_order_relaxed) &&
                        topo.local_size > 1 &&
                        is_published(shm.down_slot(topo.local_rank, gen), gen);
                }
                return false;
            }

            std::vector<std::vector<T>> pack_chunks(
                std::vector<T> const& source)
            {
                if (source.size() != topo.num_sites)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "shm::scatter",
                        "scatter input size must match the number of sites");
                }
                std::vector<std::vector<T>> result(topo.num_nodes);
                for (std::uint32_t n = 0; n < topo.num_nodes; ++n)
                {
                    auto const& members = topo.node_members[n];
                    auto& chunk = result[n];
                    chunk.reserve(members.size());
                    for (auto const s : members)
                    {
                        chunk.push_back(source[s]);
                    }
                }
                return result;
            }

            auto leader_callback()
            {
                return [weak = weak_from_this()](
                           std::optional<std::vector<T>>&& result,
                           std::exception_ptr ep) noexcept {
                    if (auto p = weak.lock())
                    {
                        auto& self = static_cast<scatter_operation&>(*p);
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

            bool distribute_and_finish()
            {
                if (!node_vals)
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "shm::scatter",
                        "scatter leader completed without a local chunk");
                }
                auto& chunk = *node_vals;
                if (chunk.size() != topo.local_size)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "shm::scatter",
                        "scatter chunk size does not match local size");
                }
                for (; next_down_ < topo.local_size; ++next_down_)
                {
                    auto const rank = next_down_;
                    if (!try_publish_value<T>(shm.down_slot(rank, gen), gen,
                            op_kind::scatter, chunk[rank], 1))
                    {
                        send_overflow<T>(*eng, site(rank), gen,
                            op_kind::scatter, msg_phase::shm_down_overflow,
                            chunk[rank]);
                    }
                }
                T result = HPX_MOVE(chunk[0]);
                node_vals.reset();
                finish_value(HPX_MOVE(result));
                return true;
            }

            bool advance_root_leader_body()
            {
                if (!chunks_built_)
                {
                    if (!vals)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                            "shm::scatter",
                            "scatter leader started without input");
                    }
                    chunks = pack_chunks(*vals);
                    vals.reset();
                    chunks_built_ = true;
                }
                if (topo.num_nodes > 1)
                {
                    if (!started_)
                    {
                        execute_leader_value<std::vector<T>>(eng,
                            eng->leader_program_for(op_kind::scatter), gen,
                            op_kind::scatter, std::nullopt, {},
                            leader_callback(), HPX_MOVE(chunks), true);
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
                            "shm::scatter", "scatter leader returned no chunk");
                    }
                    node_vals.emplace(HPX_MOVE(*inter_result));
                    inter_result.reset();
                }
                else
                {
                    if (chunks.size() != 1)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                            "shm::scatter", "invalid single-node chunks");
                    }
                    node_vals.emplace(HPX_MOVE(chunks[0]));
                }
                return distribute_and_finish();
            }

            bool advance_remote_leader()
            {
                if (!started_)
                {
                    execute_leader_value<std::vector<T>>(eng,
                        eng->leader_program_for(op_kind::scatter), gen,
                        op_kind::scatter, std::nullopt, {}, leader_callback());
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
                        "shm::scatter", "scatter leader returned no chunk");
                }
                node_vals.emplace(HPX_MOVE(*inter_result));
                inter_result.reset();
                return distribute_and_finish();
            }

            bool advance_root_node_leader()
            {
                if (!received_up_.load(std::memory_order_acquire))
                {
                    std::vector<T> up_vals;
                    bool ready =
                        consume_value(shm.up_slot(root_local_rank, gen), gen,
                            op_kind::scatter, up_vals);
                    if (up_ && up_->has_any())
                    {
                        for (auto& item : up_->take_all())
                        {
                            check_arrival(
                                item, !ready && item.sender == topo.root_site);
                            up_vals = HPX_MOVE(*item.value);
                            ready = true;
                        }
                    }
                    if (!ready)
                    {
                        return false;
                    }
                    received_up_.store(true, std::memory_order_relaxed);
                    vals.emplace(HPX_MOVE(up_vals));
                }
                return advance_root_leader_body();
            }

            void send_root_input()
            {
                if (!vals)
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "shm::scatter", "root follower started without input");
                }
                bool const published = try_publish_value<std::vector<T>>(
                    shm.up_slot(topo.local_rank, gen), gen, op_kind::scatter,
                    *vals, 1);
                if (!published)
                {
                    std::vector<T> payload = HPX_MOVE(*vals);
                    vals.reset();
                    send_overflow<std::vector<T>>(*eng, site(0), gen,
                        op_kind::scatter, msg_phase::shm_up_overflow,
                        HPX_MOVE(payload));
                }
                else
                {
                    vals.reset();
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
                T result{};
                bool ready = consume_value(shm.down_slot(topo.local_rank, gen),
                    gen, op_kind::scatter, result);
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
                received_down_.store(true, std::memory_order_relaxed);
                finish_value(HPX_MOVE(result));
                return true;
            }

            bool advance_follower()
            {
                T result{};
                bool ready = consume_value(shm.down_slot(topo.local_rank, gen),
                    gen, op_kind::scatter, result);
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
                received_down_.store(true, std::memory_order_relaxed);
                finish_value(HPX_MOVE(result));
                return true;
            }

            bool advance() override
            {
                // A failing sender still consumes its leader's reply so the
                // slot can be reused when the generation wraps.
                if (input_error_ && topo.local_rank != 0 && !up_done_)
                {
                    poison_local(extract_error_message(input_error_));
                    up_done_ = true;
                }
                if (input_error_ && topo.local_rank == 0)
                {
                    fail(input_error_);
                    return true;
                }
                switch (mode_)
                {
                case mode::root_leader:
                    return advance_root_leader_body();
                case mode::root_follower:
                    return advance_root_follower();
                case mode::root_node_leader:
                    return advance_root_node_leader();
                case mode::remote_leader:
                    return advance_remote_leader();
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

            void finish_value(T&& value)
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
                        *eng, site(rank), gen, op_kind::scatter, phase, msg);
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
                if (mode_ == mode::root_follower)
                {
                    if (!up_done_ &&
                        !try_publish_error(shm.up_slot(topo.local_rank, gen),
                            gen, op_kind::scatter, msg, 1))
                    {
                        send_error(0, msg_phase::shm_up_overflow, msg);
                    }
                    return;
                }
                if (mode_ == mode::follower)
                {
                    return;
                }
                if (mode_ == mode::root_leader ||
                    mode_ == mode::root_node_leader ||
                    mode_ == mode::remote_leader)
                {
                    for (auto r = next_down_; r < topo.local_size; ++r)
                    {
                        if (!try_publish_error(shm.down_slot(r, gen), gen,
                                op_kind::scatter, msg, 1))
                        {
                            send_error(r, msg_phase::shm_down_overflow, msg);
                        }
                    }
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
                    poison_leaders(*eng, topo, op_kind::scatter, gen, msg);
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

        template <typename T>
        struct all_to_all_operation final : shm_op_base
        {
            std::shared_ptr<collective_engine> const eng;
            shm_state const& shm;
            shm_topology const& topo;
            std::uint64_t const gen;
            generation_claim claim_{*eng, gen, op_kind::all_to_all};
            bool const valid_size;
            std::vector<std::vector<T>> local_inputs;
            std::optional<std::vector<T>> pub_vals;
            std::vector<std::atomic<bool>> received;
            std::uint32_t remaining;
            std::shared_ptr<overflow_box<std::vector<T>>> up_;
            std::shared_ptr<overflow_box<std::vector<T>>> down_;
            std::atomic<bool> received_down_{false};
            std::atomic<bool> inter_node_done_{false};
            std::exception_ptr inter_error_;
            std::vector<std::vector<T>> inter_parts;
            std::vector<std::vector<T>> out_vals;
            std::uint32_t next_down_ = 1;
            bool up_done_ = false;
            bool started_ = false;
            bool finished_ = false;
            std::exception_ptr input_error_;

            all_to_all_operation(std::shared_ptr<collective_engine> e,
                std::vector<T> vals, std::uint64_t generation)
              : eng(HPX_MOVE(e))
              , shm(*eng->shm())
              , topo(shm.topo)
              , gen(generation)
              , valid_size(vals.size() == topo.num_sites)
              , local_inputs(topo.local_rank == 0 ? topo.local_size : 0)
              , received(topo.local_rank == 0 ? topo.local_size : 0)
              , remaining(topo.local_rank == 0 ? topo.local_size - 1 : 0)
            {
                if (topo.local_rank == 0)
                {
                    local_inputs[0] = HPX_MOVE(vals);
                }
                else
                {
                    pub_vals.emplace(HPX_MOVE(vals));
                }
            }

            std::uint32_t site(std::uint32_t rank) const noexcept
            {
                return topo.node_members[topo.this_node][rank];
            }

            template <typename U>
            void listen(std::shared_ptr<overflow_box<U>>& box, msg_phase phase)
            {
                box = acquire_overflow_box<U>(eng->key(), eng->this_site(), gen,
                    op_kind::all_to_all, phase);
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
                    if (!valid_size)
                    {
                        input_error_ = HPX_GET_EXCEPTION(
                            hpx::error::bad_parameter,
                            "engine::shm::all_to_all",
                            "all_to_all input size must match the number of "
                            "sites");
                    }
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
                    return !received_down_.load(std::memory_order_relaxed) &&
                        topo.local_size > 1 &&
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

            void validate_input(std::vector<T> const& value)
            {
                if (value.size() != topo.num_sites)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "shm::all_to_all",
                        "all_to_all input size must match the number of sites");
                }
            }

            bool collect()
            {
                if (remaining != 0)
                {
                    for (std::uint32_t r = 1; r < topo.local_size; ++r)
                    {
                        if (received[r].load(std::memory_order_relaxed))
                        {
                            continue;
                        }
                        try
                        {
                            if (!consume_value(shm.up_slot(r, gen), gen,
                                    op_kind::all_to_all, local_inputs[r]))
                            {
                                continue;
                            }
                            validate_input(local_inputs[r]);
                        }
                        catch (...)
                        {
                            if (!input_error_)
                            {
                                input_error_ = std::current_exception();
                            }
                        }
                        received[r].store(true, std::memory_order_relaxed);
                        --remaining;
                    }
                }
                if (up_ && up_->has_any())
                {
                    for (auto& item : up_->take_all())
                    {
                        auto const sender = item.sender;
                        if (sender >= topo.num_sites ||
                            topo.site_to_node[sender] != topo.this_node ||
                            sender == topo.this_site)
                        {
                            if (!input_error_)
                            {
                                input_error_ =
                                    HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                                        "shm::all_to_all",
                                        "unexpected SHM overflow sender");
                            }
                            continue;
                        }
                        auto const r = topo.site_to_local_rank[sender];
                        if (received[r].load(std::memory_order_relaxed))
                        {
                            if (!input_error_)
                            {
                                input_error_ =
                                    HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                                        "shm::all_to_all",
                                        "duplicate SHM overflow arrival");
                            }
                            continue;
                        }
                        try
                        {
                            check_arrival(item, true);
                            validate_input(*item.value);
                            local_inputs[r] = HPX_MOVE(*item.value);
                        }
                        catch (...)
                        {
                            if (!input_error_)
                            {
                                input_error_ = std::current_exception();
                            }
                        }
                        received[r].store(true, std::memory_order_relaxed);
                        --remaining;
                    }
                }
                return remaining == 0;
            }

            auto parts_callback()
            {
                return [weak = weak_from_this()](
                           std::vector<std::vector<T>>&& result,
                           std::exception_ptr ep) noexcept {
                    if (auto p = weak.lock())
                    {
                        auto& self = static_cast<all_to_all_operation&>(*p);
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

            std::vector<std::vector<T>> pack_chunks()
            {
                std::vector<std::vector<T>> chunks(topo.num_nodes);
                for (std::uint32_t dn = 0; dn < topo.num_nodes; ++dn)
                {
                    auto const& members = topo.node_members[dn];
                    auto& chunk = chunks[dn];
                    chunk.reserve(static_cast<std::size_t>(topo.local_size) *
                        members.size());
                    for (std::uint32_t r = 0; r < topo.local_size; ++r)
                    {
                        for (auto const dest_site : members)
                        {
                            chunk.push_back(local_inputs[r][dest_site]);
                        }
                    }
                }
                return chunks;
            }

            std::vector<std::vector<T>> transpose_local()
            {
                auto const& members = topo.node_members[0];
                if (members.size() != topo.local_size)
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "shm::all_to_all", "invalid single-node topology");
                }
                std::vector<std::vector<T>> out(topo.local_size);
                for (std::uint32_t dr = 0; dr < topo.local_size; ++dr)
                {
                    out[dr].resize(topo.num_sites);
                    auto const dest_site = members[dr];
                    for (std::uint32_t src_site = 0; src_site < topo.num_sites;
                        ++src_site)
                    {
                        auto const src_rank = topo.site_to_local_rank[src_site];
                        out[dr][src_site] = local_inputs[src_rank][dest_site];
                    }
                }
                return out;
            }

            std::vector<std::vector<T>> assemble_outputs()
            {
                auto parts = HPX_MOVE(inter_parts);
                if (parts.size() != topo.num_nodes)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "shm::all_to_all", "invalid node contribution count");
                }
                std::vector<std::vector<T>> out(topo.local_size);
                for (auto& values : out)
                {
                    values.resize(topo.num_sites);
                }
                for (std::uint32_t sn = 0; sn < topo.num_nodes; ++sn)
                {
                    auto const& members = topo.node_members[sn];
                    auto const s_len = members.size();
                    auto& part = parts[sn];
                    if (part.size() !=
                        s_len * static_cast<std::size_t>(topo.local_size))
                    {
                        HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                            "shm::all_to_all", "invalid node chunk size");
                    }
                    for (std::size_t sr = 0; sr < s_len; ++sr)
                    {
                        auto const src_site = members[sr];
                        auto const base =
                            sr * static_cast<std::size_t>(topo.local_size);
                        for (std::uint32_t dr = 0; dr < topo.local_size; ++dr)
                        {
                            out[dr][src_site] = part[base + dr];
                        }
                    }
                }
                return out;
            }

            bool distribute_and_finish()
            {
                if (out_vals.size() != topo.local_size)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "shm::all_to_all", "invalid output vector count");
                }
                for (; next_down_ < topo.local_size; ++next_down_)
                {
                    auto const rank = next_down_;
                    if (!try_publish_value<std::vector<T>>(
                            shm.down_slot(rank, gen), gen, op_kind::all_to_all,
                            out_vals[rank], 1))
                    {
                        std::vector<T> payload = HPX_MOVE(out_vals[rank]);
                        send_overflow<std::vector<T>>(*eng, site(rank), gen,
                            op_kind::all_to_all, msg_phase::shm_down_overflow,
                            HPX_MOVE(payload));
                    }
                }
                std::vector<T> own = HPX_MOVE(out_vals[0]);
                out_vals.clear();
                finish_result(HPX_MOVE(own));
                return true;
            }

            bool advance_leader()
            {
                // Drain all local rows before propagating a failure, including
                // rows published after the first error.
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
                        auto chunks = pack_chunks();
                        execute_leader_parts<std::vector<T>>(eng,
                            eng->leader_program_for(op_kind::all_to_all), gen,
                            op_kind::all_to_all, std::nullopt, parts_callback(),
                            HPX_MOVE(chunks), true);
                    }
                    else
                    {
                        out_vals = transpose_local();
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
                    out_vals = assemble_outputs();
                }
                return distribute_and_finish();
            }

            bool advance_follower()
            {
                if (!up_done_)
                {
                    try
                    {
                        if (!pub_vals)
                        {
                            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                                "shm::all_to_all",
                                "all_to_all follower started without input");
                        }
                        bool const published =
                            try_publish_value<std::vector<T>>(
                                shm.up_slot(topo.local_rank, gen), gen,
                                op_kind::all_to_all, *pub_vals, 1);
                        if (!published)
                        {
                            std::vector<T> payload = HPX_MOVE(*pub_vals);
                            pub_vals.reset();
                            send_overflow<std::vector<T>>(*eng, site(0), gen,
                                op_kind::all_to_all, msg_phase::shm_up_overflow,
                                HPX_MOVE(payload));
                        }
                        else
                        {
                            pub_vals.reset();
                        }
                    }
                    catch (...)
                    {
                        pub_vals.reset();
                        input_error_ = std::current_exception();
                        poison_local(extract_error_message(input_error_));
                    }
                    up_done_ = true;
                }
                std::vector<T> result{};
                bool ready = consume_value(shm.down_slot(topo.local_rank, gen),
                    gen, op_kind::all_to_all, result);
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
                received_down_.store(true, std::memory_order_relaxed);
                if (input_error_)
                {
                    fail(input_error_);
                    return true;
                }
                validate_input(result);
                finish_result(HPX_MOVE(result));
                return true;
            }

            bool advance() override
            {
                // A failing sender still consumes its leader's reply so the
                // slot can be reused when the generation wraps.
                if (input_error_ && topo.local_rank != 0 && !up_done_)
                {
                    poison_local(extract_error_message(input_error_));
                    up_done_ = true;
                }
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
                        *eng, site(rank), gen, op_kind::all_to_all, phase, msg);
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
                            gen, op_kind::all_to_all, msg, 1))
                    {
                        send_error(0, msg_phase::shm_up_overflow, msg);
                    }
                    return;
                }
                for (auto r = next_down_; r < topo.local_size; ++r)
                {
                    if (!try_publish_error(shm.down_slot(r, gen), gen,
                            op_kind::all_to_all, msg, 1))
                    {
                        send_error(r, msg_phase::shm_down_overflow, msg);
                    }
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
                    poison_leaders(*eng, topo, op_kind::all_to_all, gen, msg);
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
    }    // namespace exchange_detail

    /// Distribute one element per site and return the root element.
    HPX_CXX_EXPORT template <typename T>
        requires is_shm_bitwise_scalar_v<T>
    hpx::future<T> scatter_to(std::shared_ptr<collective_engine> eng,
        std::vector<T> vals, std::uint64_t gen)
    {
        if (!eng || !eng->has_shm() || !eng->shm() || gen == 0 ||
            gen == shm_slot_header::writing_state)
        {
            return hpx::make_exceptional_future<T>(HPX_GET_EXCEPTION(
                hpx::error::bad_parameter, "engine::shm::scatter_to",
                "invalid SHM scatter engine or generation"));
        }
        auto op = std::make_shared<exchange_detail::scatter_operation<T>>(
            HPX_MOVE(eng), std::optional<std::vector<T>>(HPX_MOVE(vals)), gen);
        return op->start();
    }

    /// Receive the element addressed to this site.
    HPX_CXX_EXPORT template <typename T>
        requires is_shm_bitwise_scalar_v<T>
    hpx::future<T> scatter_from(
        std::shared_ptr<collective_engine> eng, std::uint64_t gen)
    {
        if (!eng || !eng->has_shm() || !eng->shm() || gen == 0 ||
            gen == shm_slot_header::writing_state)
        {
            return hpx::make_exceptional_future<T>(HPX_GET_EXCEPTION(
                hpx::error::bad_parameter, "engine::shm::scatter_from",
                "invalid SHM scatter engine or generation"));
        }
        auto op = std::make_shared<exchange_detail::scatter_operation<T>>(
            HPX_MOVE(eng), std::optional<std::vector<T>>{}, gen);
        return op->start();
    }

    /// Exchange one element per destination and return in sender order.
    HPX_CXX_EXPORT template <typename T>
        requires is_shm_bitwise_scalar_v<T>
    hpx::future<std::vector<T>> all_to_all(
        std::shared_ptr<collective_engine> eng, std::vector<T> vals,
        std::uint64_t gen)
    {
        if (!eng || !eng->has_shm() || !eng->shm() || gen == 0 ||
            gen == shm_slot_header::writing_state)
        {
            return hpx::make_exceptional_future<std::vector<T>>(
                HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                    "engine::shm::all_to_all",
                    "invalid SHM all_to_all engine or generation"));
        }
        auto op = std::make_shared<exchange_detail::all_to_all_operation<T>>(
            HPX_MOVE(eng), HPX_MOVE(vals), gen);
        return op->start();
    }
}    // namespace hpx::collectives::detail::engine::shm

#endif    // HPX_COLLECTIVES_HAVE_SHARED_MEMORY
