//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/collectives/config/defines.hpp>

#include <hpx/collectives/detail/engine/fwd.hpp>
#include <hpx/collectives/detail/engine/message.hpp>
#include <hpx/collectives/detail/engine/schedule.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <exception>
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
    /// Discriminator for entries stored in the locality-wide sharded registry.
    HPX_CXX_EXPORT enum class registry_entry_kind : std::uint8_t
    {
        op = 0,
        overflow = 1,
        pending_error = 2,
        claim = 3
    };

    /// Base class for all typed mailbox operation states and overflow boxes.
    HPX_CXX_EXPORT struct HPX_EXPORT registry_entry
      : std::enable_shared_from_this<registry_entry>
    {
        virtual ~registry_entry();

        [[nodiscard]] virtual registry_entry_kind entry_kind()
            const noexcept = 0;

        [[nodiscard]] virtual std::type_info const* payload_type()
            const noexcept = 0;

        /// Seed an error that arrived before this typed entry existed.
        /// Invoked privately before publishing the entry into the registry.
        virtual void seed_pending_error(std::uint32_t round,
            std::uint32_t sender, std::string error_msg) noexcept = 0;

        /// Deliver a remote or protocol error to an already-published entry.
        virtual void deliver_error(std::uint32_t round, std::uint32_t sender,
            std::string error_msg) noexcept = 0;
    };

    /// Base class for schedule-driven mailbox operation states.
    HPX_CXX_EXPORT struct HPX_EXPORT op_state_base : registry_entry
    {
        ~op_state_base() override;

        [[nodiscard]] registry_entry_kind entry_kind() const noexcept final
        {
            return registry_entry_kind::op;
        }
    };

    HPX_CXX_EXPORT enum class acquire_status : std::uint8_t
    {
        ok = 0,
        type_mismatch = 1,
        retired = 2
    };

    HPX_CXX_EXPORT struct registry_acquire_result
    {
        std::shared_ptr<registry_entry> entry;
        acquire_status status = acquire_status::ok;
    };

    using entry_factory_fn = std::shared_ptr<registry_entry> (*)(
        registry_key const&);

    /// Look up or insert a typed entry in the sharded registry. Never holds
    /// the shard mutex across user code or callbacks.
    HPX_CXX_EXPORT HPX_EXPORT registry_acquire_result registry_acquire_entry(
        registry_key const& key, registry_entry_kind expected_kind,
        std::type_info const* expected_type, entry_factory_fn factory);

    /// Erase a registry entry if it matches \a expected and optionally record
    /// the key in the bounded per-shard retired set.
    HPX_CXX_EXPORT HPX_EXPORT void registry_release_entry(
        registry_key const& key, registry_entry const* expected,
        bool retire = true) noexcept;

    /// Atomically claim a unique key (for instance with msg_phase::shm_claim).
    /// Returns false if \a key is already active or retired.
    HPX_CXX_EXPORT HPX_EXPORT bool registry_claim_once(registry_key const& key);

    /// Release a previously claimed key and retire it.
    HPX_CXX_EXPORT HPX_EXPORT void registry_release_claim(
        registry_key const& key) noexcept;

    /// Cancel and retire \a key unconditionally, removing any active entry and
    /// recording \a key in the retired set even if no entry existed yet.
    HPX_CXX_EXPORT HPX_EXPORT void registry_cancel_entry(
        registry_key const& key) noexcept;

    /// Deliver an incoming error parcel to the matching registry entry, or
    /// buffer it as a type-agnostic pending_error placeholder if early.
    HPX_CXX_EXPORT HPX_EXPORT void registry_deliver_error(
        msg_header const& header, std::string error_msg) noexcept;

    /// Send a non-templated error parcel to \a target.
    HPX_CXX_EXPORT HPX_EXPORT void post_error_message(
        hpx::id_type const& target, msg_header const& header,
        std::string error_msg);

    /// Clear all active and retired entries (called on runtime exit).
    HPX_CXX_EXPORT HPX_EXPORT void registry_clear() noexcept;

    ///////////////////////////////////////////////////////////////////////////
    /// Physical target locality and logical destination site for a peer rank.
    HPX_CXX_EXPORT struct peer_route
    {
        hpx::id_type locality;
        std::uint32_t dest_site = 0;
    };

    /// Maps a logical peer index in a schedule program to its target locality
    /// and registry dest_site (flat site or inter-node leader site).
    HPX_CXX_EXPORT using route_fn_type =
        hpx::move_only_function<peer_route(std::uint32_t)>;

    ///////////////////////////////////////////////////////////////////////////
    /// Single-runner state machine executing one collective program at one
    /// site (or one node leader). Never holds mtx_ across user reducers,
    /// transport sends, or completion callbacks.
    HPX_CXX_EXPORT template <typename T>
    class op_state final : public op_state_base
    {
    public:
        using reducer_type = hpx::move_only_function<void(
            std::optional<T>&, message_payload<T>&&, bool)>;
        using completion_type =
            hpx::move_only_function<void(op_state*, std::exception_ptr)>;
        using send_fn_type = void (*)(
            hpx::id_type const&, msg_header const&, message_payload<T>);

        struct start_config
        {
            registry_key key{};
            std::shared_ptr<void const> keep_alive;
            std::shared_ptr<program const> prog;
            route_fn_type route;
            send_fn_type send_fn = nullptr;
            std::optional<T> value;
            std::optional<T>* value_ptr = nullptr;
            std::vector<T> slice_source;
            reducer_type reducer;
            completion_type completion;
            bool gather_parts = false;
            bool consume_acc_on_send = false;
            bool expect_slice_source = false;
        };

        explicit op_state(registry_key const& key = {}) noexcept
          : key_(key)
        {
        }

        [[nodiscard]] std::type_info const* payload_type()
            const noexcept override
        {
            return &typeid(T);
        }

        /// Claim and start this operation state. If already started, rejects
        /// the duplicate caller cleanly via cfg.completion without touching
        /// any active state.
        bool start(start_config&& cfg) noexcept
        {
            bool duplicate = false;
            {
                std::lock_guard lock(mtx_);
                if (started_ || finished_)
                {
                    duplicate = true;
                }
                else
                {
                    started_ = true;
                    running_ = true;
                    has_reducer_ = static_cast<bool>(cfg.reducer);
                }
            }

            if (duplicate)
            {
                invoke_completion_safely(HPX_MOVE(cfg.completion),
                    HPX_GET_EXCEPTION(hpx::error::invalid_status,
                        "op_state::start",
                        "duplicate collective operation start for active "
                        "generation"));
                return false;
            }

            auto self = shared_from_this();

            key_ = cfg.key;
            keep_alive_ = HPX_MOVE(cfg.keep_alive);
            prog_ = HPX_MOVE(cfg.prog);
            route_ = HPX_MOVE(cfg.route);
            send_fn_ = cfg.send_fn;
            reducer_ = HPX_MOVE(cfg.reducer);
            completion_ = HPX_MOVE(cfg.completion);
            gather_parts_ = cfg.gather_parts;
            consume_acc_on_send_ = cfg.consume_acc_on_send;
            expect_slice_source_ = cfg.expect_slice_source;

            try
            {
                if (!prog_ || prog_->num_sites == 0 ||
                    prog_->this_site >= prog_->num_sites)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "op_state::start",
                        "invalid collective program descriptor");
                }
                if (send_fn_ == nullptr)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "op_state::start", "missing mailbox send function");
                }
                if (expect_slice_source_ &&
                    cfg.slice_source.size() != prog_->num_sites)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "op_state::start",
                        "sliced collective input size must match num_sites");
                }

                if (cfg.value_ptr != nullptr)
                {
                    move_optional(acc_, HPX_MOVE(*cfg.value_ptr));
                }
                else
                {
                    move_optional(acc_, HPX_MOVE(cfg.value));
                }
                slice_source_ = HPX_MOVE(cfg.slice_source);

                if (gather_parts_)
                {
                    parts_.resize(prog_->num_sites);
                    if (expect_slice_source_)
                    {
                        parts_[prog_->this_site].emplace(
                            take_vector_element(slice_source_,
                                static_cast<std::size_t>(prog_->this_site)));
                    }
                }
                else if (expect_slice_source_)
                {
                    acc_.emplace(take_vector_element(slice_source_,
                        static_cast<std::size_t>(prog_->this_site)));
                }
            }
            catch (...)
            {
                auto ep = std::current_exception();
                fail_and_poison(ep, extract_error_message(ep));
            }

            run_locked_owner();
            return true;
        }

        /// Enqueue a normal data arrival from the transport layer.
        void post(std::uint32_t round, std::uint32_t sender,
            message_payload<T>&& payload) noexcept
        {
            try
            {
                arrival a{};
                a.round = round;
                a.sender = sender;
                a.is_error = false;
                a.payload = HPX_MOVE(payload);
                enqueue_and_dispatch(HPX_MOVE(a));
            }
            catch (...)
            {
                // Receiver-side failure on a normal message: the sender has not
                // failed, so do not suppress poisoning it.
                deliver_local_error(
                    round, extract_error_message(std::current_exception()));
            }
        }

        void deliver_local_error(
            std::uint32_t round, std::string error_msg) noexcept
        {
            try
            {
                arrival a{};
                a.round = round;
                a.sender = 0;
                a.is_error = true;
                a.suppress_sender_poison = false;
                a.error_msg = HPX_MOVE(error_msg);
                enqueue_and_dispatch(HPX_MOVE(a));
            }
            catch (...)
            {
                mark_inbox_failure_and_dispatch(
                    std::current_exception(), "mailbox error delivery failed");
            }
        }

        void seed_pending_error(std::uint32_t round, std::uint32_t sender,
            std::string error_msg) noexcept override
        {
            try
            {
                arrival a{};
                a.round = round;
                a.sender = sender;
                a.is_error = true;
                a.suppress_sender_poison =
                    (sender != (std::numeric_limits<std::uint32_t>::max)());
                a.error_msg = HPX_MOVE(error_msg);
                inbox_.push_back(HPX_MOVE(a));
            }
            catch (...)
            {
                record_inbox_failure_locked(
                    std::current_exception(), "pending error delivery failed");
            }
        }

        void deliver_error(std::uint32_t round, std::uint32_t sender,
            std::string error_msg) noexcept override
        {
            try
            {
                arrival a{};
                a.round = round;
                a.sender = sender;
                a.is_error = true;
                a.suppress_sender_poison =
                    (sender != (std::numeric_limits<std::uint32_t>::max)());
                a.error_msg = HPX_MOVE(error_msg);
                enqueue_and_dispatch(HPX_MOVE(a));
            }
            catch (...)
            {
                mark_inbox_failure_and_dispatch(
                    std::current_exception(), "mailbox error delivery failed");
            }
        }

        [[nodiscard]] bool has_value() const noexcept
        {
            return acc_.has_value();
        }

        [[nodiscard]] T take_value()
        {
            if (!acc_.has_value())
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "op_state::take_value",
                    "collective operation completed without a value");
            }
            T result = HPX_MOVE(*acc_);
            acc_.reset();
            return result;
        }

        [[nodiscard]] std::vector<T> take_parts()
        {
            std::vector<T> result;
            result.reserve(parts_.size());
            for (auto& part : parts_)
            {
                if (!part.has_value())
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "op_state::take_parts",
                        "missing collective contribution in gathered parts");
                }
                result.push_back(HPX_MOVE(*part));
                part.reset();
            }
            return result;
        }

        [[nodiscard]] std::vector<std::optional<T>>& raw_parts() noexcept
        {
            return parts_;
        }

    private:
        struct arrival
        {
            std::uint32_t round = 0;
            std::uint32_t sender = 0;
            bool is_error = false;
            bool suppress_sender_poison = false;
            std::string error_msg;
            message_payload<T> payload;
        };

        void invoke_completion_safely(
            completion_type cb, std::exception_ptr ep) noexcept
        {
            if (!cb)
            {
                return;
            }
            try
            {
                cb(this, HPX_MOVE(ep));
            }
            catch (...)
            {
                // Completion callbacks must never throw out of noexcept paths.
                return;
            }
        }

        void record_inbox_failure_locked(
            std::exception_ptr const& ep, char const* fallback) noexcept
        {
            if (!inbox_failed_)
            {
                inbox_failed_ = true;
                inbox_error_fallback_ = fallback;
                try
                {
                    inbox_error_msg_ = extract_error_message(ep);
                }
                catch (...)
                {
                    inbox_error_msg_.clear();
                }
            }
        }

        void mark_inbox_failure_and_dispatch(
            std::exception_ptr const& ep, char const* fallback) noexcept
        {
            bool should_run = false;
            bool dispatch_async = false;
            {
                std::lock_guard lock(mtx_);
                if (finished_)
                {
                    return;
                }
                record_inbox_failure_locked(ep, fallback);
                if (!started_ || running_)
                {
                    return;
                }
                running_ = true;
                should_run = true;
                dispatch_async = has_reducer_ ||
                    (hpx::threads::get_self_ptr() == nullptr) ||
                    !hpx::this_thread::has_sufficient_stack_space();
            }

            if (should_run)
            {
                if (dispatch_async)
                {
                    schedule_run();
                }
                else
                {
                    run_locked_owner();
                }
            }
        }

        void enqueue_and_dispatch(arrival&& a) noexcept
        {
            bool should_run = false;
            bool dispatch_async = false;
            {
                std::lock_guard lock(mtx_);
                if (finished_)
                {
                    return;
                }
                try
                {
                    inbox_.push_back(HPX_MOVE(a));
                }
                catch (...)
                {
                    record_inbox_failure_locked(
                        std::current_exception(), "mailbox delivery failed");
                }
                if (!started_ || running_)
                {
                    return;
                }
                running_ = true;
                should_run = true;
                dispatch_async = has_reducer_ ||
                    (hpx::threads::get_self_ptr() == nullptr) ||
                    !hpx::this_thread::has_sufficient_stack_space();
            }

            if (should_run)
            {
                if (dispatch_async)
                {
                    schedule_run();
                }
                else
                {
                    run_locked_owner();
                }
            }
        }

        void schedule_run() noexcept
        {
            try
            {
                auto self =
                    std::static_pointer_cast<op_state>(shared_from_this());
                hpx::post([self = HPX_MOVE(self)]() noexcept {
                    self->run_locked_owner();
                });
            }
            catch (...)
            {
                auto ep = std::current_exception();
                fail_and_poison(ep, extract_error_message(ep));
                std::lock_guard lock(mtx_);
                inbox_.clear();
                finished_ = true;
                running_ = false;
            }
        }

        void run_locked_owner() noexcept
        {
            auto self = shared_from_this();
            std::vector<arrival> batch;
            for (;;)
            {
                bool failed_inbox = false;
                std::string failed_msg;
                {
                    std::lock_guard lock(mtx_);
                    if (done_)
                    {
                        inbox_.clear();
                        finished_ = true;
                        running_ = false;
                        return;
                    }
                    if (inbox_failed_)
                    {
                        failed_inbox = true;
                        try
                        {
                            if (!inbox_error_msg_.empty())
                            {
                                failed_msg = HPX_MOVE(inbox_error_msg_);
                            }
                            else if (inbox_error_fallback_ != nullptr)
                            {
                                failed_msg = inbox_error_fallback_;
                            }
                        }
                        catch (...)
                        {
                            failed_msg.clear();
                        }
                    }
                    else if (!inbox_.empty())
                    {
                        batch.swap(inbox_);
                    }
                }

                if (failed_inbox)
                {
                    auto ep = make_remote_error_exception(failed_msg.empty() ?
                            std::string("mailbox delivery failed") :
                            failed_msg);
                    fail_and_poison(HPX_MOVE(ep), failed_msg);
                }

                if (!batch.empty())
                {
                    try
                    {
                        for (auto& a : batch)
                        {
                            if (done_)
                            {
                                break;
                            }
                            accept(HPX_MOVE(a));
                        }
                    }
                    catch (...)
                    {
                        auto ep = std::current_exception();
                        fail_and_poison(ep, extract_error_message(ep));
                    }
                    batch.clear();
                }

                if (!done_)
                {
                    try
                    {
                        advance();
                    }
                    catch (...)
                    {
                        auto ep = std::current_exception();
                        fail_and_poison(ep, extract_error_message(ep));
                    }
                }

                {
                    std::lock_guard lock(mtx_);
                    if (done_)
                    {
                        inbox_.clear();
                        finished_ = true;
                        running_ = false;
                        return;
                    }
                    if (inbox_.empty() && !inbox_failed_)
                    {
                        running_ = false;
                        return;
                    }
                }
            }
        }

        void advance()
        {
            while (pc_ < prog_->rounds.size())
            {
                step const& s = prog_->rounds[pc_];
                if (!sent_)
                {
                    send_round(static_cast<std::uint32_t>(pc_), s);
                    sent_ = true;
                    setup_round_receives(s);
                    if (missing_ != 0 && !held_.empty())
                    {
                        absorb_held(static_cast<std::uint32_t>(pc_), s);
                    }
                }
                if (done_)
                {
                    return;
                }
                if (missing_ != 0)
                {
                    return;
                }
                ++pc_;
                sent_ = false;
            }
            finish_success();
        }

        void accept(arrival&& a)
        {
            if (a.is_error)
            {
                auto ep = make_remote_error_exception(a.error_msg);
                std::optional<std::uint32_t> skip_peer;
                if (a.suppress_sender_poison)
                {
                    skip_peer = a.sender;
                }
                fail_and_poison(HPX_MOVE(ep), a.error_msg, skip_peer);
                return;
            }

            if (pc_ < prog_->rounds.size() && sent_ &&
                a.round == static_cast<std::uint32_t>(pc_))
            {
                step const& s = prog_->rounds[pc_];
                mark_received(s, a.sender);
                absorb(s, HPX_MOVE(a));
                --missing_;
                if (missing_ == 0 && !round_reduce_buf_.empty())
                {
                    flush_round_reduce();
                }
                return;
            }

            hold_arrival(HPX_MOVE(a));
        }

        void setup_round_receives(step const& s)
        {
            round_reduce_buf_.clear();
            missing_ = s.recv_from.size();
            if (missing_ == 0)
            {
                use_bitmap_ = false;
                round_received_.clear();
                return;
            }
            if (missing_ <= 8)
            {
                use_bitmap_ = false;
                round_received_.assign(missing_, 0);
            }
            else
            {
                use_bitmap_ = true;
                expected_bitmap_.assign(prog_->num_sites, 0);
                for (std::uint32_t const expected : s.recv_from)
                {
                    if (expected >= prog_->num_sites)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                            "op_state::setup_round_receives",
                            "schedule recv_from sender out of range");
                    }
                    if (expected_bitmap_[expected] != 0)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                            "op_state::setup_round_receives",
                            "duplicate sender in schedule recv_from");
                    }
                    expected_bitmap_[expected] = 1;
                }
            }
        }

        void mark_received(step const& s, std::uint32_t sender)
        {
            if (sender >= prog_->num_sites)
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "op_state::mark_received",
                    "received message from out-of-range sender");
            }
            if (use_bitmap_)
            {
                std::uint8_t& slot = expected_bitmap_[sender];
                if (slot == 0)
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "op_state::mark_received",
                        "received message from unexpected sender");
                }
                if (slot == 2)
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "op_state::mark_received",
                        "received duplicate message from sender in same round");
                }
                slot = 2;
                return;
            }

            for (std::size_t i = 0; i != s.recv_from.size(); ++i)
            {
                if (s.recv_from[i] == sender)
                {
                    if (round_received_[i] != 0)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                            "op_state::mark_received",
                            "received duplicate message from sender in same "
                            "round");
                    }
                    round_received_[i] = 1;
                    return;
                }
            }

            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "op_state::mark_received",
                "received message from unexpected sender");
        }

        void hold_arrival(arrival&& a)
        {
            if (a.round >= prog_->rounds.size())
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "op_state::hold_arrival",
                    "received message for out-of-range round");
            }
            if (a.round < static_cast<std::uint32_t>(pc_))
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "op_state::hold_arrival",
                    "received stale message for already-completed round");
            }
            if (a.sender >= prog_->num_sites)
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "op_state::hold_arrival",
                    "received early message from out-of-range sender");
            }
            auto const& expected = prog_->rounds[a.round].recv_from;
            if (expected.size() <= 8)
            {
                if (std::find(expected.begin(), expected.end(), a.sender) ==
                    expected.end())
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "op_state::hold_arrival",
                        "received early message from unexpected sender");
                }
                for (auto const& existing : held_)
                {
                    if (existing.round == a.round &&
                        existing.sender == a.sender)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                            "op_state::hold_arrival",
                            "received duplicate early message for same round "
                            "and sender");
                    }
                }
            }
            held_.push_back(HPX_MOVE(a));
        }

        void absorb_held(std::uint32_t round, step const& s)
        {
            std::size_t keep = 0;
            for (std::size_t i = 0; i != held_.size(); ++i)
            {
                if (held_[i].round == round)
                {
                    arrival a = HPX_MOVE(held_[i]);
                    if (a.is_error)
                    {
                        auto ep = make_remote_error_exception(a.error_msg);
                        fail_and_poison(HPX_MOVE(ep), a.error_msg, a.sender);
                        return;
                    }
                    mark_received(s, a.sender);
                    absorb(s, HPX_MOVE(a));
                    --missing_;
                }
                else
                {
                    if (keep != i)
                    {
                        held_[keep] = HPX_MOVE(held_[i]);
                    }
                    ++keep;
                }
            }
            held_.resize(keep);
            if (missing_ == 0 && !round_reduce_buf_.empty())
            {
                flush_round_reduce();
            }
        }

        static void move_optional(std::optional<T>& dst, std::optional<T>&& src)
        {
            if constexpr (std::is_move_assignable_v<T>)
            {
                dst = HPX_MOVE(src);
            }
            else
            {
                dst.reset();
                if (src.has_value())
                {
                    dst.emplace(HPX_MOVE(*src));
                    src.reset();
                }
            }
        }

        void flush_round_reduce()
        {
            std::sort(round_reduce_buf_.begin(), round_reduce_buf_.end(),
                [](auto const& lhs, auto const& rhs) {
                    return lhs.first < rhs.first;
                });

            std::optional<T> folded;
            bool self_folded = !acc_.has_value();

            auto fold_payload = [&](message_payload<T>&& payload) {
                if (!folded.has_value())
                {
                    folded.emplace(payload.take());
                }
                else
                {
                    if (!reducer_)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                            "op_state::flush_round_reduce",
                            "missing reducer for reduction step");
                    }
                    reducer_(folded, HPX_MOVE(payload), false);
                }
            };

            auto fold_self = [&]() {
                if (self_folded)
                {
                    return;
                }
                self_folded = true;
                if (!folded.has_value())
                {
                    move_optional(folded, HPX_MOVE(acc_));
                    acc_.reset();
                }
                else
                {
                    if (!reducer_)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                            "op_state::flush_round_reduce",
                            "missing reducer for reduction step");
                    }
                    T self_val = HPX_MOVE(*acc_);
                    acc_.reset();
                    reducer_(folded,
                        message_payload<T>::from_owned(HPX_MOVE(self_val)),
                        false);
                }
            };

            for (auto& entry : round_reduce_buf_)
            {
                if (!self_folded && prog_->this_site < entry.first)
                {
                    fold_self();
                }
                fold_payload(HPX_MOVE(entry.second));
            }
            fold_self();

            round_reduce_buf_.clear();
            move_optional(acc_, HPX_MOVE(folded));
        }

        void absorb(step const& s, arrival&& a)
        {
            switch (s.combine)
            {
            case combine_kind::none:
                break;

            case combine_kind::reduce:
                if (!a.payload.has_value())
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "op_state::absorb",
                        "missing payload for reduction step");
                }
                if (s.recv_from.size() > 1)
                {
                    round_reduce_buf_.emplace_back(
                        a.sender, HPX_MOVE(a.payload));
                    break;
                }
                if (acc_.has_value())
                {
                    if (!reducer_)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                            "op_state::absorb",
                            "missing reducer for reduction step");
                    }
                    reducer_(
                        acc_, HPX_MOVE(a.payload), a.sender < prog_->this_site);
                }
                else
                {
                    acc_.emplace(a.payload.take());
                }
                break;

            case combine_kind::ordered_left:
                if (!a.payload.has_value())
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "op_state::absorb",
                        "missing payload for reduction step");
                }
                if (acc_.has_value())
                {
                    if (!reducer_)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                            "op_state::absorb",
                            "missing reducer for reduction step");
                    }
                    reducer_(acc_, HPX_MOVE(a.payload), true);
                }
                else
                {
                    acc_.emplace(a.payload.take());
                }
                break;

            case combine_kind::take:
                if (!a.payload.has_value())
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "op_state::absorb", "missing payload for take step");
                }
                if (acc_.has_value())
                {
                    if constexpr (std::is_move_assignable_v<T>)
                    {
                        *acc_ = a.payload.take();
                    }
                    else
                    {
                        acc_.emplace(a.payload.take());
                    }
                }
                else
                {
                    acc_.emplace(a.payload.take());
                }
                break;

            case combine_kind::place:
                if (!a.payload.has_value())
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "op_state::absorb", "missing payload for place step");
                }
                if (a.sender >= parts_.size())
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "op_state::absorb",
                        "sender index out of range for place step");
                }
                parts_[a.sender].emplace(a.payload.take());
                break;
            }
        }

        [[nodiscard]] bool has_later_acc_send(
            std::uint32_t current_round) const noexcept
        {
            for (std::size_t r = static_cast<std::size_t>(current_round) + 1;
                r < prog_->rounds.size(); ++r)
            {
                auto const& next = prog_->rounds[r];
                if (!next.send_to.empty() && !next.scatter_slice)
                {
                    return true;
                }
            }
            return false;
        }

        void send_round(std::uint32_t round, step const& s)
        {
            if (s.send_to.empty())
            {
                return;
            }
            if (!route_)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "op_state::send_round", "missing peer routing function");
            }
            if (s.scatter_slice)
            {
                for (std::uint32_t const peer : s.send_to)
                {
                    std::size_t const idx =
                        static_cast<std::size_t>(s.payload_index) +
                        static_cast<std::size_t>(peer);
                    if (idx >= slice_source_.size())
                    {
                        HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                            "op_state::send_round",
                            "sliced send index out of range");
                    }
                    send_one(round, peer,
                        message_payload<T>::from_owned(
                            take_vector_element(slice_source_, idx)));
                }
                return;
            }

            if (!acc_.has_value())
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "op_state::send_round",
                    "attempted to send from an uninitialized accumulator");
            }

            if (s.send_to.size() == 1)
            {
                bool const can_move_acc =
                    (s.combine == combine_kind::take && !s.recv_from.empty()) ||
                    (consume_acc_on_send_ && !gather_parts_ &&
                        s.combine == combine_kind::none &&
                        !has_later_acc_send(round));

                if (can_move_acc)
                {
                    T val = HPX_MOVE(*acc_);
                    acc_.reset();
                    send_one(round, s.send_to[0],
                        message_payload<T>::from_owned(HPX_MOVE(val)));
                }
                else if constexpr (is_truly_copy_constructible_v<T>)
                {
                    send_one(round, s.send_to[0],
                        message_payload<T>::from_copy(*acc_));
                }
                else
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "op_state::send_round",
                        "cannot copy non-copy-constructible payload for send");
                }
                return;
            }

            // Multi-peer fan-out: share one immutable copy across all peers in
            // this round without ever mutating it or inspecting use_count().
            if constexpr (is_truly_copy_constructible_v<T>)
            {
                std::shared_ptr<T const> shared =
                    std::make_shared<T const>(*acc_);
                for (std::uint32_t const peer : s.send_to)
                {
                    send_one(
                        round, peer, message_payload<T>::from_shared(shared));
                }
            }
            else
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "op_state::send_round",
                    "cannot fan-out non-copy-constructible payload to multiple "
                    "peers");
            }
        }

        void send_one(
            std::uint32_t round, std::uint32_t peer, message_payload<T> payload)
        {
            peer_route const target = route_(peer);
            msg_header header{};
            header.comm = key_.comm;
            header.generation = key_.gen;
            header.round = round;
            header.sender = prog_->this_site;
            header.dest_site = target.dest_site;
            header.kind = key_.kind;
            header.phase = key_.phase;
            header.flags = msg_flags::none;
            header.reserved = 0;
            send_fn_(target.locality, header, HPX_MOVE(payload));
        }

        void poison_peers(std::string const& error_msg,
            std::optional<std::uint32_t> skip_peer = std::nullopt) noexcept
        {
            if (!prog_ || !route_)
            {
                return;
            }
            try
            {
                std::vector<std::uint32_t> peers;
                for (auto const& s : prog_->rounds)
                {
                    for (std::uint32_t const peer : s.send_to)
                    {
                        if (peer == prog_->this_site)
                        {
                            continue;
                        }
                        if (skip_peer.has_value() && peer == *skip_peer)
                        {
                            continue;
                        }
                        peers.push_back(peer);
                    }
                }
                std::sort(peers.begin(), peers.end());
                peers.erase(
                    std::unique(peers.begin(), peers.end()), peers.end());

                for (std::uint32_t const peer : peers)
                {
                    try
                    {
                        peer_route const target = route_(peer);
                        msg_header header{};
                        header.comm = key_.comm;
                        header.generation = key_.gen;
                        header.round = static_cast<std::uint32_t>(pc_);
                        header.sender = prog_->this_site;
                        header.dest_site = target.dest_site;
                        header.kind = key_.kind;
                        header.phase = key_.phase;
                        header.flags = msg_flags::error;
                        header.reserved = 0;
                        post_error_message(target.locality, header, error_msg);
                    }
                    catch (...)
                    {
                        // Continue poisoning remaining peers.
                        continue;
                    }
                }
            }
            catch (...)
            {
                return;
            }
        }

        void finish_success()
        {
            if (done_)
            {
                return;
            }
            if (!held_.empty())
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "op_state::finish_success",
                    "unexpected unconsumed messages remained at completion");
            }
            if (gather_parts_)
            {
                if (prog_->this_site < parts_.size() &&
                    !parts_[prog_->this_site].has_value() && acc_.has_value())
                {
                    parts_[prog_->this_site].emplace(HPX_MOVE(*acc_));
                    acc_.reset();
                }
                for (auto const& part : parts_)
                {
                    if (!part.has_value())
                    {
                        HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                            "op_state::finish_success",
                            "missing contribution in gathered parts at "
                            "completion");
                    }
                }
            }

            done_ = true;
            registry_release_entry(key_, this, /*retire=*/true);

            completion_type cb = HPX_MOVE(completion_);
            completion_ = {};
            invoke_completion_safely(HPX_MOVE(cb), std::exception_ptr{});
            cleanup_runner_state();
        }

        void fail_and_poison(std::exception_ptr ep, std::string error_msg,
            std::optional<std::uint32_t> skip_peer = std::nullopt) noexcept
        {
            if (done_)
            {
                return;
            }
            done_ = true;
            registry_release_entry(key_, this, /*retire=*/true);
            poison_peers(error_msg, skip_peer);

            completion_type cb = HPX_MOVE(completion_);
            completion_ = {};
            invoke_completion_safely(HPX_MOVE(cb), HPX_MOVE(ep));
            cleanup_runner_state();
        }

        void cleanup_runner_state() noexcept
        {
            reducer_ = {};
            route_ = {};
            held_.clear();
            round_reduce_buf_.clear();
            slice_source_.clear();
            parts_.clear();
            acc_.reset();
            round_received_.clear();
            expected_bitmap_.clear();
            prog_.reset();
            keep_alive_.reset();
        }

        // Protected by mtx_
        hpx::spinlock mtx_;
        std::vector<arrival> inbox_;
        bool started_ = false;
        bool running_ = false;
        bool finished_ = false;
        bool has_reducer_ = false;
        bool inbox_failed_ = false;
        char const* inbox_error_fallback_ = nullptr;
        std::string inbox_error_msg_;

        // Owned exclusively by the active runner while running_ == true
        registry_key key_{};
        std::shared_ptr<void const> keep_alive_;
        std::shared_ptr<program const> prog_;
        route_fn_type route_;
        send_fn_type send_fn_ = nullptr;
        std::size_t pc_ = 0;
        std::size_t missing_ = 0;
        bool sent_ = false;
        bool done_ = false;
        bool gather_parts_ = false;
        bool consume_acc_on_send_ = false;
        bool expect_slice_source_ = false;
        bool use_bitmap_ = false;
        std::vector<std::uint8_t> round_received_;
        std::vector<std::uint8_t> expected_bitmap_;
        std::vector<arrival> held_;
        std::vector<std::pair<std::uint32_t, message_payload<T>>>
            round_reduce_buf_;
        std::optional<T> acc_;
        std::vector<T> slice_source_;
        std::vector<std::optional<T>> parts_;
        reducer_type reducer_;
        completion_type completion_;
    };
}    // namespace hpx::collectives::detail::engine

#include <hpx/config/warnings_suffix.hpp>
