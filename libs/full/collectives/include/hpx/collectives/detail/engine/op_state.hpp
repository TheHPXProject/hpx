//  Copyright (c) 2026 Anshuman Agrawal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/collectives/config/defines.hpp>

#include <hpx/collectives/detail/engine/fwd.hpp>
#include <hpx/collectives/detail/engine/message.hpp>
#include <hpx/collectives/detail/engine/registry.hpp>
#include <hpx/collectives/detail/engine/schedule.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <exception>
#include <forward_list>
#include <memory>
#include <mutex>
#include <new>
#include <numeric>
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
    /// Physical target locality and logical destination site for a peer rank.
    HPX_CXX_EXPORT struct peer_route
    {
        hpx::id_type locality;
        std::uint32_t dest_site = 0;
    };

    /// Maps a peer index to its locality and site. It has to accept all sites,
    /// also the ones that the schedule of this site doesn't use.
    HPX_CXX_EXPORT using route_fn_type =
        hpx::move_only_function<peer_route(std::uint32_t)>;

    ///////////////////////////////////////////////////////////////////////////
    /// Runs the program of one collective operation at one site.
    ///
    /// Messages arrive in any order and on any thread, also before start().
    /// They are queued in inbox_, and one thread at a time (the runner) works
    /// on them. All other members belong to the runner, so user reducers, sends
    /// and the completion callback run without holding mtx_.
    ///
    /// A failed operation tells the sites it sends to, as these would wait for
    /// its messages forever otherwise. They fail and tell their own peers. A
    /// site that finds a mismatch tells all others.
    HPX_CXX_EXPORT template <typename T>
    class op_state final : public registry_entry
    {
    public:
        using reducer_type = hpx::move_only_function<void(
            std::optional<T>&, message_payload<T>&&, bool)>;
        using completion_type =
            hpx::move_only_function<void(op_state*, std::exception_ptr)>;
        using send_fn_type = void (*)(
            hpx::id_type const&, msg_header const&, message_payload<T>);
        using send_error_fn_type = void (*)(
            hpx::id_type const&, msg_header const&, std::string);

        struct start_config
        {
            std::shared_ptr<void const> keep_alive;
            std::shared_ptr<program const> prog;
            route_fn_type route;
            send_fn_type send_fn = nullptr;
            send_error_fn_type send_error_fn = nullptr;
            std::optional<T> value;
            std::vector<T> slice_source;
            reducer_type reducer;
            completion_type completion;
            bool gather_parts = false;
            bool consume_acc_on_send = false;
            bool expect_slice_source = false;
        };

        explicit op_state(registry_key const& key) noexcept
          : key_(key)
        {
        }

        [[nodiscard]] std::type_info const* payload_type()
            const noexcept override
        {
            return &typeid(T);
        }

        /// Start the operation. Its completion is invoked exactly once, with an
        /// error if the operation was started before.
        void start(start_config&& cfg) noexcept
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
                        "op_state::start", "the operation was started before"));
                return;
            }

            auto self = shared_from_this();

            keep_alive_ = HPX_MOVE(cfg.keep_alive);
            prog_ = HPX_MOVE(cfg.prog);
            route_ = HPX_MOVE(cfg.route);
            send_fn_ = cfg.send_fn;
            send_error_fn_ = cfg.send_error_fn;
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
                if (send_fn_ == nullptr || send_error_fn_ == nullptr)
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

                expected_.assign(prog_->num_sites, 0);
                if (cfg.value.has_value())
                {
                    acc_.emplace(HPX_MOVE(*cfg.value));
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
                fail(ep, extract_error_message(ep));
            }

            run_locked_owner();
        }

        /// Complete with \a ep instead of starting. Also tells other sites
        /// unless \a flags is msg_flags::none.
        void fail_start(
            start_config&& cfg, std::exception_ptr ep, msg_flags flags) noexcept
        {
            if (flags != msg_flags::none)
            {
                prog_ = HPX_MOVE(cfg.prog);
                route_ = HPX_MOVE(cfg.route);
                send_error_fn_ = cfg.send_error_fn;
                tell_peers(extract_error_message(ep), flags, unknown_sender);
            }
            invoke_completion_safely(HPX_MOVE(cfg.completion), HPX_MOVE(ep));
        }

        [[nodiscard]] bool abandon() noexcept override
        {
            arrivals unused;    // destroyed without the lock
            std::lock_guard lock(mtx_);
            if (started_)
            {
                return false;
            }
            finished_ = true;
            unused.swap(inbox_);
            return true;
        }

        /// Hand over a message that has arrived.
        void post(std::uint32_t round, std::uint32_t sender,
            message_payload<T>&& payload) noexcept
        {
            try
            {
                arrivals added;
                arrival& a = added.emplace_front();
                a.round = round;
                a.sender = sender;
                a.payload = HPX_MOVE(payload);
                enqueue(HPX_MOVE(added));
            }
            catch (...)
            {
                // The sender has not failed, it has to be told as well.
                enqueue(make_error(round, unknown_sender, msg_flags::error,
                    extract_error_message(std::current_exception())));
            }
        }

        void seed_error(
            msg_header const& header, std::string error_msg) noexcept override
        {
            deliver_error(header, HPX_MOVE(error_msg));
        }

        void deliver_error(
            msg_header const& header, std::string error_msg) noexcept override
        {
            enqueue(make_error(header.round, header.sender, header.flags,
                HPX_MOVE(error_msg)));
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

    private:
        struct arrival
        {
            std::uint32_t round = 0;
            std::uint32_t sender = 0;
            msg_flags flags = msg_flags::none;
            std::string error_msg;
            message_payload<T> payload;
        };

        // Moving an arrival from one list to another neither allocates nor
        // touches its payload.
        using arrivals = std::forward_list<arrival>;

        // Returns an empty list if there is no memory.
        static arrivals make_error(std::uint32_t round, std::uint32_t sender,
            msg_flags flags, std::string error_msg) noexcept
        {
            arrivals result;
            try
            {
                arrival& a = result.emplace_front();
                a.round = round;
                a.sender = sender;
                a.flags = flags;
                a.error_msg = HPX_MOVE(error_msg);
            }
            catch (...)
            {
                result.clear();
            }
            return result;
        }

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

        // An empty list stands for a message that was lost for lack of memory.
        void enqueue(arrivals added) noexcept
        {
            bool dispatch_async = false;
            {
                std::lock_guard lock(mtx_);
                if (finished_)
                {
                    return;
                }
                if (added.empty())
                {
                    message_lost_ = true;
                }
                inbox_.splice_after(inbox_.before_begin(), added);
                if (!started_ || running_)
                {
                    return;
                }
                running_ = true;
                dispatch_async = has_reducer_ ||
                    (hpx::threads::get_self_ptr() == nullptr) ||
                    !hpx::this_thread::has_sufficient_stack_space();
            }

            if (dispatch_async)
            {
                schedule_run();
            }
            else
            {
                run_locked_owner();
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
                fail(ep, extract_error_message(ep));
                run_locked_owner();
            }
        }

        void run_locked_owner() noexcept
        {
            auto self = shared_from_this();
            while (true)
            {
                arrivals batch;    // destroyed without the lock
                bool lost = false;
                {
                    std::lock_guard lock(mtx_);
                    batch.swap(inbox_);
                    lost = message_lost_;
                    if (done_)
                    {
                        finished_ = true;
                        running_ = false;
                        return;
                    }
                }

                batch.reverse();    // the first error decides
                try
                {
                    if (lost)
                    {
                        throw std::bad_alloc();
                    }
                    while (!done_ && !batch.empty())
                    {
                        accept(batch);
                    }
                    if (!done_)
                    {
                        advance();
                    }
                }
                catch (...)
                {
                    auto ep = std::current_exception();
                    fail(ep, extract_error_message(ep));
                }

                std::lock_guard lock(mtx_);
                if (!done_ && inbox_.empty() && !message_lost_)
                {
                    running_ = false;
                    return;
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
                    expect_receives(s);
                    receive_held(s);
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

        [[nodiscard]] bool is_expected(std::uint32_t sender) const noexcept
        {
            return sender < expected_.size() && expected_[sender] != 0;
        }

        [[nodiscard]] bool is_expected_later(
            std::uint32_t round, std::uint32_t sender) const noexcept
        {
            if (round < pc_ || round >= prog_->rounds.size())
            {
                return false;
            }
            auto const& senders = prog_->rounds[round].recv_from;
            return std::find(senders.begin(), senders.end(), sender) !=
                senders.end();
        }

        // Handle the first arrival of the batch.
        void accept(arrivals& batch)
        {
            arrival& a = batch.front();
            if (a.flags != msg_flags::none)
            {
                fail(make_remote_error_exception(a.error_msg, a.flags),
                    a.error_msg, a.sender, a.flags);
                return;
            }

            // A message that nobody waits for shows that the sites disagree,
            // for instance on the root. Some may wait for one that never comes.
            bool const current = sent_ && a.round == pc_;
            if (current ? !is_expected(a.sender) :
                          !is_expected_later(a.round, a.sender))
            {
                fail(make_remote_error_exception(
                         mismatch_message, msg_flags::mismatch),
                    mismatch_message, unknown_sender, msg_flags::mismatch);
                return;
            }

            if (current)
            {
                receive(prog_->rounds[pc_], a);
                batch.pop_front();
                return;
            }
            held_.splice_after(
                held_.before_begin(), batch, batch.before_begin());
        }

        void expect_receives(step const& s)
        {
            for (std::uint32_t const sender : s.recv_from)
            {
                if (sender >= expected_.size() || expected_[sender] != 0)
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "op_state::expect_receives",
                        "invalid or duplicate sender in the schedule");
                }
                expected_[sender] = 1;
            }
            missing_ = s.recv_from.size();
        }

        void receive_held(step const& s)
        {
            auto prev = held_.before_begin();
            for (auto it = held_.begin(); it != held_.end();)
            {
                if (it->round == pc_)
                {
                    receive(s, *it);
                    it = held_.erase_after(prev);
                }
                else
                {
                    prev = it++;
                }
            }
        }

        // Handle a message of the current round.
        void receive(step const& s, arrival& a)
        {
            if (!is_expected(a.sender))
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "op_state::receive",
                    "received two messages from the same sender");
            }
            expected_[a.sender] = 0;
            absorb(s, a);
            if (--missing_ == 0 && !round_reduce_buf_.empty())
            {
                flush_round_reduce();
            }
        }

        // Combine an incoming value with acc.
        void fold(std::optional<T>& acc, message_payload<T>&& incoming,
            bool incoming_on_left)
        {
            if (!acc.has_value())
            {
                acc.emplace(incoming.take());
                return;
            }
            if (!reducer_)
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "op_state::fold", "missing reducer for reduction step");
            }
            reducer_(acc, HPX_MOVE(incoming), incoming_on_left);
        }

        // Fold the values of a round and the own one in the order of the sites.
        void flush_round_reduce()
        {
            std::sort(round_reduce_buf_.begin(), round_reduce_buf_.end(),
                [](auto const& lhs, auto const& rhs) {
                    return lhs.first < rhs.first;
                });

            message_payload<T> own;
            if (acc_.has_value())
            {
                own = message_payload<T>::from_owned(HPX_MOVE(*acc_));
                acc_.reset();
            }
            for (auto& [sender, value] : round_reduce_buf_)
            {
                if (own.has_value() && prog_->this_site < sender)
                {
                    fold(acc_, HPX_MOVE(own), false);
                    own = {};
                }
                fold(acc_, HPX_MOVE(value), false);
            }
            if (own.has_value())
            {
                fold(acc_, HPX_MOVE(own), false);
            }
            round_reduce_buf_.clear();
        }

        void absorb(step const& s, arrival& a)
        {
            if (s.combine != combine_kind::none && !a.payload.has_value())
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "op_state::absorb", "received a message without a value");
            }

            switch (s.combine)
            {
            case combine_kind::none:
                break;

            case combine_kind::reduce:
                if (s.recv_from.size() > 1)
                {
                    round_reduce_buf_.emplace_back(
                        a.sender, HPX_MOVE(a.payload));
                    break;
                }
                fold(acc_, HPX_MOVE(a.payload), a.sender < prog_->this_site);
                break;

            case combine_kind::ordered_left:
                fold(acc_, HPX_MOVE(a.payload), true);
                break;

            case combine_kind::take:
                acc_.emplace(a.payload.take());
                break;

            case combine_kind::place:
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
            msg_header const header =
                make_header(round, target.dest_site, msg_flags::none);
            send_fn_(target.locality, header, HPX_MOVE(payload));
        }

        [[nodiscard]] msg_header make_header(std::uint32_t round,
            std::uint32_t dest_site, msg_flags flags) const noexcept
        {
            msg_header header{};
            header.comm = key_.comm;
            header.generation = key_.gen;
            header.round = round;
            header.sender = prog_->this_site;
            header.dest_site = dest_site;
            header.kind = key_.kind;
            header.flags = flags;
            return header;
        }

        // Tell the sites that wait for messages from this one. The site that
        // finds a mismatch tells all: the others run another schedule and may
        // wait for sites that this one doesn't send to.
        void tell_peers(std::string const& error_msg, msg_flags flags,
            std::uint32_t skip_peer) noexcept
        {
            if (!prog_ || !route_ || send_error_fn_ == nullptr)
            {
                return;
            }
            try
            {
                std::vector<std::uint32_t> peers;
                if (flags == msg_flags::mismatch && skip_peer == unknown_sender)
                {
                    peers.resize(prog_->num_sites);
                    std::iota(peers.begin(), peers.end(), std::uint32_t(0));
                    std::erase(peers, prog_->this_site);
                }
                for (auto const& s : prog_->rounds)
                {
                    for (std::uint32_t const peer : s.send_to)
                    {
                        if (peer == prog_->this_site || peer == skip_peer)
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
                        msg_header const header =
                            make_header(static_cast<std::uint32_t>(pc_),
                                target.dest_site, flags);
                        send_error_fn_(target.locality, header, error_msg);
                    }
                    catch (...)
                    {
                        // Still tell the other peers.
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
            registry_finish_entry(key_, *this);

            completion_type cb = HPX_MOVE(completion_);
            completion_ = {};
            invoke_completion_safely(HPX_MOVE(cb), std::exception_ptr{});
            cleanup_runner_state();
        }

        void fail(std::exception_ptr ep, std::string const& error_msg,
            std::uint32_t skip_peer = unknown_sender,
            msg_flags flags = msg_flags::error) noexcept
        {
            if (done_)
            {
                return;
            }
            done_ = true;
            registry_finish_entry(key_, *this);
            tell_peers(error_msg,
                hpx::parcelset::is_locality_lost_error(ep) ?
                    msg_flags::locality_lost :
                    flags,
                skip_peer);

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
            expected_.clear();
            prog_.reset();
            keep_alive_.reset();
        }

        registry_key const key_;

        // Protected by mtx_
        hpx::spinlock mtx_;
        arrivals inbox_;
        bool started_ = false;
        bool running_ = false;
        bool finished_ = false;
        bool has_reducer_ = false;
        bool message_lost_ = false;

        // Owned exclusively by the active runner while running_ == true
        std::shared_ptr<void const> keep_alive_;
        std::shared_ptr<program const> prog_;
        route_fn_type route_;
        send_fn_type send_fn_ = nullptr;
        send_error_fn_type send_error_fn_ = nullptr;
        std::size_t pc_ = 0;
        std::size_t missing_ = 0;
        bool sent_ = false;
        bool done_ = false;
        bool gather_parts_ = false;
        bool consume_acc_on_send_ = false;
        bool expect_slice_source_ = false;
        // By site: 1 if the current round still waits for its message.
        std::vector<std::uint8_t> expected_;
        // The messages of later rounds.
        arrivals held_;
        std::vector<std::pair<std::uint32_t, message_payload<T>>>
            round_reduce_buf_;
        std::optional<T> acc_;
        std::vector<T> slice_source_;
        std::vector<std::optional<T>> parts_;
        reducer_type reducer_;
        completion_type completion_;
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename T>
    std::shared_ptr<registry_entry> make_op_state(registry_key const& key)
    {
        return std::make_shared<op_state<T>>(key);
    }

    /// Hand a message that has arrived to its operation. A message for an
    /// operation that has finished, or whose communicator has lost a locality,
    /// is dropped.
    HPX_CXX_EXPORT template <typename T>
    void deliver(msg_header const& header, message_payload<T> payload) noexcept
    {
        msg_header error = header;
        error.sender = unknown_sender;
        error.flags = msg_flags::error;

        try
        {
            auto const res = registry_acquire_entry(
                header.key(), typeid(T), &make_op_state<T>);
            if (res.status == acquire_status::ok)
            {
                static_cast<op_state<T>&>(*res.entry)
                    .post(header.round, header.sender, HPX_MOVE(payload));
            }
            else if (res.status == acquire_status::mismatch)
            {
                error.flags = msg_flags::mismatch;
                res.entry->deliver_error(error, mismatch_message);
            }
        }
        catch (...)
        {
            registry_deliver_error(
                error, extract_error_message(std::current_exception()));
        }
    }

    /// Start the operation \a key at this site. All errors are passed to
    /// cfg.completion, which is invoked exactly once.
    HPX_CXX_EXPORT template <typename T>
    void start_operation(registry_key const& key,
        typename op_state<T>::start_config&& cfg) noexcept
    {
        std::exception_ptr error;
        msg_flags tell = msg_flags::none;
        try
        {
            auto const res =
                registry_acquire_entry(key, typeid(T), &make_op_state<T>);
            switch (res.status)
            {
            case acquire_status::ok:
                static_cast<op_state<T>&>(*res.entry).start(HPX_MOVE(cfg));
                return;

            case acquire_status::mismatch:
                if (res.entry->abandon())
                {
                    // A message from another site has made this entry. Nobody
                    // will start it, so tell the others from here.
                    registry_cancel_entry(key);
                    tell = msg_flags::mismatch;
                    error = HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                        "engine::start_operation", mismatch_message);
                    break;
                }
                [[fallthrough]];

            case acquire_status::finished:
                error = HPX_GET_EXCEPTION(hpx::error::invalid_status,
                    "engine::start_operation",
                    "this generation was used already");
                break;

            case acquire_status::locality_lost:
                // Other sites may not know about the loss.
                tell = msg_flags::locality_lost;
                error = make_lost_locality_exception(res.lost_locality);
                break;

            case acquire_status::stopped:
                error = HPX_GET_EXCEPTION(hpx::error::invalid_status,
                    "engine::start_operation", "the runtime has stopped");
                break;
            }
        }
        catch (...)
        {
            registry_cancel_entry(key);
            error = std::current_exception();
            tell = msg_flags::error;
        }

        op_state<T>(key).fail_start(HPX_MOVE(cfg), HPX_MOVE(error), tell);
    }
}    // namespace hpx::collectives::detail::engine

#include <hpx/config/warnings_suffix.hpp>
