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

    // Claim independently of the overflow boxes, even on single-site nodes.
    // Uses canonical shm_claim_kind so concurrent cross-kind collectives on
    // the same generation cannot collide on shared ring slots.
    struct generation_claim
    {
        generation_claim(
            collective_engine const& eng, std::uint64_t gen, op_kind kind)
          : claim_key{eng.key(), eng.this_site(), gen, shm_claim_kind,
                msg_phase::shm_claim}
          , inter_node_kind_{kind}
        {
        }

        generation_claim(generation_claim const&) = delete;
        generation_claim& operator=(generation_claim const&) = delete;

        bool acquire()
        {
            claimed_ = registry_claim_once(claim_key);
            return claimed_;
        }

        void release() noexcept
        {
            if (claimed_)
            {
                claimed_ = false;
                registry_release_claim(claim_key);
            }
        }

        void cancel_inter_node() const noexcept
        {
            auto key = claim_key;
            key.kind = inter_node_kind_;
            key.phase = msg_phase::inter_node;
            registry_cancel_entry(key);
        }

        ~generation_claim()
        {
            release();
        }

    private:
        registry_key const claim_key;
        op_kind const inter_node_kind_;
        bool claimed_ = false;
    };

    template <typename Result>
    hpx::future<Result> duplicate_generation()
    {
        return hpx::make_exceptional_future<Result>(
            HPX_GET_EXCEPTION(hpx::error::invalid_status, "engine::shm::start",
                "duplicate or retired SHM collective generation"));
    }

    namespace reduction_detail {

        template <typename T>
        bool publish(shm_slot slot, std::uint64_t gen, op_kind kind,
            T const& value, std::uint32_t readers = 1) noexcept
        {
            if constexpr (std::is_same_v<T, empty_payload>)
            {
                return try_publish(
                    slot, gen, kind, msg_flags::none, nullptr, 0, readers);
            }
            else
            {
                return try_publish_value(slot, gen, kind, value, readers);
            }
        }

        template <typename T>
        bool consume(shm_slot slot, std::uint64_t gen, op_kind kind, T& value)
        {
            msg_flags flags{};
            std::size_t bytes = 0;
            std::string msg;
            bool const ready = try_consume(
                slot, gen, kind, flags, bytes,
                [&](std::byte const* data, std::size_t size) {
                    if constexpr (std::is_same_v<T, empty_payload>)
                    {
                        if (size != 0)
                        {
                            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                                "shm::consume", "invalid barrier payload");
                        }
                    }
                    else
                    {
                        value = shm_decode<T>(data, size);
                    }
                },
                &msg);
            if (ready && flags == msg_flags::error)
            {
                std::rethrow_exception(make_remote_error_exception(msg));
            }
            return ready;
        }

        template <typename U>
        void validate_arrival(overflow_arrival<U> const& item, bool expected)
        {
            if (item.is_error)
            {
                std::rethrow_exception(
                    make_remote_error_exception(item.error_msg));
            }
            if (!expected || !item.value)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter, "shm::operation",
                    "unexpected or duplicate contribution");
            }
        }

        // Even after an error, drain one contribution per follower so that
        // later generations can reuse every slot.
        template <typename T>
        bool collect_inputs(shm_state const& shm, std::uint64_t gen,
            op_kind kind, std::vector<T>& inputs,
            std::vector<std::atomic<bool>>& received, std::uint32_t& remaining,
            std::shared_ptr<overflow_box<T>> const& up,
            std::exception_ptr& input_error)
        {
            auto const& topo = shm.topo;
            auto record_error = [&]() noexcept {
                if (!input_error)
                {
                    input_error = std::current_exception();
                }
            };
            for (std::uint32_t r = 1; remaining != 0 && r < topo.local_size;
                ++r)
            {
                if (received[r].load(std::memory_order_relaxed))
                {
                    continue;
                }
                try
                {
                    if (!consume(shm.up_slot(r, gen), gen, kind, inputs[r]))
                    {
                        continue;
                    }
                }
                catch (...)
                {
                    record_error();
                }
                received[r].store(true, std::memory_order_relaxed);
                --remaining;
            }
            if (up && up->has_any())
            {
                for (auto& item : up->take_all())
                {
                    auto const sender = item.sender;
                    if (sender >= topo.num_sites ||
                        topo.site_to_node[sender] != topo.this_node ||
                        sender == topo.this_site ||
                        received[topo.site_to_local_rank[sender]].load(
                            std::memory_order_relaxed))
                    {
                        if (!input_error)
                        {
                            input_error =
                                HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                                    "shm::collect_inputs",
                                    "unexpected or duplicate contribution");
                        }
                        continue;
                    }
                    auto const r = topo.site_to_local_rank[sender];
                    try
                    {
                        validate_arrival(item, true);
                        inputs[r] = HPX_MOVE(*item.value);
                    }
                    catch (...)
                    {
                        record_error();
                    }
                    received[r].store(true, std::memory_order_relaxed);
                    --remaining;
                }
            }
            return remaining == 0;
        }

        // The progress driver serializes advance and fail. Only the immutable
        // routing data and atomic arrival flags are visible to the poller.
        template <op_kind Kind, typename T, typename Result, typename Algorithm>
        struct operation final : shm_op_base
        {
            static constexpr bool gather = Kind == op_kind::reduce;
            static constexpr bool broadcast =
                Kind == op_kind::all_reduce || Kind == op_kind::barrier;
            static constexpr bool send_only = gather && std::is_void_v<Result>;
            static constexpr op_kind schedule =
                Kind == op_kind::inclusive_scan ? op_kind::exclusive_scan :
                                                  Kind;
            using down_type = std::conditional_t<gather, std::vector<T>, T>;
            using inter_type = std::conditional_t<gather,
                std::vector<std::vector<T>>, std::optional<T>>;

            std::shared_ptr<collective_engine> const eng;
            shm_state const& shm;
            shm_topology const& topo;
            std::uint64_t const gen;
            generation_claim claim_{*eng, gen, Kind};
            Algorithm algorithm;
            std::vector<T> inputs;
            inter_type inter_result;

            operation(std::shared_ptr<collective_engine> e, T value,
                std::uint64_t generation, Algorithm algo)
              : eng(HPX_MOVE(e))
              , shm(*eng->shm())
              , topo(shm.topo)
              , gen(generation)
              , algorithm(HPX_MOVE(algo))
              , inputs(topo.local_rank == 0 ? topo.local_size : 1)
              , received_(inputs.size())
              , remaining_(topo.local_rank == 0 ? topo.local_size - 1 : 0)
            {
                inputs[0] = HPX_MOVE(value);
            }

            template <typename U>
            void listen(std::shared_ptr<overflow_box<U>>& box, msg_phase phase)
            {
                box = acquire_overflow_box<U>(
                    eng->key(), eng->this_site(), gen, Kind, phase);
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
                    if constexpr (gather)
                    {
                        ensure_deliver_action_registered<down_type>();
                    }
                    if (topo.local_size > 1)
                    {
                        if (topo.local_rank == 0)
                        {
                            listen(up_, msg_phase::shm_up_overflow);
                        }
                        else if constexpr (!send_only)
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

            std::uint32_t site(std::uint32_t rank) const noexcept
            {
                return topo.node_members[topo.this_node][rank];
            }

            shm_slot reply_slot() const noexcept
            {
                if constexpr (broadcast)
                {
                    return shm.bcast_slot(gen);
                }
                else
                {
                    return shm.down_slot(topo.local_rank, gen);
                }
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
                    return down_ &&
                        !received_[0].load(std::memory_order_relaxed) &&
                        is_published(reply_slot(), gen);
                }
                for (std::uint32_t r = 1; r < topo.local_size; ++r)
                {
                    if (!received_[r].load(std::memory_order_relaxed) &&
                        is_published(shm.up_slot(r, gen), gen))
                    {
                        return true;
                    }
                }
                return false;
            }

            bool collect()
            {
                return reduction_detail::collect_inputs(shm, gen, Kind, inputs,
                    received_, remaining_, up_, input_error_);
            }

            bool follower()
            {
                if (!sent_up_)
                {
                    if constexpr (send_only)
                    {
                        if (!publish(shm.up_slot(topo.local_rank, gen), gen,
                                Kind, inputs[0]))
                        {
                            send_overflow<T>(*eng, site(0), gen, Kind,
                                msg_phase::shm_up_overflow,
                                HPX_MOVE(inputs[0]));
                        }
                        sent_up_ = true;
                    }
                    else
                    {
                        try
                        {
                            if (!publish(shm.up_slot(topo.local_rank, gen), gen,
                                    Kind, inputs[0]))
                            {
                                send_overflow<T>(*eng, site(0), gen, Kind,
                                    msg_phase::shm_up_overflow,
                                    HPX_MOVE(inputs[0]));
                            }
                        }
                        catch (...)
                        {
                            input_error_ = std::current_exception();
                            poison_local(extract_error_message(input_error_));
                        }
                        sent_up_ = true;
                    }
                }
                if constexpr (send_only)
                {
                    complete();
                }
                else
                {
                    down_type result{};
                    bool ready = consume(reply_slot(), gen, Kind, result);
                    if (down_->has_any())
                    {
                        for (auto& item : down_->take_all())
                        {
                            validate_arrival(
                                item, !ready && item.sender == site(0));
                            result = HPX_MOVE(*item.value);
                            ready = true;
                        }
                    }
                    if (!ready)
                    {
                        return false;
                    }
                    received_[0].store(true, std::memory_order_relaxed);
                    if (input_error_)
                    {
                        fail(input_error_);
                        return true;
                    }
                    if constexpr (gather)
                    {
                        complete(
                            algorithm.fold(HPX_MOVE(result), topo.num_sites));
                    }
                    else if constexpr (std::is_void_v<Result>)
                    {
                        complete();
                    }
                    else
                    {
                        complete(HPX_MOVE(result));
                    }
                }
                return true;
            }

            // Completion may be inline. Publish the result only after the
            // mailbox has finished using the reducer, then wake the driver.
            auto callback()
            {
                return [weak = weak_from_this()](inter_type&& result,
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

            auto void_callback()
            {
                return [done = callback()](std::exception_ptr ep) noexcept {
                    done({}, HPX_MOVE(ep));
                };
            }

            bool advance() override
            {
                if (topo.local_rank != 0)
                {
                    return follower();
                }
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
                    algorithm.begin(*this);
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
                algorithm.finish(*this);
                return true;
            }

            void send_down(std::uint32_t rank, down_type value)
            {
                if (!publish(shm.down_slot(rank, gen), gen, Kind, value))
                {
                    send_overflow<down_type>(*eng, site(rank), gen, Kind,
                        msg_phase::shm_down_overflow, HPX_MOVE(value));
                }
                next_down_ = rank + 1;
            }

            void fan_out(T& value)
            {
                if (topo.local_size == 1)
                {
                    return;
                }
                if (publish(shm.bcast_slot(gen), gen, Kind, value,
                        topo.local_size - 1))
                {
                    next_down_ = topo.local_size;
                    return;
                }
                // Keep the leader's own result and share one immutable copy.
                auto shared = std::make_shared<T const>(HPX_MOVE(value));
                value = *shared;
                for (; next_down_ < topo.local_size; ++next_down_)
                {
                    send_overflow_shared<T>(*eng, site(next_down_), gen, Kind,
                        msg_phase::shm_down_overflow, shared);
                }
            }

            void release() noexcept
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
                release();
                promise_.set_value(HPX_FORWARD(Args, args)...);
                finished_ = true;
            }

            void send_error(std::uint32_t rank, msg_phase phase,
                std::string const& msg) noexcept
            {
                try
                {
                    send_overflow_error(
                        *eng, site(rank), gen, Kind, phase, msg);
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
                    if (!sent_up_ &&
                        !try_publish_error(shm.up_slot(topo.local_rank, gen),
                            gen, Kind, msg, 1))
                    {
                        send_error(0, msg_phase::shm_up_overflow, msg);
                    }
                    return;
                }
                if constexpr (broadcast)
                {
                    if (next_down_ == 1 &&
                        try_publish_error(shm.bcast_slot(gen), gen, Kind, msg,
                            topo.local_size - 1))
                    {
                        return;
                    }
                }
                for (auto r = next_down_; r < topo.local_size; ++r)
                {
                    if constexpr (gather)
                    {
                        if (site(r) != topo.root_site)
                        {
                            continue;
                        }
                    }
                    if (!broadcast &&
                        try_publish_error(
                            shm.down_slot(r, gen), gen, Kind, msg, 1))
                    {
                        continue;
                    }
                    send_error(r, msg_phase::shm_down_overflow, msg);
                }
            }

            void poison_leaders(std::string const& msg) noexcept
            {
                try
                {
                    auto const prog = eng->leader_program_for(schedule);
                    for (auto const& round : prog->rounds)
                    {
                        for (auto peer : round.send_to)
                        {
                            try
                            {
                                msg_header header{};
                                header.comm = eng->key();
                                header.generation = gen;
                                header.sender = topo.this_node;
                                header.dest_site = eng->node_leader_site(peer);
                                header.kind = Kind;
                                header.phase = msg_phase::inter_node;
                                header.flags = msg_flags::error;
                                post_error_message(
                                    eng->node_leader_locality(peer), header,
                                    msg);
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
                release();
                auto const msg = extract_error_message(ep);
                poison_local(msg);
                if (!started_ && topo.local_rank == 0 && topo.num_nodes > 1)
                {
                    claim_.cancel_inter_node();
                    poison_leaders(msg);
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
            std::shared_ptr<overflow_box<T>> up_;
            std::shared_ptr<overflow_box<down_type>> down_;
            std::vector<std::atomic<bool>> received_;
            std::uint32_t remaining_;
            std::uint32_t next_down_ = 1;
            bool sent_up_ = false;
            bool started_ = false;
            bool finished_ = false;
            std::exception_ptr input_error_;
            std::exception_ptr inter_error_;
            std::atomic<bool> inter_node_done_{false};
        };

        template <op_kind Kind, typename Result, typename T, typename Algorithm>
        hpx::future<Result> launch(std::shared_ptr<collective_engine> eng,
            T val, std::uint64_t gen, Algorithm algorithm)
        {
            if (!eng || !eng->has_shm() || !eng->shm() || gen == 0 ||
                gen == shm_slot_header::writing_state)
            {
                return hpx::make_exceptional_future<Result>(HPX_GET_EXCEPTION(
                    hpx::error::bad_parameter, "shm::reduction_detail::launch",
                    "invalid shared-memory engine or generation"));
            }
            using state = operation<Kind, T, Result, Algorithm>;
            return std::make_shared<state>(
                HPX_MOVE(eng), HPX_MOVE(val), gen, HPX_MOVE(algorithm))
                ->start();
        }

        template <typename F, typename T>
        T invoke_reduce_op(F& fn, T& lhs, T& rhs)
        {
            if constexpr (std::is_invocable_v<F&, T&&, T&&>)
            {
                return HPX_INVOKE(fn, HPX_MOVE(lhs), HPX_MOVE(rhs));
            }
            else if constexpr (std::is_invocable_v<F&, T&, T&>)
            {
                return HPX_INVOKE(fn, lhs, rhs);
            }
            else if constexpr (std::is_invocable_v<F&, T&, T&&>)
            {
                return HPX_INVOKE(fn, lhs, HPX_MOVE(rhs));
            }
            else
            {
                return HPX_INVOKE(fn, HPX_MOVE(lhs), rhs);
            }
        }

        template <typename T, typename F>
        struct all_reduce_algorithm
        {
            F op;

            void begin(auto& s)
            {
                auto& acc = s.inputs[0];
                for (std::size_t i = 1; i < s.inputs.size(); ++i)
                {
                    acc = invoke_reduce_op(op, acc, s.inputs[i]);
                }
                if (s.topo.num_nodes > 1)
                {
                    execute_leader_value<T>(s.eng,
                        s.eng->leader_program_for(op_kind::all_reduce), s.gen,
                        op_kind::all_reduce, HPX_MOVE(acc),
                        make_reducer<T>(HPX_MOVE(op)), s.callback());
                }
                else
                {
                    s.inter_result.emplace(HPX_MOVE(acc));
                }
            }

            void finish(auto& s)
            {
                auto& result = s.inter_result.value();
                s.fan_out(result);
                s.complete(HPX_MOVE(result));
            }
        };

        struct barrier_algorithm
        {
            void begin(auto& s)
            {
                if (s.topo.num_nodes > 1)
                {
                    execute_leader_void<empty_payload>(s.eng,
                        s.eng->leader_program_for(op_kind::barrier), s.gen,
                        op_kind::barrier, empty_payload{}, {},
                        s.void_callback());
                }
            }

            void finish(auto& s)
            {
                s.fan_out(s.inputs[0]);
                s.complete();
            }
        };

        struct no_reducer
        {
        };

        template <typename T, typename F = no_reducer>
        struct reduce_algorithm
        {
            F op;

            T fold(std::vector<T> values, std::uint32_t count)
            {
                if (values.size() != count)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "shm::reduce_here", "invalid contribution count");
                }
                T acc = HPX_MOVE(values[0]);
                for (std::size_t i = 1; i < values.size(); ++i)
                {
                    acc = invoke_reduce_op(op, acc, values[i]);
                }
                return acc;
            }

            void begin(auto& s)
            {
                if (s.topo.num_nodes == 1)
                {
                    s.inter_result.push_back(HPX_MOVE(s.inputs));
                    return;
                }
                auto prog = s.eng->leader_program_for(op_kind::reduce);
                if (s.topo.this_node == s.topo.root_node)
                {
                    execute_leader_parts<std::vector<T>>(s.eng, HPX_MOVE(prog),
                        s.gen, op_kind::reduce, HPX_MOVE(s.inputs),
                        s.callback());
                }
                else
                {
                    // Only the star's center has a complete set of parts.
                    // Senders consume their accumulator on the last send.
                    execute_leader_void<std::vector<T>>(s.eng, HPX_MOVE(prog),
                        s.gen, op_kind::reduce, HPX_MOVE(s.inputs), {},
                        s.void_callback());
                }
            }

            void finish(auto& s)
            {
                auto const& topo = s.topo;
                if constexpr (std::is_same_v<F, no_reducer>)
                {
                    if (topo.this_node != topo.root_node)
                    {
                        s.complete();
                        return;
                    }
                }
                std::vector<T> values(topo.num_sites);
                for (std::uint32_t n = 0; n < topo.num_nodes; ++n)
                {
                    auto const& members = topo.node_members[n];
                    auto& part = s.inter_result.at(n);
                    if (part.size() != members.size())
                    {
                        HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                            "shm::reduce", "invalid node contribution count");
                    }
                    for (std::size_t r = 0; r < members.size(); ++r)
                    {
                        values[members[r]] = HPX_MOVE(part[r]);
                    }
                }
                if constexpr (std::is_same_v<F, no_reducer>)
                {
                    s.send_down(topo.site_to_local_rank[topo.root_site],
                        HPX_MOVE(values));
                    s.complete();
                }
                else
                {
                    s.complete(fold(HPX_MOVE(values), topo.num_sites));
                }
            }
        };
    }    // namespace reduction_detail

    /// Reduce node contributions and return the result at every site.
    HPX_CXX_EXPORT template <typename T, typename F>
        requires is_shm_eligible_v<T>
    hpx::future<T> all_reduce(
        std::shared_ptr<collective_engine> eng, T val, F op, std::uint64_t gen)
    {
        return reduction_detail::launch<op_kind::all_reduce, T>(HPX_MOVE(eng),
            HPX_MOVE(val), gen,
            reduction_detail::all_reduce_algorithm<T, F>{HPX_MOVE(op)});
    }

    /// Gather and fold in global site order at the communicator root.
    HPX_CXX_EXPORT template <typename T, typename F>
        requires is_shm_bitwise_scalar_v<T>
    hpx::future<T> reduce_here(
        std::shared_ptr<collective_engine> eng, T val, F op, std::uint64_t gen)
    {
        return reduction_detail::launch<op_kind::reduce, T>(HPX_MOVE(eng),
            HPX_MOVE(val), gen,
            reduction_detail::reduce_algorithm<T, F>{HPX_MOVE(op)});
    }

    /// Contribute to a reduction whose operator resides at the root.
    HPX_CXX_EXPORT template <typename T>
        requires is_shm_bitwise_scalar_v<T>
    hpx::future<void> reduce_there(
        std::shared_ptr<collective_engine> eng, T val, std::uint64_t gen)
    {
        return reduction_detail::launch<op_kind::reduce, void>(HPX_MOVE(eng),
            HPX_MOVE(val), gen, reduction_detail::reduce_algorithm<T>{});
    }

    /// Synchronize local arrivals through a dissemination barrier of leaders.
    HPX_CXX_EXPORT inline hpx::future<void> barrier(
        std::shared_ptr<collective_engine> eng, std::uint64_t gen)
    {
        return reduction_detail::launch<op_kind::barrier, void>(HPX_MOVE(eng),
            empty_payload{}, gen, reduction_detail::barrier_algorithm{});
    }
}    // namespace hpx::collectives::detail::engine::shm

#endif    // HPX_COLLECTIVES_HAVE_SHARED_MEMORY
