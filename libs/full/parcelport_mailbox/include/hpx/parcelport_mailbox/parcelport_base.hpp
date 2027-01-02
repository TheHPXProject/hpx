//  Copyright (c) 2023-2026 Christopher Taylor
//  Copyright (c) 2019-2021 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The common base class of the mailbox parcelports (GASNet-EX, OpenSHMEM):
// settings, background work and shutdown.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/util.hpp>
#include <hpx/parcelport_mailbox/mailbox_array.hpp>
#include <hpx/parcelport_mailbox/peer_reset.hpp>
#include <hpx/parcelport_mailbox/receiver.hpp>
#include <hpx/parcelport_mailbox/sender.hpp>
#include <hpx/parcelport_mailbox/version_gate.hpp>

#include <asio/io_context.hpp>
#include <asio/post.hpp>
#include <asio/version.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <chrono>
#endif
#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::parcelset::policies::mailbox {

    // The common part of the connection_handler_traits of the parcelports.
    template <typename Policy>
    struct connection_traits
    {
        using connection_type = sender_connection<Policy>;
        using send_early_parcel = std::true_type;
        using do_background_work = std::true_type;
        using send_immediate_parcels = std::true_type;
        using is_connectionless = std::true_type;

        static constexpr char const* type() noexcept
        {
            return Policy::name;
        }
    };

    // Parcelport is the class derived from this one. See the documentation of
    // this module for what Policy has to provide.
    template <typename Parcelport, typename Policy>
    class parcelport_base : public parcelport_impl<Parcelport>
    {
        using base_type = parcelport_impl<Parcelport>;

    public:
        using sender_type = sender<Policy>;

    protected:
        using mailbox_type = typename Policy::mailbox_type;
        using locality_type = typename Policy::locality_type;
        using environment = typename Policy::environment;

        static parcelset::locality here(std::size_t my_pe)
        {
            return parcelset::locality(
                locality_type(static_cast<std::int32_t>(my_pe)));
        }

        // The locality of the run of pe that joined last (this PE's own for
        // my_pe_). A transport whose peers come and go adds the generation
        // of the run (see membership::generation): a locality then names a
        // run of a PE, not only the PE, so that what is meant for an earlier
        // run never reaches a later one on the same rank. Its locality type
        // has a constructor (rank, generation) and generation() then.
        parcelset::locality run_locality(std::size_t const pe) const
        {
            if constexpr (mailbox_type::dynamic_membership)
            {
                return run_locality(
                    pe, mailboxes_.get_membership().generation(pe));
            }
            else
            {
                return parcelset::locality(
                    locality_type(static_cast<std::int32_t>(pe)));
            }
        }

        // The locality of the run of pe with the given generation, for a
        // transport whose peers come and go.
        parcelset::locality run_locality(
            std::size_t const pe, std::uint64_t const generation) const
        {
            return parcelset::locality(
                locality_type(static_cast<std::int32_t>(pe), generation));
        }

        // The value of hpx.parcel.<name>.<key>
        template <typename T>
        static T get_setting(util::runtime_configuration const& ini,
            char const* key, T const dflt)
        {
            return hpx::util::get_entry_as<T>(ini,
                std::string("hpx.parcel.") + Policy::name + "." + key, dflt);
        }

        // checksum over received pages. Each parcelport's ini gives the
        // default: off where the library delivers complete pages (OpenSHMEM,
        // GASNet), on where a page may be damaged on its way. It costs a pass
        // over every page on both sides. Must be identical on every PE
        // (sender and receiver must agree); on if the entry is missing.
        static bool checksum(util::runtime_configuration const& ini)
        {
            return get_setting(ini, "checksum", true);
        }

        // Max source PEs probed per receive-scan pass.  0 = full scan every
        // pass.  This bounds the work per pass at large n (see
        // default_probe_window).
        static std::size_t scan_window(util::runtime_configuration const& ini)
        {
            return get_setting(ini, "scan_window", default_probe_window);
        }

        // Whether to compare mtu, slots and checksum across all PEs at startup:
        // a mismatch silently corrupts transfers.
        static bool uniform_check(util::runtime_configuration const& ini)
        {
            return get_setting(ini, "uniform_check", true);
        }

        // make_mailboxes(num_pes, my_pe) returns the mailboxes. It is called in
        // every run of a build that has this parcelport, also if another one
        // was selected: there is no transport then.
        template <typename F>
        parcelport_base(util::runtime_configuration const& ini,
            threads::policies::callback_notifier const& notifier,
            F&& make_mailboxes)
          : base_type(ini, here(0), notifier)
          // 1: every worker thread progresses the transport from its background
          // work (default); N>1: worker threads 0..N-1 only; 0: only the io
          // drivers.
          , worker_progress_(get_setting(ini, "worker_progress", 1))
          // 0 uses HPX's queued, coalescing send path
          , send_immediate_(get_setting(ini, "sendimm", 1) != 0)
          , num_pes_(environment::enabled() ?
                    static_cast<std::size_t>(environment::size()) :
                    1)
          , my_pe_(environment::enabled() ?
                    static_cast<std::size_t>(environment::rank()) :
                    0)
          , stop_timeout_(get_setting<std::size_t>(ini, "stop_timeout", 30))
          , mailboxes_(make_mailboxes(num_pes_, my_pe_))
          , sender_(&mailboxes_, this)
          , receiver_(*this)
        {
            // The flag is process-global, do_stop() of an earlier runtime of
            // this process has set it.
            Policy::discard_received.store(false, std::memory_order_release);
            // after the mailboxes: the transport has set this run's
            // generation while it allocated them
            this->here_ = run_locality(my_pe_);
        }

        ~parcelport_base() override = default;

    public:
        parcelport_base(parcelport_base const&) = delete;
        parcelport_base(parcelport_base&&) = delete;
        parcelport_base& operator=(parcelport_base const&) = delete;
        parcelport_base& operator=(parcelport_base&&) = delete;

        bool do_run()
        {
            ran_.store(true, std::memory_order_release);
            sender_.run();
            receiver_.run();

            // With worker progress (the default) the HPX worker threads drive
            // the transport from their background work and every worker scans
            // all sources (one arena).
            arena_count_ = 1;
            if (worker_progress_ > 0)
            {
                // The worker threads don't run yet while the runtime starts
                // (AGAS bootstrap), so one io driver progresses the transport
                // until the runtime calls initialized(), as in the MPI and LCI
                // parcelports.
                post(0, hpx::bind(&parcelport_base::io_startup_work, this));
                return true;
            }

            // Otherwise each io_service drives its own progress loop and scans
            // only its arena (a disjoint range of source PEs), if the library
            // allows calls from several threads at the same time.
            std::size_t const pool_size = this->io_service_pool_.size();
            if (Policy::thread_multiple())
            {
                arena_count_ = pool_size;
            }
            else if (pool_size > 1)
            {
                std::cerr << Policy::name << ": PE " << my_pe_
                          << ": the library doesn't allow calls from several "
                             "threads at the same time, limiting hpx.parcel."
                          << Policy::name << ".io_pool_size from " << pool_size
                          << " to 1\n";
            }

            for (std::size_t i = 0; i != arena_count_; ++i)
            {
                post(i, hpx::bind(&parcelport_base::io_service_work, this, i));
            }
            return true;
        }

        void do_stop()
        {
            // The runtime stops its parcelports more than once. Nothing makes
            // progress anymore after the first time, so waiting again for a
            // message that a peer has given up on would only take another
            // stop_timeout_.
            if (stopped_.load(std::memory_order_acquire))
            {
                return;
            }

            // A parcelport whose peers come and go is constructed, and joins
            // the peers, before its locality registers with AGAS, but runs
            // only once it is registered. If the locality ends before (e.g.
            // AGAS refused it as its name is taken) the parcelport has
            // exchanged nothing, and nobody waits for it: the others never
            // learn about a locality that wasn't registered, so they would
            // neither enter the final barrier with it nor drop it. It leaves
            // without the barrier; once its heartbeat stops (or by whatever
            // else its transport learns) the others take it for gone. The
            // PEs of a transport that are there from start to end all run,
            // and wait for each other in the barrier.
            if constexpr (mailbox_type::dynamic_membership)
            {
                if (!ran_.load(std::memory_order_acquire))
                {
                    return;
                }
            }

            // Wait until all queued work is done. With worker progress this
            // thread drives the progress as well, as nothing else may be left
            // to do so. Otherwise the io drivers do, and it only waits: they
            // run until 'stopped_' is set below, and the library may not allow
            // calls from another thread at the same time.  The wait
            // deliberately uses no HPX thread suspension: nothing wakes a
            // suspended thread, and the loop must not depend on the scheduler.
            //
            // The abort condition is *stall*, not a wall-clock budget: a wait
            // that keeps transferring pages is allowed to take as long as it
            // needs (otherwise messages would be dropped that are merely slow).
            // Only if no page has moved for stop_timeout_ seconds it gives up,
            // so shutdown still terminates when a peer never returns credit (or
            // never publishes) again.
            Policy::discard_received.store(true, std::memory_order_release);
            auto last_change = std::chrono::steady_clock::now();
            std::uint64_t last_count = mailboxes_.transfer_count();

            while (sender_.has_pending() || receiver_.has_pending())
            {
                std::uint64_t const count = mailboxes_.transfer_count();
                if (count != last_count)
                {
                    last_count = count;
                    last_change = std::chrono::steady_clock::now();
                }
                else if (std::chrono::steady_clock::now() - last_change >=
                    std::chrono::seconds(stop_timeout_))
                {
                    std::cerr << Policy::name << ": PE " << my_pe_
                              << ": do_stop: no transport activity for "
                              << stop_timeout_
                              << " s; dropping pending transfers and "
                                 "proceeding with shutdown\n";
                    sender_.dump_state(my_pe_);
                    receiver_.dump_state(my_pe_);
                    mailboxes_.dump_state();
                    break;
                }

                if (worker_progress_ > 0)
                {
                    progress_gated(0, parcelport_background_mode::all);
                }
                else
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            }

            // A final barrier makes sure that nothing this PE has sent is still
            // on its way, and that no other PE writes into our memory once it
            // is released: every connection waits for its last transfer before
            // it finishes.  Without it the last parcel could be lost, or the
            // memory be gone while a transfer into it was still in flight.  A
            // straggler that arrives after the last scan is dropped.
            //
            // If several threads may call the library the other threads can go
            // on, they never call a collective operation.  'stopped_' is set
            // only afterwards, as a peer may still need our progress.
            // Otherwise this has to wait until all of them have left.
            bool const thread_multiple = Policy::thread_multiple();
            if (thread_multiple)
            {
                Policy::barrier();
            }

            stopped_.store(true, std::memory_order_seq_cst);
            while (threads_in_progress_.load(std::memory_order_seq_cst) != 0)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }

            if (!thread_multiple)
            {
                Policy::barrier();
            }
        }

        // the host name: the localities on one host are assigned different
        // cores by it
        std::string get_locality_name() const override
        {
            return environment::get_processor_name();
        }

        // A destination whose run is over (see membership::reachable), or
        // whose rank a later run has taken, isn't connected to anymore: the
        // parcels queued for it go through another parcelport or complete with
        // locality_was_disconnected (parcelport_impl::
        // get_connection_and_send_parcels does that with the error), instead
        // of going into a connection whose message fails at its first step. A
        // rank outside the job is a bad_parameter (sender::create_connection).
        std::shared_ptr<sender_connection<Policy>> create_connection(
            parcelset::locality const& l, error_code& ec)
        {
            auto connection = sender_.create_connection(l);
            locality_type const& loc = l.template get<locality_type>();
            if (!reaches_run(mailboxes_.get_membership(), loc))
            {
                HPX_THROWS_IF(ec, hpx::error::locality_was_disconnected,
                    "mailbox::parcelport_base::create_connection",
                    "{}: the run of peer {} is over", Policy::name, loc.rank());
                return {};
            }
            return connection;
        }

        // The parcels queued for a run that isn't reached anymore are sent
        // through another parcelport (see parcelport_impl::is_link_lost_impl):
        // its locality may still live, e.g. if it stood still for so long that
        // it was taken for dead.
        bool is_link_lost(parcelset::locality const& l) const noexcept
        {
            return !reaches_run(
                mailboxes_.get_membership(), l.template get<locality_type>());
        }

        // The run of peer pe is over (its heartbeat has stopped, a new run of
        // it has greeted this one, or HPX has disconnected it), and the peer
        // was started over (see peer_reset.hpp). The parcels still queued
        // for it, waiting for a connection, would wait forever: nothing else
        // completes them if HPX doesn't learn that the locality is gone (e.g.
        // it ended while this one was still sending to it), and they keep
        // the parcelport from stopping (parcelport_impl::flush_parcels).
        // They go through another parcelport if one reaches the locality, or
        // complete with locality_was_disconnected, as when HPX disconnects
        // a locality (see remove_from_connection_cache). Parcels
        // to it that are put later take another parcelport: it isn't a
        // member anymore (see can_connect).
        //
        // The queue is found by the locality of the run that is over, which
        // has its generation: the next run may have joined already, and what
        // is queued for that one stays.
        void fail_parcels_to(
            std::size_t const pe, std::uint64_t const generation)
        {
            this->fail_pending_parcels(run_locality(pe, generation));
        }

        // A destination is reached through this parcelport only while it is
        // a member (see membership.hpp); the parcel handler takes another
        // parcelport for it otherwise. Every PE is a member for a transport
        // whose PEs are all there from start to end.
        bool can_connect(parcelset::locality const& l,
            bool const use_alternative_parcelport) override
        {
            return base_type::can_connect(l, use_alternative_parcelport) &&
                state_of_run(mailboxes_.get_membership(),
                    l.template get<locality_type>()) == member_state::member;
        }

        // HPX calls this on every other locality once a locality has been
        // disconnected: it never comes back under its locality id. For a
        // transport whose peers come and go, unless something else (its
        // heartbeat, a new run of it) told that it is gone first:
        //  - after hpx::disconnect it leaves (see membership::make_leaving):
        //    no new message goes to it, but what it still sends (e.g. the
        //    answers to the calls it received) is read until it has
        //    finished, then the pair is reset (see peer_reset.hpp);
        //  - after hpx::force_disconnect ('forced', e.g. it was found dead)
        //    it is gone at once: nothing more is read from it, the messages
        //    to it fail instead of waiting for credit it may never return.
        // In both cases the parcels waiting for it fail (below). A transport
        // whose peers are all there from start to end only drops its
        // connections, as before.
        void remove_from_connection_cache(
            parcelset::locality const& loc, bool const forced) override
        {
            if constexpr (mailbox_type::dynamic_membership)
            {
                // Only for the run that HPX has disconnected: the
                // notification may come late, or be retried, after the
                // transport has learned that the run is over and a new run
                // has joined on the same rank, which it mustn't drop. The
                // membership checks the generation in the same step as it
                // changes the state, so a new run that joins meanwhile isn't
                // changed either. Generation 0 names no run here (for the
                // membership it would mean whichever run is there).
                locality_type const& l = loc.template get<locality_type>();
                std::int32_t const rank = l.rank();
                if (l.generation() != 0 && rank >= 0 &&
                    static_cast<std::size_t>(rank) != mailboxes_.my_pe())
                {
                    auto& members = mailboxes_.get_membership();
                    auto const pe = static_cast<std::size_t>(rank);
                    if (forced)
                    {
                        members.make_gone(pe, l.generation());
                    }
                    else
                    {
                        members.make_leaving(pe, l.generation());
                    }
                }
            }
            base_type::remove_from_connection_cache(loc, forced);
        }

        // PE 0. Its generation isn't known before it has registered: the
        // locality says 'whichever run is there' (0, see
        // membership::state_of_run). PE 0 itself knows its own: the runtime
        // checks there that the AGAS locality is here().
        parcelset::locality agas_locality(
            util::runtime_configuration const&) const override
        {
            if (my_pe_ == 0)
            {
                return run_locality(my_pe_);
            }
            return parcelset::locality(locality_type(0));
        }

        parcelset::locality create_locality() const override
        {
            return parcelset::locality(locality_type());
        }

        // Called from any HPX thread that runs the background work of the
        // scheduler.
        bool background_work(
            std::size_t num_thread, parcelport_background_mode mode)
        {
            if (stopped_.load(std::memory_order_acquire))
            {
                return false;
            }

            // With worker_progress = 0 the io drivers progress the transport
            // instead. Nothing either when the worker may not poll the network
            // now (no_poll: the progress of the transport is the polling),
            // unless only the first worker_progress workers progress it: a
            // worker the scheduler lets poll may be none of them.
            if (worker_progress_ <= 0 ||
                (worker_progress_ > 1 &&
                    num_thread >= static_cast<std::size_t>(worker_progress_)) ||
                ((mode & parcelport_background_mode::no_poll) &&
                    worker_progress_ == 1))
            {
                return false;
            }

            // Register as an in-flight caller *before* re-checking 'stopped_'
            // (seq_cst on both sides pairs with do_stop()): either we see the
            // stop flag and leave, or do_stop() sees our count and waits, so no
            // worker is still inside the transport when it is torn down.
            in_progress_guard const guard(threads_in_progress_);
            if (stopped_.load(std::memory_order_seq_cst))
            {
                return false;
            }
            return progress_gated(num_thread % arena_count_, mode);
        }

        // Bootstrap is over: the worker threads take over the progress from the
        // startup driver (see io_startup_work).
        void initialized() override
        {
            startup_done_.store(true, std::memory_order_release);
            base_type::initialized();
        }

        bool can_send_immediate() const noexcept
        {
            return send_immediate_;
        }

        // Hybrid: a parcel goes out right away only if nothing is being sent to
        // its destination; otherwise it is queued by the parcelport_impl, and
        // the parcels queued for a destination are sent together once it is
        // free (option sendimm=0 always queues).
        bool can_send_immediate(parcelset::locality const& dest)
        {
            return send_immediate_ &&
                !sender_.busy(dest.template get<locality_type>().rank());
        }

        bool send_immediate(parcelset::parcelport*,
            parcelset::locality const& dest,
            typename sender_type::parcel_buffer_type buffer,
            typename sender_type::callback_fn_type&& callbackFn)
        {
            // The calling thread sends the parcel itself if every thread may
            // use the transport. It counts as being inside of the transport,
            // as in background_work().
            in_progress_guard const guard(threads_in_progress_);
            bool const send_now = worker_progress_ == 1 &&
                Policy::thread_multiple() &&
                !stopped_.load(std::memory_order_seq_cst);

            return sender_.send_immediate(
                dest, HPX_MOVE(buffer), HPX_MOVE(callbackFn), send_now);
        }

        // The messages that were given to the sender and not sent yet (see
        // parcelport_impl::flush_parcels_for_shutdown).
        std::size_t pending_sends() const noexcept
        {
            return sender_.pending();
        }

        // Don't wait for the pending messages any longer, they fail.
        void abort_outgoing_connections(std::error_code const& reason)
        {
            sender_.abort(error_code(reason, reason.message(),
                "mailbox::parcelport_base::abort_outgoing_connections",
                __FILE__, __LINE__, throwmode::lightweight));
        }

        mailbox_type& get_mailboxes() noexcept
        {
            return mailboxes_;
        }

    private:
        // Counts a thread as being inside the transport for the lifetime of the
        // guard, whatever way the scope is left.
        struct in_progress_guard
        {
            explicit in_progress_guard(
                std::atomic<std::size_t>& counter) noexcept
              : counter_(counter)
            {
                counter_.fetch_add(1, std::memory_order_seq_cst);
            }
            ~in_progress_guard()
            {
                counter_.fetch_sub(1, std::memory_order_seq_cst);
            }
            in_progress_guard(in_progress_guard const&) = delete;
            in_progress_guard(in_progress_guard&&) = delete;
            in_progress_guard& operator=(in_progress_guard const&) = delete;
            in_progress_guard& operator=(in_progress_guard&&) = delete;

        private:
            std::atomic<std::size_t>& counter_;
        };

        template <typename F>
        void post(std::size_t i, F&& f)
        {
            auto& service =
                this->io_service_pool_.get_io_service(static_cast<int>(i));
#if ASIO_VERSION >= 103400
            ::asio::post(service, HPX_FORWARD(F, f));
#else
            service.post(HPX_FORWARD(F, f));
#endif
        }

        // Drive one step of transport progress.  'arena_idx' selects the
        // receive arena (a disjoint range of source PEs) so concurrent scanners
        // do not duplicate each other's probes.  Never blocks.
        bool progress(std::size_t arena_idx, parcelport_background_mode mode)
        {
            bool has_work = false;
            if (mode & parcelport_background_mode::send)
            {
                has_work = sender_.background_work();
            }
            if (mode & parcelport_background_mode::receive)
            {
                has_work = receiver_.background_work(arena_idx, arena_count_) ||
                    has_work;
            }
            return has_work;
        }

        // Ends the runs of the peers that have left and starts the gone ones
        // over (see peer_reset.hpp). By whoever progresses the transport:
        // the worker threads (progress_gated) or the io drivers
        // (io_service_work, worker_progress = 0).
        //
        // It also tells the parcel handler when the state of any peer has
        // changed: who is reached through this parcelport depends on it (see
        // can_connect), and the choices made before may be wrong now (see
        // parcelhandler::reachability_changed). A run that came and went
        // since the last look counts as well: it has changed the version of
        // the membership, though its peer has the same state again.
        //
        // What of it calls the transport is serialized as progress() is:
        // with 'gated', for a library that allows only one thread at a
        // time, under serialized_mtx_, and skipped (to be done again) if
        // another thread holds it; not for the io drivers, which call
        // progress() without the lock as well. The parcels of a peer that
        // was started over are failed (fail_parcels_to) outside of the
        // lock, and once the pass over all peers is done: their handlers
        // may take long, suspend, or send more.
        //
        // Nothing for a transport whose peers are all there from start to
        // end (their localities have no generation either).
        void reset_peers([[maybe_unused]] bool const gated)
        {
            if constexpr (mailbox_type::dynamic_membership)
            {
                auto const gate = [this, gated](auto&& f) {
                    if (!gated || Policy::thread_multiple())
                    {
                        f();
                        return;
                    }
                    std::unique_lock l(serialized_mtx_, std::try_to_lock);
                    if (l.owns_lock())
                    {
                        f();
                    }
                };
                peer_reset_.run(mailboxes_, sender_, receiver_, gate,
                    [this](
                        std::size_t const pe, std::uint64_t const generation) {
                        fail_parcels_to(pe, generation);
                    });

                reach_gate_.run(mailboxes_.get_membership().version(), [this] {
                    // none if the runtime has ended already, while this
                    // parcelport still gives up on what a peer that died has
                    // left (see do_stop): nothing is sent anymore then
                    if (auto* ph = parcelset::get_parcel_handler_ptr())
                    {
                        ph->reachability_changed(*this);
                    }
                    return true;
                });
            }
        }

        // progress() for any thread: if the library allows only one thread
        // at a time, a thread that finds another one driving progress
        // returns right away.
        bool progress_gated(
            std::size_t arena_idx, parcelport_background_mode mode)
        {
            reset_peers(true);

            bool has_work = false;
            if (Policy::thread_multiple())
            {
                has_work = progress(arena_idx, mode);
            }
            else
            {
                std::unique_lock l(serialized_mtx_, std::try_to_lock);
                if (l.owns_lock())
                {
                    has_work = progress(arena_idx, mode);
                }
            }

            // outside of the gate: an action may suspend this thread (see
            // receiver::dispatch_received)
            if constexpr (Policy::deferred_dispatch)
            {
                if (mode & parcelport_background_mode::receive)
                {
                    has_work = receiver_.dispatch_received() || has_work;
                }
            }
            return has_work;
        }

        // Progress during bootstrap, until the worker threads take over. The
        // runtime calls initialized() once the early parcels are handled,
        // before the workers start.
        void io_startup_work()
        {
            in_progress_guard const guard(threads_in_progress_);
            std::size_t k = 0;
            while (!startup_done_.load(std::memory_order_acquire) &&
                !stopped_.load(std::memory_order_seq_cst))
            {
                if (progress_gated(0, parcelport_background_mode::all))
                {
                    k = 0;
                }
                else
                {
                    util::detail::yield_k(++k,
                        "hpx::parcelset::policies::mailbox::parcelport_base::"
                        "io_startup_work");
                }
            }
        }

        // An io driver (worker_progress = 0). Deliberate hot spin (no OS
        // yield): yielding starves the delivery of pages, and the window of the
        // sender fills.
        void io_service_work(std::size_t arena_idx)
        {
            in_progress_guard const guard(threads_in_progress_);
            while (!stopped_.load(std::memory_order_seq_cst))
            {
                reset_peers(false);
                progress(arena_idx, parcelport_background_mode::all);
                if constexpr (Policy::deferred_dispatch)
                {
                    receiver_.dispatch_received();
                }
            }
        }

        std::atomic<bool> stopped_{false};
        std::atomic<bool> startup_done_{false};
        // set by do_run(): the parcelport has run (see do_stop)
        std::atomic<bool> ran_{false};
        int worker_progress_;
        bool send_immediate_;

        // serializes progress() if the library allows only one thread at a time
        std::mutex serialized_mtx_;
        // the worker threads and io drivers that are inside the transport
        std::atomic<std::size_t> threads_in_progress_{0};

        // starts peers over that are gone, for a transport whose peers come
        // and go (see peer_reset.hpp), takes no space otherwise
        HPX_NO_UNIQUE_ADDRESS peer_reset<mailbox_type::dynamic_membership>
            peer_reset_;

    protected:
        std::size_t num_pes_;
        std::size_t my_pe_;

    private:
        // Seconds without any transfer until do_stop() gives up.
        std::size_t stop_timeout_;
        std::size_t arena_count_ = 1;

    protected:
        mailbox_type mailboxes_;
        sender_type sender_;
        receiver<Policy, parcelport_base> receiver_;

        // whether the parcel handler knows of the last change of a peer's
        // state (see reset_peers)
        version_gate reach_gate_;
    };
}    // namespace hpx::parcelset::policies::mailbox

#include <hpx/config/warnings_suffix.hpp>

#endif
