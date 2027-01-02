//  Copyright (c) 2014 Thomas Heller
//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2007 Richard D Guidry Jr
//  Copyright (c) 2011 Bryce Lelbach
//  Copyright (c) 2011 Katelyn Kufahl
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/assert.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/io_service.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/threading.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/modules/util.hpp>

#include <hpx/modules/parcelset_base.hpp>
#include <hpx/parcelset/connection_cache.hpp>
#include <hpx/parcelset/detail/call_for_each.hpp>
#include <hpx/parcelset/detail/parcel_await.hpp>
#include <hpx/parcelset/device_conduit.hpp>
#include <hpx/parcelset/encode_parcels.hpp>
#include <hpx/parcelset/parcelhandler.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

// parcelport_impl is meant for the parcelports in the HPX libraries: anywhere
// else MSVC expects to find its instantiation in these. Only a test with a
// parcelport of its own defines this (see resend_queued_parcels.cpp).
#if !defined(HPX_PARCELPORT_IMPL_EXPORT)
#define HPX_PARCELPORT_IMPL_EXPORT HPX_EXPORT
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parcelset {

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename ConnectionHandler>
    struct connection_handler_traits;

    HPX_CXX_EXPORT template <typename ConnectionHandler>
    class HPX_PARCELPORT_IMPL_EXPORT parcelport_impl : public parcelport
    {
        using connection = typename connection_handler_traits<
            ConnectionHandler>::connection_type;

    public:
        static char const* connection_handler_type()
        {
            return connection_handler_traits<ConnectionHandler>::type();
        }

        static std::size_t thread_pool_size(
            util::runtime_configuration const& ini)
        {
            std::string key("hpx.parcel.");
            key += connection_handler_type();

            return hpx::util::get_entry_as<std::size_t>(
                ini, key + ".io_pool_size", 2);
        }

        static char const* pool_name()
        {
            return connection_handler_traits<ConnectionHandler>::pool_name();
        }

        static char const* pool_name_postfix()
        {
            return connection_handler_traits<
                ConnectionHandler>::pool_name_postfix();
        }

        static std::size_t max_connections(
            util::runtime_configuration const& ini)
        {
            std::string key("hpx.parcel.");
            key += connection_handler_type();

            return hpx::util::get_entry_as<std::size_t>(
                ini, key + ".max_connections", HPX_PARCEL_MAX_CONNECTIONS);
        }

        static std::size_t max_connections_per_loc(
            util::runtime_configuration const& ini)
        {
            std::string key("hpx.parcel.");
            key += connection_handler_type();

            return hpx::util::get_entry_as<std::size_t>(ini,
                key + ".max_connections_per_locality",
                HPX_PARCEL_MAX_CONNECTIONS_PER_LOCALITY);
        }

        // A parcelport that can send device memory directly (e.g. MPI built
        // with CUDA or ROCm support) says so by providing
        // connection_handler_traits<>::send_device_memory(ini), one that can
        // receive into device memory directly by providing
        // connection_handler_traits<>::receive_device_memory(ini). The two
        // are separate: on some systems the network card reads device memory
        // much slower than it writes into it, there staging the data on the
        // sending side but receiving it directly is faster.
        template <typename Traits>
        using send_device_memory_t = decltype(Traits::send_device_memory(
            std::declval<util::runtime_configuration const&>()));

        static bool send_device_memory(util::runtime_configuration const& ini)
        {
            using traits = connection_handler_traits<ConnectionHandler>;
            if constexpr (hpx::util::is_detected_v<send_device_memory_t,
                              traits>)
            {
                return traits::send_device_memory(ini);
            }
            else
            {
                return false;
            }
        }

        template <typename Traits>
        using receive_device_memory_t = decltype(Traits::receive_device_memory(
            std::declval<util::runtime_configuration const&>()));

        static bool receive_device_memory(
            util::runtime_configuration const& ini)
        {
            using traits = connection_handler_traits<ConnectionHandler>;
            if constexpr (hpx::util::is_detected_v<receive_device_memory_t,
                              traits>)
            {
                return traits::receive_device_memory(ini);
            }
            else
            {
                return false;
            }
        }

        static std::size_t zero_copy_serialization_threshold(
            util::runtime_configuration const& ini)
        {
            std::string key("hpx.parcel.");
            key += connection_handler_type();

            return hpx::util::get_entry_as<std::size_t>(ini,
                key + ".zero_copy_serialization_threshold",
                HPX_ZERO_COPY_SERIALIZATION_THRESHOLD);
        }

        static std::size_t max_background_threads(
            util::runtime_configuration const& ini)
        {
            std::string key("hpx.parcel.");
            key += connection_handler_type();

            return hpx::util::get_entry_as<std::size_t>(ini,
                key + ".max_background_threads",
                (std::numeric_limits<std::size_t>::max)());
        }

        static std::chrono::milliseconds flush_timeout(
            util::runtime_configuration const& ini)
        {
            std::string key("hpx.parcel.");
            key += connection_handler_type();

            auto const value = hpx::util::get_entry_as<std::size_t>(
                ini, key + ".flush_timeout", 30000);
            constexpr std::size_t maximum = 600000;
            if (value > maximum)
            {
                LPT_(warning).format(
                    "{}.flush_timeout={} exceeds {} ms; using {} ms", key,
                    value, maximum, maximum);
            }
            return std::chrono::milliseconds((std::min) (value, maximum));
        }

    public:
        // NOLINTBEGIN(bugprone-crtp-constructor-accessibility)

        /// Construct the parcelport on the given locality.
        parcelport_impl(util::runtime_configuration const& ini,
            locality const& here,
            threads::policies::callback_notifier const& notifier)
          : parcelport(ini, here, connection_handler_type(),
                zero_copy_serialization_threshold(ini))
          , io_service_pool_(thread_pool_size(ini), notifier, pool_name(),
                pool_name_postfix())
          , connection_cache_(
                max_connections(ini), max_connections_per_loc(ini))
          , archive_flags_(0)
          , operations_in_flight_(0)
          , sends_on_hpx_threads_(0)
          , num_thread_(0)
          , max_background_thread_(max_background_threads(ini))
          , fast_path_(
                hpx::util::get_entry_as<int>(ini, "hpx.parcel.fast_path", -1))
          , flush_timeout_(flush_timeout(ini))
        {
            std::string const endian_out =
                get_config_entry("hpx.parcel.endian_out",
                    endian::native == endian::big ? "big" : "little");
            if (endian_out == "little")
            {
                archive_flags_ = archive_flags_ |
                    serialization::archive_flags::endian_little;
            }
            else if (endian_out == "big")
            {
                archive_flags_ =
                    archive_flags_ | serialization::archive_flags::endian_big;
            }
            else
            {
                HPX_ASSERT(endian_out == "little" || endian_out == "big");
            }

            if (!this->allow_array_optimizations())
            {
                archive_flags_ = archive_flags_ |
                    serialization::archive_flags::disable_array_optimization;
                archive_flags_ = archive_flags_ |
                    serialization::archive_flags::disable_data_chunking;
                archive_flags_ = archive_flags_ |
                    serialization::archive_flags::disable_receive_data_chunking;
            }
            else if (!this->allow_zero_copy_optimizations())
            {
                archive_flags_ = archive_flags_ |
                    serialization::archive_flags::disable_data_chunking;
                archive_flags_ = archive_flags_ |
                    serialization::archive_flags::disable_receive_data_chunking;
            }
            else if (!this->allow_zero_copy_receive_optimizations())
            {
                archive_flags_ = archive_flags_ |
                    serialization::archive_flags::disable_receive_data_chunking;
            }

            // zero-copy chunks may refer to device memory if the parcelport
            // sends device memory itself
            if (this->allow_zero_copy_optimizations() &&
                send_device_memory(ini) && this->use_device_memory())
            {
                archive_flags_ = archive_flags_ |
                    serialization::archive_flags::enable_device_chunks;
            }

            // zero-copy chunks may be received into device memory if the
            // parcelport receives device memory itself
            receive_device_memory_ =
                this->allow_zero_copy_receive_optimizations() &&
                receive_device_memory(ini) && this->use_device_memory();
        }

        parcelport_impl(parcelport_impl const&) = delete;
        parcelport_impl(parcelport_impl&&) = delete;
        // NOLINTEND(bugprone-crtp-constructor-accessibility)

        parcelport_impl& operator=(parcelport_impl const&) = delete;
        parcelport_impl& operator=(parcelport_impl&&) = delete;

        ~parcelport_impl() override
        {
            connection_cache_.clear();
        }

        // whether zero-copy chunks may be received into device memory
        // directly (see receive_device_memory)
        [[nodiscard]] constexpr bool receives_device_memory() const noexcept
        {
            return receive_device_memory_;
        }

        bool can_bootstrap() const override
        {
            return connection_handler_traits<
                ConnectionHandler>::send_early_parcel::value;
        }

        bool run(bool blocking = true) override
        {
            // start the pool and wait for all of its threads to have started
            // (and to have called the thread start callbacks)
            auto const p =
                std::make_shared<util::barrier>(io_service_pool_.size() + 1);
            if (io_service_pool_.run(false, p))
            {
                p->wait();
            }

            bool const success = connection_handler().do_run();

            if (success && blocking)
                io_service_pool_.join();

            return success;
        }

        // Early parcel handling is finished: from now on the background work
        // sends the parcels queued for a busy destination (see
        // can_send_immediate_impl). A connection handler that overrides this
        // has to call it.
        void initialized() override
        {
            initialized_.store(true, std::memory_order_release);
        }

        void flush_parcels() override
        {
            // We suspend our thread, which will make progress on the network
            hpx::execution_base::this_thread::yield(
                "parcelport_impl::flush_parcels");

            // Sends started by HPX threads finish only if HPX threads still
            // run. When the runtime stops, this is called on the main thread
            // once the thread manager has stopped: no HPX thread runs anymore,
            // and after a fatal error threads that were suspended in a send
            // (create_connection retrying a connect) never resume.
            bool const hpx_threads_run = threads::get_self_ptr() != nullptr;

            // make sure no more work is pending, wait for service pool to get
            // empty
            hpx::util::yield_while(
                [this, hpx_threads_run]() {
                    drain_pending_connect_sends();
                    if (!hpx::is_running())
                    {
                        retry_pending_parcels_without_workers();
                    }
                    bool const pending = operations_in_flight_ != 0 ||
                        (hpx_threads_run && sends_on_hpx_threads_ != 0) ||
                        get_pending_parcels_count(false) != 0;
                    if (pending)
                    {
                        progress_while_flushing();
                    }
                    return pending;
                },
                "parcelport_impl::flush_parcels");
        }

        void stop(bool blocking = true) override
        {
            if constexpr (requires(ConnectionHandler& handler) {
                              handler.abort_outgoing_connections(
                                  std::error_code{});
                          })
            {
                flush_parcels_for_shutdown();
            }
            else
            {
                flush_parcels();
            }

            if (blocking)
            {
                connection_cache_.shutdown();
                connection_handler().do_stop();
                io_service_pool_.wait();
                io_service_pool_.stop();
                io_service_pool_.join();
                connection_cache_.clear();
                io_service_pool_.clear();
            }
            else
            {
                io_service_pool_.stop();
            }
        }

    public:
        void put_parcel(locality const& dest, parcel p,
            write_handler_type f) noexcept override
        {
            HPX_ASSERT(dest.type() == type());

            if (parcelset::locality_was_disconnected(
                    p.destination_locality_id()))
            {
                detail::complete_with_error(p, f,
                    std::error_code(make_system_error_code(
                        hpx::error::locality_was_disconnected)));
                return;
            }

            if constexpr (connection_handler_traits<
                              ConnectionHandler>::is_connectionless::value &&
                connection_handler_traits<
                    ConnectionHandler>::send_immediate_parcels::value)
            {
                // hpx.parcel.fast_path: 1 tries every parcel with one encode
                // pass, -1 (the default) only those that don't need the
                // preprocessing pass, 0 none; the optimistic save gives up if
                // a value needs that pass after all
                if ((fast_path_ > 0 ||
                        (fast_path_ < 0 && !p.needs_preprocessing())) &&
                    try_send_fast(dest, p, f))
                {
                    return;
                }
            }

            // the same flags as for the real serialization (encode_parcels)
            std::uint32_t const flags = archive_flags_ |
                detail::device_conduit_flags(
                    *this, p.destination_locality_id());

            // Preprocess the parcel, waiting for the futures it refers to if
            // needed, then hand it to the sender or the queue. Whatever goes
            // wrong reaches f (see parcel_await_apply).
            detail::parcel_await_apply(
                HPX_MOVE(p), HPX_MOVE(f), flags,
                [this, dest](parcel&& p, write_handler_type&& f) {
                    if (connection_handler_traits<
                            ConnectionHandler>::send_immediate_parcels::value &&
                        can_send_immediate_impl(dest))
                    {
                        // throws only before the sender took the parcel
                        send_immediate_impl(dest, &f, &p, 1);
                        return;
                    }

                    // stores the parcel and its handler, or throws
                    enqueue_parcel(dest, HPX_MOVE(p), HPX_MOVE(f));
                    send_queued_parcels(dest);
                },
                this->get_zero_copy_serialization_threshold());
        }

        void put_parcels(locality const& dest, std::vector<parcel> parcels,
            std::vector<write_handler_type> handlers) noexcept override
        {
            HPX_ASSERT(parcels.size() == handlers.size());

#if defined(HPX_DEBUG)
            // make sure all parcels go to the same locality
            HPX_ASSERT(dest.type() == type());
            for (std::size_t i = 1; i != parcels.size(); ++i)
            {
                HPX_ASSERT(parcels[0].destination_locality() ==    //-V767
                    parcels[i].destination_locality());
            }
#endif

            if (parcels.empty())
            {
                return;    // nothing to do, return early
            }

            if (parcelset::locality_was_disconnected(
                    parcels[0].destination_locality_id()))
            {
                detail::complete_with_error(parcels, handlers,
                    std::error_code(make_system_error_code(
                        hpx::error::locality_was_disconnected)));
                return;
            }

            // the same flags as for the real serialization (encode_parcels)
            std::uint32_t const flags = archive_flags_ |
                detail::device_conduit_flags(
                    *this, parcels[0].destination_locality_id());

            // as in put_parcel: whatever goes wrong reaches the handlers the
            // sender or the queue didn't take (see parcels_await_apply)
            detail::parcels_await_apply(
                HPX_MOVE(parcels), HPX_MOVE(handlers), flags,
                [this, dest](std::vector<parcel>&& parcels,
                    std::vector<write_handler_type>&& handlers) {
                    if (connection_handler_traits<
                            ConnectionHandler>::send_immediate_parcels::value &&
                        can_send_immediate_impl(dest))
                    {
                        send_immediate_impl(dest, handlers.data(),
                            parcels.data(), parcels.size());
                        return;
                    }

                    // stores all parcels and handlers, or throws
                    enqueue_parcels(
                        dest, HPX_MOVE(parcels), HPX_MOVE(handlers));
                    send_queued_parcels(dest);
                },
                this->get_zero_copy_serialization_threshold());
        }

        void send_early_parcel(locality const& dest, parcel p) override
        {
            send_early_parcel_impl(dest, HPX_MOVE(p));
        }

        util::io_service_pool* get_thread_pool(char const* name) override
        {
            if (0 == std::strcmp(name, io_service_pool_.get_name()))
                return &io_service_pool_;
            return nullptr;
        }

        bool do_background_work(
            std::size_t num_thread, parcelport_background_mode mode) override
        {
            trigger_pending_work();
            return do_background_work_impl(num_thread, mode);
        }

        // Whether this parcelport is being stopped and has waited long enough
        // for its parcels (see flush_parcels_for_shutdown). A connection
        // handler that retries a send in a loop has to end that loop then: the
        // flush drives the background work itself, and couldn't see the end of
        // its time limit otherwise.
        bool flush_has_timed_out() const noexcept
        {
            auto const deadline =
                flush_deadline_.load(std::memory_order_acquire);
            return deadline != no_deadline &&
                std::chrono::steady_clock::now().time_since_epoch() >= deadline;
        }

        /// support enable_shared_from_this
        std::shared_ptr<parcelport_impl> shared_from_this()
        {
            return std::static_pointer_cast<parcelport_impl>(
                parcelset::parcelport::shared_from_this());
        }

        std::shared_ptr<parcelport_impl const> shared_from_this() const
        {
            return std::static_pointer_cast<parcelport_impl const>(
                parcelset::parcelport::shared_from_this());
        }

    protected:
        void fail_all_pending_parcels()
        {
            std::vector<locality> destinations;
            {
                std::lock_guard l(mtx_);
                destinations.reserve(pending_parcels_.size());
                for (auto const& entry : pending_parcels_)
                {
                    destinations.push_back(entry.first);
                }
            }
            for (locality const& dest : destinations)
            {
                fail_pending_parcels(dest);
            }
        }

        // The messages that the connection handler has taken and not finished
        // yet, if it counts them (pending_sends()). Those that are sent
        // immediately are counted nowhere else.
        std::size_t pending_sends_impl()
        {
            if constexpr (requires(ConnectionHandler& handler) {
                              handler.pending_sends();
                          })
            {
                return connection_handler().pending_sends();
            }
            else
            {
                return 0;
            }
        }

        // Goes down when a send completes, unless the next one was started
        // since (see completed_sends_). A message may be counted twice, which
        // makes no difference for that.
        std::size_t outstanding_sends()
        {
            return static_cast<std::size_t>(
                       static_cast<long>(operations_in_flight_)) +
                pending_sends_impl();
        }

        // Flush the parcels before the connection handler is stopped, but not
        // longer than flush_timeout: a peer that doesn't respond anymore must
        // not keep this locality from stopping. What isn't sent by then is
        // given up by the connection handler:
        //
        //   void abort_outgoing_connections(std::error_code const& reason);
        //
        // has to complete the post-processing handlers of all messages it has
        // taken, and their write handlers as soon as the memory the parcels
        // refer to isn't used anymore. It is called repeatedly until nothing
        // is pending.
        void flush_parcels_for_shutdown()
        {
            if (flush_timeout_.count() == 0)
            {
                flush_parcels();
                return;
            }
            bool const hpx_threads_run = threads::get_self_ptr() != nullptr;
            auto const pending = [this, hpx_threads_run] {
                // A queue removal and its handler reservation are observed
                // together. A finishing sender can also requeue a partial batch.
                std::lock_guard l(mtx_);
                return operations_in_flight_ != 0 ||
                    (hpx_threads_run && sends_on_hpx_threads_ != 0) ||
                    !parcel_destinations_.empty() || pending_sends_impl() != 0;
            };
            auto const restart_time_limit = [this] {
                flush_deadline_.store(
                    std::chrono::steady_clock::now().time_since_epoch() +
                        flush_timeout_,
                    std::memory_order_release);
            };
            restart_time_limit();
            std::size_t outstanding = outstanding_sends();
            std::size_t completed =
                completed_sends_.load(std::memory_order_relaxed);
            hpx::util::yield_while(
                [&] {
                    drain_pending_connect_sends();
                    if (!hpx::is_running())
                        retry_pending_parcels_without_workers();
                    if (!pending())
                    {
                        return false;
                    }
                    progress_while_flushing();

                    // A connection handler that does background work isn't
                    // stuck as long as its sends complete: the time limit
                    // starts again with each of them, so that parcels that
                    // are merely slow aren't given up.
                    if constexpr (connection_handler_traits<ConnectionHandler>::
                                      do_background_work::value)
                    {
                        std::size_t const now_outstanding = outstanding_sends();
                        std::size_t const now_completed =
                            completed_sends_.load(std::memory_order_relaxed);
                        if (now_outstanding < outstanding ||
                            now_completed != completed)
                        {
                            restart_time_limit();
                        }
                        outstanding = now_outstanding;
                        completed = now_completed;
                    }
                    return !flush_has_timed_out();
                },
                "parcelport_impl::flush_parcels_for_shutdown");
            if (!pending())
            {
                return;
            }

            LPT_(warning).format(
                "parcelport {}: giving up on the parcels that weren't sent "
                "within {} ms while stopping",
                type(), flush_timeout_.count());

            // Close admission before taking the first connection snapshot. A
            // sender that passed admission already has a counted operation.
            {
                std::lock_guard l(mtx_);
                if (!flush_abort_reason_)
                {
                    flush_abort_reason_ = hpx::tolerate_node_faults() ?
                        std::error_code(make_system_error_code(
                            hpx::error::locality_was_disconnected,
                            hpx::throwmode::lightweight)) :
                        std::make_error_code(std::errc::timed_out);
                }
                aborting_flush_.store(true, std::memory_order_release);
            }

            // An admitted sender can create a connection after an earlier
            // snapshot. Keep aborting connections until all admitted sends
            // (and their ACK reads, for TCP) have completed.
            do
            {
                drain_pending_connect_sends();
                connection_handler().abort_outgoing_connections(
                    flush_abort_reason_);
                fail_all_pending_parcels();
                hpx::execution_base::this_thread::yield(
                    "parcelport_impl::flush_parcels_for_shutdown_cancelled");
            } while (pending());
        }

        template <typename F>
        bool reschedule_on_thread(
            F&& f, threads::thread_schedule_state state, char const* funcname)
        {
            error_code ec(throwmode::lightweight);
            hpx::threads::thread_init_data data(
                hpx::threads::make_thread_function_nullary(HPX_FORWARD(F, f)),
                funcname, threads::thread_priority::normal,
                threads::thread_schedule_hint(
                    static_cast<std::int16_t>(get_next_num_thread())),
                threads::thread_stacksize::default_, state, true);

            auto id = hpx::threads::register_thread(data, ec);
            if (ec)
                return false;

            if (state == threads::thread_schedule_state::suspended)
            {
                threads::set_thread_state(id.noref(),
                    std::chrono::milliseconds(100),
                    threads::thread_schedule_state::pending,
                    threads::thread_restart_state::signaled,
                    threads::thread_priority::boost, true, ec);
            }

            return true;
        }

        // Whether a connection handler whose peers come and go has lost its
        // link to loc: it would fail every message to it. It says so by
        // providing is_link_lost(locality const&). This isn't the same as
        // can_connect: a peer that is leaving takes no new parcels, but those
        // queued for it can still be sent.
        bool is_link_lost_impl([[maybe_unused]] locality const& loc)
        {
            if constexpr (requires(
                              ConnectionHandler& ch) { ch.is_link_lost(loc); })
            {
                return connection_handler().is_link_lost(loc);
            }
            else
            {
                return false;
            }
        }

        // Take care of parcels for loc that weren't handed to the sender. If
        // this parcelport has lost its link to loc, another one may still
        // reach it: the parcel handler sends them through that one. Otherwise
        // they complete with ec.
        void resend_or_complete(locality const& loc,
            std::vector<parcel>&& parcels,
            std::vector<write_handler_type>&& handlers,
            std::error_code const& ec = make_system_error_code(
                hpx::error::locality_was_disconnected)) noexcept
        {
            // no parcel handler is left if the runtime has ended already
            if (parcelhandler* ph = get_parcel_handler_ptr();
                ph != nullptr && is_link_lost_impl(loc))
            {
                ph->resend_parcels(
                    *this, HPX_MOVE(parcels), HPX_MOVE(handlers), ec);
                return;
            }
            detail::complete_with_error(parcels, handlers, ec);
        }

        // Take the parcels still queued for loc out of the queue: no
        // connection to loc will be made anymore, so nothing else would send
        // or complete them. They go through another parcelport if one reaches
        // loc, or complete with locality_was_disconnected (see
        // resend_or_complete).
        void fail_pending_parcels(locality const& loc)
        {
            // A write handler running on an HPX thread may suspend.
            hpx::util::atomic_count& in_progress =
                threads::get_self_ptr() != nullptr ? sends_on_hpx_threads_ :
                                                     operations_in_flight_;
            std::error_code abort_reason;
            std::vector<parcel> parcels;
            std::vector<write_handler_type> handlers;

            {
                std::unique_lock const l(mtx_);

                [[maybe_unused]] util::ignore_while_checking il(&l);

                auto const it = pending_parcels_.find(loc);
                if (it == pending_parcels_.end())
                    return;

                ++in_progress;
                abort_reason = flush_abort_reason_;
                std::swap(parcels, hpx::get<0>(it->second));
                std::swap(handlers, hpx::get<1>(it->second));
                pending_parcels_.erase(it);

                if (parcel_destinations_.erase(loc) != 0)
                {
                    HPX_ASSERT(0 !=
                        num_parcel_destinations_.load(
                            std::memory_order_relaxed));
                    num_parcel_destinations_.fetch_sub(
                        1, std::memory_order_relaxed);
                }
            }

            // doesn't throw, whatever the handlers do: the mailbox parcelports
            // call this from a noexcept reset of a peer (see
            // mailbox::peer_reset)
            auto finish_operation = hpx::experimental::scope_exit(
                [&in_progress] { --in_progress; });
            if (abort_reason)
                detail::complete_with_error(parcels, handlers, abort_reason);
            else
                resend_or_complete(loc, HPX_MOVE(parcels), HPX_MOVE(handlers));
        }

        void fail_connect_attempt(locality const& loc,
            std::shared_ptr<connection> const& reserved,
            std::error_code const& ec)
        {
            std::vector<parcel> parcels;
            std::vector<write_handler_type> handlers;
            // Detach the batch while this attempt still owns the cache slot.
            // A parcel queued after this point belongs to the next attempt.
            dequeue_parcels(loc, parcels, handlers, true);

            if (aborting_flush_.load(std::memory_order_acquire))
                detail::complete_with_error(
                    parcels, handlers, flush_abort_reason_);
            else
                resend_or_complete(
                    loc, HPX_MOVE(parcels), HPX_MOVE(handlers), ec);

            // Complete this batch before releasing the connection slot.
            connection_cache_.clear(loc, reserved);

            bool retry_queued = false;
            {
                std::lock_guard l(mtx_);
                auto const it = pending_parcels_.find(loc);
                retry_queued = it != pending_parcels_.end() &&
                    !hpx::get<0>(it->second).empty();
            }
            if (retry_queued)
            {
                if (threads::get_self_ptr() == nullptr && hpx::is_running())
                {
                    try
                    {
                        if (connection_handler().reschedule_on_thread(
                                util::deferred_call(
                                    &parcelport_impl::
                                        get_connection_and_send_parcels,
                                    this, loc, false),
                                threads::thread_schedule_state::pending,
                                "failed_connect_retry"))
                        {
                            return;
                        }
                    }
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                    catch (...)
                    {
                        // Continue here if the thread manager is stopping.
                    }
                }
                get_connection_and_send_parcels(loc);
            }
        }

    public:
        // Cache specific functionality
        void remove_from_connection_cache_delayed(
            locality const& loc, bool const forced)
        {
            fail_pending_parcels(loc);

            // Connections to this locality may still be checked out of the
            // cache by sends in flight. Try again later in that case (if no
            // thread can be created anymore, the entry goes away with the
            // cache).
            if (!connection_cache_.try_clear(loc))
            {
                connection_handler().reschedule_on_thread(
                    util::deferred_call(
                        &parcelport_impl::remove_from_connection_cache, this,
                        loc, forced),
                    threads::thread_schedule_state::pending,
                    "remove_from_connection_cache_delayed");
            }
        }

        // A connection tells when the other side is done, so whether the
        // locality left or was forced out makes no difference here.
        void remove_from_connection_cache(
            locality const& loc, bool const forced) override
        {
            if (hpx::threads::get_self_ptr() == nullptr)
            {
                connection_handler().reschedule_on_thread(
                    util::deferred_call(
                        &parcelport_impl::remove_from_connection_cache_delayed,
                        this, loc, forced),
                    threads::thread_schedule_state::pending,
                    "remove_from_connection_cache");
            }
            else
            {
                remove_from_connection_cache_delayed(loc, forced);
            }
        }

        /// Return the name of this locality
        std::string get_locality_name() const override
        {
            return connection_handler().get_locality_name();
        }

        ////////////////////////////////////////////////////////////////////////
        // Return the given connection cache statistic
        std::int64_t get_connection_cache_statistics(
            connection_cache_statistics_type t, bool reset) override
        {
            switch (t)
            {
            case connection_cache_insertions:
                return connection_cache_.get_cache_insertions(reset);

            case connection_cache_evictions:
                return connection_cache_.get_cache_evictions(reset);

            case connection_cache_hits:
                return connection_cache_.get_cache_hits(reset);

            case connection_cache_misses:
                return connection_cache_.get_cache_misses(reset);

            case connection_cache_reclaims:
                return connection_cache_.get_cache_reclaims(reset);

            case connection_cache_reservation_failures:
                return connection_cache_.get_reservation_failures(reset);

            case connection_cache_num_connections:
                return connection_cache_.get_num_connections();

            case connection_cache_max_connections:
                return connection_cache_.get_max_connections();

            default:
                break;
            }

            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "parcelport_impl::get_connection_cache_statistics",
                "invalid connection cache statistics type");
        }

    private:
        ConnectionHandler& connection_handler()
        {
            return static_cast<ConnectionHandler&>(*this);
        }

        ConnectionHandler const& connection_handler() const
        {
            return static_cast<ConnectionHandler const&>(*this);
        }

        void send_early_parcel_impl(
            [[maybe_unused]] locality const& dest, [[maybe_unused]] parcel p)
        {
            if constexpr (connection_handler_traits<
                              ConnectionHandler>::send_early_parcel::value)
            {
                put_parcel(dest, HPX_MOVE(p),
                    [](std::error_code const& ec,
                        parcel const& parcel) -> void {
                        return early_pending_parcel_handler(ec, parcel);
                    });
            }
            else
            {
                HPX_THROW_EXCEPTION(hpx::error::network_error,
                    "send_early_parcel",
                    "This parcelport does not support sending early parcels");
            }
        }

        // The parcels of a connection handler that does background work move
        // on only through it: trigger_pending_work hands the queued ones over,
        // the connection handler progresses its transport (and may complete
        // the parcels to a destination that has gone away). The worker
        // threads do it, but none may be left when flush_parcels runs: the
        // runtime stops the parcelports on the main thread once the thread
        // manager has stopped, and the parcels its last threads sent (e.g. a
        // termination detection token) would wait forever. So the flush
        // drives the background work itself, as the first worker thread
        // would. A connection handler with io threads of its own (e.g. TCP)
        // doesn't need it.
        void progress_while_flushing()
        {
            if constexpr (connection_handler_traits<
                              ConnectionHandler>::do_background_work::value)
            {
                do_background_work(0, parcelport_background_mode::all);
            }
        }

        bool do_background_work_impl([[maybe_unused]] std::size_t num_thread,
            [[maybe_unused]] parcelport_background_mode mode)
        {
            if constexpr (connection_handler_traits<
                              ConnectionHandler>::do_background_work::value)
            {
                return connection_handler().background_work(num_thread, mode);
            }
            else
            {
                return false;
            }
        }

        bool can_send_immediate_impl()
        {
            if constexpr (connection_handler_traits<
                              ConnectionHandler>::send_immediate_parcels::value)
            {
                return connection_handler().can_send_immediate();
            }
            else
            {
                return false;
            }
        }

        // Whether a parcel to the given destination may be sent right away.
        // A connection handler that sends parcels immediately may refuse it
        // for a busy destination (can_send_immediate(locality const&)): the
        // parcels to it are then queued, and trigger_pending_work() sends
        // them together from the background work once the destination is
        // free again. Until the parcelport is initialized (bootstrap is
        // over), nothing would send queued parcels: the worker threads don't
        // run yet, so the (early) parcels are always sent right away then.
        //
        // If the link to the destination is lost, its parcels are queued as
        // well: get_connection_and_send_parcels hands them on to another
        // parcelport. The parcel handler may have chosen this one before it
        // knew (see parcelhandler::reachability_changed), or the parcel had to
        // wait for futures meanwhile.
        bool can_send_immediate_impl(locality const& dest)
        {
            if constexpr (connection_handler_traits<
                              ConnectionHandler>::send_immediate_parcels::value)
            {
                if (!initialized_.load(std::memory_order_acquire))
                {
                    return connection_handler().can_send_immediate();
                }
                if (is_link_lost_impl(dest))
                {
                    return false;
                }

                if constexpr (requires(ConnectionHandler& ch) {
                                  ch.can_send_immediate(dest);
                              })
                {
                    return connection_handler().can_send_immediate(dest);
                }
                else
                {
                    return connection_handler().can_send_immediate();
                }
            }
            else
            {
                return false;
            }
        }

    protected:
        void send_immediate_impl_connectionless(locality const& dest_,
            write_handler_type* fs, parcel* ps, std::size_t num_parcels)
        {
            static_assert(connection_handler_traits<
                              ConnectionHandler>::is_connectionless::value &&
                    connection_handler_traits<
                        ConnectionHandler>::send_immediate_parcels::value,
                "This parcelport is not suitable for the connectionless "
                "version of send_immediate!");

            if (fs == nullptr)
            {
                HPX_ASSERT(ps == nullptr);
                HPX_ASSERT(num_parcels == 0u);

                std::vector<parcel> parcels;
                std::vector<write_handler_type> handlers;
                if (!dequeue_parcels(dest_, parcels, handlers))
                {
                    return;
                }

                // the parcels left the queue: if sending them fails, the
                // handlers the sender didn't take get the error
                hpx::detail::try_catch_exception_ptr(
                    [&] {
                        send_immediate_impl_connectionless(dest_,
                            handlers.data(), parcels.data(), parcels.size());
                    },
                    [&](std::exception_ptr const& ep) {
                        detail::complete_with_error(parcels, handlers, ep);
                    });
                return;
            }

            // encode the parcels
            typename ConnectionHandler::sender_type::parcel_buffer_type buffer;
            std::size_t const encoded_parcels =
                encode_parcels(*this, ps, num_parcels, buffer, archive_flags_,
                    get_max_outbound_message_size());

            typename ConnectionHandler::sender_type::callback_fn_type
                callback_fn = detail::call_for_each(
                    detail::call_for_each::handlers_type(
                        std::make_move_iterator(fs),
                        std::make_move_iterator(fs + encoded_parcels)),
                    detail::call_for_each::parcels_type(
                        std::make_move_iterator(ps),
                        std::make_move_iterator(ps + encoded_parcels)),
                    HPX_MOVE(buffer.conduit_sends_),
                    HPX_MOVE(buffer.message_credits_));

            hand_to_sender(dest_, HPX_MOVE(buffer), callback_fn);

            if (num_parcels != encoded_parcels)
            {
                enqueue_overflow(dest_, ps + encoded_parcels,
                    fs + encoded_parcels, num_parcels - encoded_parcels,
                    encoded_parcels != 0);
            }
        }

        void send_immediate_impl_connection(locality const& dest_,
            write_handler_type* fs, parcel* ps, std::size_t num_parcels)
        {
            static_assert(!connection_handler_traits<
                              ConnectionHandler>::is_connectionless::value &&
                    connection_handler_traits<
                        ConnectionHandler>::send_immediate_parcels::value,
                "This parcelport is not suitable for the connection-oriented "
                "version of send_immediate!");
            // First try to get a connection ...
            std::uint64_t addr;
            connection* sender =
                connection_handler().get_connection(dest_, addr);

            // If we couldn't get one ... enqueue the parcel and move on
            std::size_t encoded_parcels = 0;
            std::vector<parcel> parcels;
            std::vector<write_handler_type> handlers;
            if (sender != nullptr)
            {
                if (fs == nullptr)
                {
                    HPX_ASSERT(ps == nullptr);
                    HPX_ASSERT(num_parcels == 0u);

                    if (!dequeue_parcels(dest_, parcels, handlers))
                    {
                        // Give this connection back to the connection
                        // handler as we couldn't dequeue parcels.
                        connection_handler().reclaim_connection(sender);
                        return;
                    }

                    ps = parcels.data();     //-V506
                    fs = handlers.data();    //-V506
                    num_parcels = parcels.size();
                    HPX_ASSERT(parcels.size() == handlers.size());
                }

                // encode the parcels
                auto encoded_buffer = sender->get_new_buffer();
                encoded_parcels =
                    encode_parcels(*this, ps, num_parcels, encoded_buffer,
                        archive_flags_, get_max_outbound_message_size());

                using handler_type = detail::call_for_each;

                if (sender->parcelport_->async_write(
                        handler_type(
                            handler_type::handlers_type(
                                std::make_move_iterator(fs),
                                std::make_move_iterator(fs + encoded_parcels)),
                            handler_type::parcels_type(
                                std::make_move_iterator(ps),
                                std::make_move_iterator(ps + encoded_parcels)),
                            HPX_MOVE(encoded_buffer.conduit_sends_),
                            HPX_MOVE(encoded_buffer.message_credits_)),
                        sender, addr, encoded_buffer))
                {
                    // we don't propagate errors for now
                }
            }
            if (num_parcels != encoded_parcels && fs != nullptr)
            {
                enqueue_overflow(dest_, ps + encoded_parcels,
                    fs + encoded_parcels, num_parcels - encoded_parcels,
                    encoded_parcels != 0);
            }
        }

        // Hand encoded parcels to the sender. A sender that throws before it
        // took the callback leaves it here: it is called with the error, so
        // the handlers it holds are completed exactly once either way. This
        // doesn't throw, the parcels were taken already.
        template <typename Buffer, typename Callback>
        void hand_to_sender(locality const& dest, Buffer&& buffer,
            Callback& callback_fn) noexcept
        {
            hpx::detail::try_catch_exception_ptr(
                [&] {
                    // every sender returns true, errors reach the callback
                    static_cast<void>(connection_handler().send_immediate(this,
                        dest, HPX_FORWARD(Buffer, buffer),
                        HPX_MOVE(callback_fn)));
                },
                [&](std::exception_ptr const& ep) {
                    if (!callback_fn)
                    {
                        detail::report_and_log_error(ep, [&] {
                            return hpx::util::format(
                                "parcelport: the sender threw after it took "
                                "the parcels: {}",
                                hpx::get_error_what(ep));
                        });
                        return;
                    }

                    // moved out first, so that it can't run twice
                    Callback cb = HPX_MOVE(callback_fn);
                    hpx::detail::try_catch_exception_ptr(
                        [&] { cb(make_error_code(ep)); },
                        [&](std::exception_ptr const& e) {
                            detail::report_and_log_error(e, [&] {
                                return hpx::util::format(
                                    "parcelport: completing parcels with an "
                                    "error failed: {}",
                                    hpx::get_error_what(e));
                            });
                        });
                });
        }

        // Queue the parcels that didn't fit into the message just sent. If
        // that fails and nothing was sent, the error is thrown (the caller
        // still holds all parcels). Otherwise the parcels were taken, and
        // their handlers get the error.
        void enqueue_overflow(locality const& dest, parcel* ps,
            write_handler_type* fs, std::size_t const count,
            bool const some_sent)
        {
            hpx::detail::try_catch_exception_ptr(
                [&] { enqueue_parcels(dest, ps, fs, count); },
                [&](std::exception_ptr const& ep) {
                    if (!some_sent)
                    {
                        std::rethrow_exception(ep);
                    }
                    for (std::size_t i = 0; i != count; ++i)
                    {
                        detail::complete_with_error(ps[i], fs[i], ep);
                    }
                });
        }

        void send_immediate_impl([[maybe_unused]] locality const& dest_,
            [[maybe_unused]] write_handler_type* fs,
            [[maybe_unused]] parcel* ps,
            [[maybe_unused]] std::size_t num_parcels)
        {
            if constexpr (connection_handler_traits<
                              ConnectionHandler>::is_connectionless::value)
            {
                send_immediate_impl_connectionless(dest_, fs, ps, num_parcels);
            }
            else if constexpr (connection_handler_traits<ConnectionHandler>::
                                   send_immediate_parcels::value)
            {
                send_immediate_impl_connection(dest_, fs, ps, num_parcels);
            }
            else
            {
                HPX_ASSERT(false);
            }
        }

    private:
        ///////////////////////////////////////////////////////////////////////
        std::shared_ptr<connection> get_connection(
            locality const& l, bool /* force */, error_code& ec)
        {
            // Request new connection from connection cache.
            std::shared_ptr<connection> sender_connection;

            if (connection_handler_traits<
                    ConnectionHandler>::send_immediate_parcels::value &&
                can_send_immediate_impl())
            {
                std::terminate();
            }

            // Get a connection or reserve space for a new connection.
            if (!connection_cache_.get_or_reserve(l, sender_connection))
            {
                // If no slot is available it's not a problem as the parcel
                // will be sent out whenever the next connection is returned
                // to the cache.
                if (&ec != &throws)
                    ec = make_success_code();
                return sender_connection;
            }

            // Check if we need to create the new connection.
            if (!sender_connection)
            {
                auto release_reservation = hpx::experimental::scope_exit(
                    [&] { connection_cache_.clear(l, sender_connection); });

                sender_connection =
                    connection_handler().create_connection(l, ec);
                if (sender_connection)
                {
                    release_reservation.release();
                    if (&ec != &throws)
                        ec = make_success_code();
                }
                else if (&ec != &throws && ec)
                {
                    // The caller completes the queued parcels with this error
                    // and releases the reserved slot after that (see
                    // get_connection_and_send_parcels).
                    release_reservation.release();
                }
                return sender_connection;
            }

            if (&ec != &throws)
                ec = make_success_code();

            return sender_connection;
        }

        ///////////////////////////////////////////////////////////////////////
        // Make room for count more elements in v. The capacity at least
        // doubles when it grows: a destination whose parcels stay queued would
        // otherwise move all of them again for each new one, under mtx_.
        template <typename Vector>
        static void reserve_more(Vector& v, std::size_t const count)
        {
            std::size_t const needed = v.size() + count;
            if (needed > v.capacity())
            {
                v.reserve((std::max) (needed, 2 * v.capacity()));
            }
        }

    protected:
        // Queue count parcels and their handlers for locality_id. Everything
        // that may throw comes before anything is moved: if this throws, the
        // caller still holds all of them.
        void enqueue_parcels(locality const& locality_id, parcel* ps,
            write_handler_type* fs, std::size_t const count)
        {
            std::unique_lock const l(mtx_);

            [[maybe_unused]] util::ignore_while_checking il(&l);

            auto& e = pending_parcels_[locality_id];
            auto& parcels = hpx::get<0>(e);
            auto& handlers = hpx::get<1>(e);
            HPX_ASSERT(parcels.size() == handlers.size());

            reserve_more(parcels, count);
            reserve_more(handlers, count);
            bool const inserted =
                parcel_destinations_.insert(locality_id).second;

            std::move(ps, ps + count, std::back_inserter(parcels));
            std::move(fs, fs + count, std::back_inserter(handlers));

            if (inserted)
            {
                num_parcel_destinations_.fetch_add(
                    1, std::memory_order_relaxed);
            }
        }

    private:
        void enqueue_parcel(
            locality const& locality_id, parcel&& p, write_handler_type&& f)
        {
            enqueue_parcels(locality_id, &p, &f, 1);
        }

        void enqueue_parcels(locality const& locality_id,
            std::vector<parcel>&& parcels,
            std::vector<write_handler_type>&& handlers)
        {
            HPX_ASSERT(parcels.size() == handlers.size());
            enqueue_parcels(
                locality_id, parcels.data(), handlers.data(), parcels.size());
        }

        // With wait, this waits for the lock instead of giving up when
        // another thread holds it.
        bool dequeue_parcels(locality const& locality_id,
            std::vector<parcel>& parcels,
            std::vector<write_handler_type>& handlers, bool const wait = false)
        {
            std::unique_lock l(mtx_, std::defer_lock);
            if (wait)
            {
                l.lock();
            }
            else if (!l.try_lock())
            {
                return false;
            }

            auto const it = pending_parcels_.find(locality_id);

            // do nothing if parcels have already been picked up by another
            // thread
            if (it != pending_parcels_.end() &&
                !hpx::get<0>(it->second).empty())
            {
                HPX_ASSERT(it->first == locality_id);
                HPX_ASSERT(handlers.empty());
                HPX_ASSERT(handlers.size() == parcels.size());
                std::swap(parcels, hpx::get<0>(it->second));
                HPX_ASSERT(hpx::get<0>(it->second).empty());
                std::swap(handlers, hpx::get<1>(it->second));
                HPX_ASSERT(handlers.size() == parcels.size());

                HPX_ASSERT(!handlers.empty());
            }
            else
            {
                // the entry may be gone (dequeue_parcel and
                // fail_pending_parcels erase it)
                HPX_ASSERT(it == pending_parcels_.end() ||
                    hpx::get<1>(it->second).empty());
                return false;
            }

            parcel_destinations_.erase(locality_id);

            HPX_ASSERT(
                0 != num_parcel_destinations_.load(std::memory_order_relaxed));
            num_parcel_destinations_.fetch_sub(1, std::memory_order_relaxed);

            return true;
        }

    protected:
        bool dequeue_parcel(
            locality& dest, parcel& p, write_handler_type& handler)
        {
            std::unique_lock const l(mtx_, std::try_to_lock);
            if (!l.owns_lock())
                return false;

            for (auto& pending : pending_parcels_)
            {
                auto& parcels = hpx::get<0>(pending.second);
                if (!parcels.empty())
                {
                    auto& handlers = hpx::get<1>(pending.second);
                    dest = pending.first;
                    p = HPX_MOVE(parcels.back());
                    parcels.pop_back();
                    handler = HPX_MOVE(handlers.back());
                    handlers.pop_back();

                    if (parcels.empty())
                    {
                        pending_parcels_.erase(dest);
                    }
                    return true;
                }
            }
            return false;
        }

        bool trigger_pending_work()
        {
            if (0 == num_parcel_destinations_.load(std::memory_order_relaxed))
                return true;

            std::vector<locality> destinations;

            {
                std::unique_lock const l(mtx_, std::try_to_lock);
                if (!l.owns_lock())
                    return true;

                if (parcel_destinations_.empty())
                    return true;

                destinations.reserve(parcel_destinations_.size());
                for (locality const& loc : parcel_destinations_)
                {
                    destinations.push_back(loc);
                }
            }

            // Create new HPX threads which send the parcels that are still
            // pending.
            for (locality const& loc : destinations)
            {
                get_connection_and_send_parcels(loc);
            }

            return true;
        }

    private:
        struct pending_connect_send
        {
            parcelport_impl* owner;
            locality destination;
            std::shared_ptr<connection> sender_connection;
            std::atomic<bool> claimed{false};

            pending_connect_send(parcelport_impl* owner_,
                locality const& destination_,
                std::shared_ptr<connection> sender_connection_)
              : owner(owner_)
              , destination(destination_)
              , sender_connection(HPX_MOVE(sender_connection_))
            {
            }

            void run()
            {
                if (claimed.exchange(true, std::memory_order_acq_rel))
                {
                    return;
                }
                // Parcel preparation can suspend on an HPX worker. Once that
                // worker claims the handoff, account for it like any other
                // worker send: after the thread manager stops it cannot resume.
                bool const on_worker = threads::get_self_ptr() != nullptr;
                if (on_worker)
                {
                    ++owner->sends_on_hpx_threads_;
                    --owner->operations_in_flight_;
                }
                owner->finish_pending_connect_send(this);
                auto finish = hpx::experimental::scope_exit([this, on_worker] {
                    if (on_worker)
                        --owner->sends_on_hpx_threads_;
                    else
                        --owner->operations_in_flight_;
                });
                owner->send_queued_parcels(
                    destination, HPX_MOVE(sender_connection));
            }
        };

        void finish_pending_connect_send(pending_connect_send const* send)
        {
            std::lock_guard l(pending_connect_sends_mtx_);
            std::erase_if(pending_connect_sends_,
                [send](std::shared_ptr<pending_connect_send> const& current) {
                    return current.get() == send;
                });
        }

        void drain_pending_connect_sends()
        {
            for (;;)
            {
                std::shared_ptr<pending_connect_send> send;
                {
                    std::lock_guard l(pending_connect_sends_mtx_);
                    for (auto const& current : pending_connect_sends_)
                    {
                        if (!current->claimed.load(std::memory_order_acquire))
                        {
                            send = current;
                            break;
                        }
                    }
                }
                if (!send)
                {
                    return;
                }
                send->run();
            }
        }

        void retry_pending_parcels_without_workers()
        {
            std::vector<locality> destinations;
            {
                std::lock_guard l(mtx_);
                for (auto const& [destination, queued] : pending_parcels_)
                {
                    if (!hpx::get<0>(queued).empty())
                    {
                        destinations.push_back(destination);
                    }
                }
            }
            for (locality const& destination : destinations)
            {
                get_connection_and_send_parcels(destination);
            }
        }

        // Send one parcel with one encode pass and no preprocessing pass.
        // Returns false, with p and f not changed, if the parcel must take
        // the usual path: the destination can't take it now, the parcel has a
        // serialization filter, or a value in it needs the preprocessing pass
        // (also data a device conduit moves, see encode_parcel_optimistic).
        // Whether the parcel was taken care of: sent, or completed with the
        // error that stopped it. It is taken only once nothing can fail
        // anymore, so f is intact for that.
        bool try_send_fast(
            locality const& dest, parcel& p, write_handler_type& f) noexcept
        {
            return hpx::detail::try_catch_exception_ptr(
                [&] { return try_send_fast_impl(dest, p, f); },
                [&](std::exception_ptr const& ep) {
                    detail::complete_with_error(p, f, ep);
                    return true;
                });
        }

        bool try_send_fast_impl(
            locality const& dest, parcel& p, write_handler_type& f)
        {
            if (!can_send_immediate_impl(dest))
            {
                return false;
            }

            if (std::unique_ptr<serialization::binary_filter> const filter(
                    p.get_serialization_filter());
                filter)
            {
                return false;
            }

            // the same flags as on the usual path (encode_parcels), the
            // receiver reads the parcel with them
            int const flags = archive_flags_ |
                static_cast<int>(detail::device_conduit_flags(
                    *this, p.destination_locality_id()));

            // A parcelport may say how large to make the buffer at first,
            // e.g. what it sends in one go (encode_buffer_size)
            std::size_t initial_size = 512;
            if constexpr (requires(
                              ConnectionHandler& h) { h.encode_buffer_size(); })
            {
                initial_size = connection_handler().encode_buffer_size();
            }

            typename ConnectionHandler::sender_type::parcel_buffer_type buffer;
            if (!encode_parcel_optimistic(
                    *this, p, buffer, flags, initial_size))
            {
                return false;
            }

            detail::call_for_each::handlers_type handlers;
            detail::call_for_each::parcels_type parcels;
            handlers.reserve(1);
            parcels.reserve(1);
            handlers.push_back(HPX_MOVE(f));
            parcels.push_back(HPX_MOVE(p));

            typename ConnectionHandler::sender_type::callback_fn_type
                callback_fn = detail::call_for_each(
                    HPX_MOVE(handlers), HPX_MOVE(parcels));

            hand_to_sender(dest, HPX_MOVE(buffer), callback_fn);
            return true;
        }

        ///////////////////////////////////////////////////////////////////////
        // Start sending the parcels queued for dest. This doesn't throw, the
        // parcels were taken: a failure before they left the queue leaves
        // them there for the next attempt (background work, the next parcel
        // for dest), one after that goes to their handlers.
        void send_queued_parcels(locality const& dest) noexcept
        {
            hpx::detail::try_catch_exception_ptr(
                [&] { get_connection_and_send_parcels(dest); },
                [&](std::exception_ptr const& ep) {
                    detail::log_error([&] {
                        return hpx::util::format(
                            "parcelport: sending queued parcels failed, they "
                            "stay queued: {}",
                            hpx::get_error_what(ep));
                    });
                });
        }

        ///////////////////////////////////////////////////////////////////////
        void get_connection_and_send_parcels(
            locality const& locality_id, bool /* background */ = false)
        {
            if (aborting_flush_.load(std::memory_order_acquire))
            {
                fail_pending_parcels(locality_id);
                return;
            }

            // Before the parcels are encoded, as that uses up the credits they
            // hold: they couldn't be sent through another parcelport anymore.
            // For the same reason a message that the sender has taken already
            // fails if the link is lost, even if nothing of it was written.
            if (is_link_lost_impl(locality_id))
            {
                std::vector<parcel> parcels;
                std::vector<write_handler_type> handlers;
                if (dequeue_parcels(locality_id, parcels, handlers, true))
                {
                    resend_or_complete(
                        locality_id, HPX_MOVE(parcels), HPX_MOVE(handlers));
                }
                return;
            }

            if (connection_handler_traits<
                    ConnectionHandler>::send_immediate_parcels::value &&
                can_send_immediate_impl())
            {
                // A parcelport that sends immediately may still report a
                // destination as busy: its parcels then stay queued and are
                // sent together (one message) by a later background work
                // call, once the destination is free again.
                if (can_send_immediate_impl(locality_id))
                {
                    send_immediate_impl(locality_id, nullptr, nullptr, 0);
                }
                return;
            }

            // a send on an HPX thread may suspend (see flush_parcels)
            hpx::util::atomic_count& in_progress =
                threads::get_self_ptr() != nullptr ? sends_on_hpx_threads_ :
                                                     operations_in_flight_;
            bool aborting = false;
            {
                std::lock_guard l(mtx_);
                aborting = aborting_flush_.load(std::memory_order_acquire);
                if (!aborting)
                {
                    ++in_progress;
                }
            }
            if (aborting)
            {
                fail_pending_parcels(locality_id);
                return;
            }
            auto finish_operation = hpx::experimental::scope_exit(
                [&in_progress] { --in_progress; });

            std::shared_ptr<connection> sender_connection;
            using connect_callback_type = hpx::move_only_function<void(
                std::shared_ptr<connection>, std::error_code)>;
            if constexpr (requires(ConnectionHandler& handler,
                              connect_callback_type callback) {
                              handler.async_create_connection(
                                  locality_id, HPX_MOVE(callback));
                          })
            {
                if (!connection_cache_.get_or_reserve(
                        locality_id, sender_connection))
                {
                    return;
                }

                if (!sender_connection)
                {
                    // Keep the reservation and queued parcels until Asio
                    // finishes the connection attempt. The I/O callback owns
                    // this in-flight operation while the HPX worker continues.
                    ++operations_in_flight_;
                    try
                    {
                        connection_handler().async_create_connection(
                            locality_id,
                            [this, locality_id](
                                std::shared_ptr<connection> established,
                                std::error_code const ec) {
                                auto finish_connect =
                                    hpx::experimental::scope_exit(
                                        [this] { --operations_in_flight_; });
                                if (ec || !established)
                                {
                                    fail_connect_attempt(locality_id,
                                        established,
                                        ec ?
                                            ec :
                                            std::error_code(
                                                make_system_error_code(hpx::
                                                        error::network_error)));
                                    return;
                                }
                                // Keep serialization off the I/O service while
                                // workers run. flush_parcels can claim this
                                // handoff if they stop before it executes.
                                ++operations_in_flight_;
                                std::shared_ptr<pending_connect_send> send;
                                try
                                {
                                    send =
                                        std::make_shared<pending_connect_send>(
                                            this, locality_id, established);
                                    std::lock_guard l(
                                        pending_connect_sends_mtx_);
                                    pending_connect_sends_.push_back(send);
                                }
                                catch (...)
                                {
                                    --operations_in_flight_;
                                    fail_connect_attempt(locality_id,
                                        established,
                                        std::error_code(make_system_error_code(
                                            hpx::error::network_error)));
                                    return;
                                }
                                if (hpx::is_running())
                                {
                                    try
                                    {
                                        if (connection_handler()
                                                .reschedule_on_thread(
                                                    [send] { send->run(); },
                                                    threads::
                                                        thread_schedule_state::
                                                            pending,
                                                    "async_connect_send"))
                                        {
                                            return;
                                        }
                                    }
                                    // NOLINTNEXTLINE(bugprone-empty-catch)
                                    catch (...)
                                    {
                                        // Continue on this I/O thread if
                                        // workers cannot be registered.
                                    }
                                }
                                send->run();
                            });
                    }
                    catch (...)
                    {
                        --operations_in_flight_;
                        fail_connect_attempt(locality_id, sender_connection,
                            std::error_code(make_system_error_code(
                                hpx::error::network_error)));
                    }
                    return;
                }
            }
            else
            {
                // Other parcelports still create their connections
                // synchronously and report creation errors here.
                constexpr bool force_connection = true;
                error_code ec;
                sender_connection =
                    get_connection(locality_id, force_connection, ec);

                if (!sender_connection)
                {
                    if (ec)
                    {
                        auto release_reservation =
                            hpx::experimental::scope_exit([&] {
                                connection_cache_.clear(
                                    locality_id, sender_connection);
                            });
                        std::vector<parcel> parcels;
                        std::vector<write_handler_type> handlers;
                        if (dequeue_parcels(
                                locality_id, parcels, handlers, true))
                        {
                            resend_or_complete(locality_id, HPX_MOVE(parcels),
                                HPX_MOVE(handlers), ec);
                        }
                    }
                    return;
                }
            }

            send_queued_parcels(locality_id, HPX_MOVE(sender_connection));
        }

        void send_queued_parcels(locality const& locality_id,
            std::shared_ptr<connection> sender_connection)
        {
            if (aborting_flush_.load(std::memory_order_acquire))
            {
                fail_pending_parcels(locality_id);
                connection_cache_.clear(locality_id, sender_connection);
                return;
            }

            // repeat until no more parcels are to be sent
            std::vector<parcel> parcels;
            std::vector<write_handler_type> handlers;

            if (!dequeue_parcels(locality_id, parcels, handlers))
            {
                // Give this connection back to the cache as we couldn't dequeue
                // parcels.
                connection_cache_.reclaim(locality_id, sender_connection);
            }
            else
            {
                // The parcels left the queue: if sending them fails, the
                // handlers that weren't handed on get the error.
                hpx::detail::try_catch_exception_ptr(
                    [&] {
                        send_pending_parcels(locality_id, sender_connection,
                            HPX_MOVE(parcels), HPX_MOVE(handlers));
                    },
                    [&](std::exception_ptr const& ep) {
                        detail::complete_with_error(parcels, handlers, ep);
                    });
            }
        }

        void send_pending_parcels_trampoline(std::error_code const& ec,
            locality const& locality_id,
            std::shared_ptr<connection> sender_connection)
        {
            HPX_ASSERT(operations_in_flight_ != 0);
            completed_sends_.fetch_add(1, std::memory_order_relaxed);

            // A shutdown flush must also wait for handlers of queued parcels.
            auto finish_operation = hpx::experimental::scope_exit(
                [this] { --operations_in_flight_; });

#if defined(HPX_TRACK_STATE_OF_OUTGOING_TCP_CONNECTION)
            sender_connection->set_state(connection::state_scheduled_thread);
#endif
            if (!ec)
            {
                // Give this connection back to the cache as it's not
                // needed anymore.
                connection_cache_.reclaim(locality_id, sender_connection);
            }
            else
            {
                // remove this connection from cache
                connection_cache_.clear(locality_id, sender_connection);
            }

            if (aborting_flush_.load(std::memory_order_acquire))
            {
                fail_pending_parcels(locality_id);
                return;
            }

            {
                std::lock_guard l(mtx_);

                // HPX_ASSERT(locality_id == sender_connection->destination());
                if (auto const it = pending_parcels_.find(locality_id);
                    it == pending_parcels_.end() ||
                    hpx::get<0>(it->second).empty())
                {
                    return;
                }
            }

            // Send the parcels that are still pending from a new HPX thread.
            // Keep parcel preparation off the I/O thread while HPX workers
            // are available; only send here during shutdown.
            if (threads::get_self_ptr() == nullptr && hpx::is_running() &&
                connection_handler().reschedule_on_thread(
                    util::deferred_call(
                        &parcelport_impl::get_connection_and_send_parcels, this,
                        locality_id, false),
                    threads::thread_schedule_state::pending,
                    "send_pending_parcels_trampoline"))
            {
                return;
            }

            get_connection_and_send_parcels(locality_id);
        }

        void send_pending_parcels(parcelset::locality const& parcel_locality_id,
            std::shared_ptr<connection> sender_connection,
            std::vector<parcel>&& parcels,                 //-V826
            std::vector<write_handler_type>&& handlers)    //-V826
        {
#if defined(HPX_TRACK_STATE_OF_OUTGOING_TCP_CONNECTION)
            sender_connection->set_state(connection::state_send_pending);
#endif

#if defined(HPX_DEBUG)
            // verify the connection points to the right destination
            // HPX_ASSERT(parcel_locality_id == sender_connection->destination());
            sender_connection->verify_(parcel_locality_id);
#endif
            // encode the parcels
            std::size_t const num_parcels = encode_parcels(*this,
                parcels.data(), parcels.size(), sender_connection->buffer_,
                archive_flags_, this->get_max_outbound_message_size());

            using hpx::parcelset::detail::call_for_each;
            if (num_parcels == parcels.size())
            {
                ++operations_in_flight_;

                // send all the parcels
                sender_connection->async_write(
                    call_for_each(HPX_MOVE(handlers), HPX_MOVE(parcels),
                        HPX_MOVE(sender_connection->buffer_.conduit_sends_),
                        HPX_MOVE(sender_connection->buffer_.message_credits_)),
                    hpx::bind_front(
                        &parcelport_impl::send_pending_parcels_trampoline,
                        this));
            }
            else
            {
                ++operations_in_flight_;

                // NOLINTNEXTLINE(bugprone-use-after-move)
                HPX_ASSERT(num_parcels < parcels.size());

                std::vector<write_handler_type> handled_handlers;
                handled_handlers.reserve(num_parcels);

                std::move(handlers.begin(), handlers.begin() + num_parcels,
                    std::back_inserter(handled_handlers));

                std::vector<parcel> handled_parcels;
                handled_parcels.reserve(num_parcels);

                std::move(parcels.begin(), parcels.begin() + num_parcels,
                    std::back_inserter(handled_parcels));

                // send only part of the parcels
                sender_connection->async_write(
                    call_for_each(HPX_MOVE(handled_handlers),
                        HPX_MOVE(handled_parcels),
                        HPX_MOVE(sender_connection->buffer_.conduit_sends_),
                        HPX_MOVE(sender_connection->buffer_.message_credits_)),
                    hpx::bind_front(
                        &parcelport_impl::send_pending_parcels_trampoline,
                        this));

                // give back unhandled parcels
                parcels.erase(parcels.begin(), parcels.begin() + num_parcels);
                handlers.erase(
                    handlers.begin(), handlers.begin() + num_parcels);

                enqueue_parcels(
                    parcel_locality_id, HPX_MOVE(parcels), HPX_MOVE(handlers));
            }

            // Note: this function must not suspend. It executes within the
            // operations_in_flight_ window opened by the caller, and a
            // suspension here can live-lock against a higher-priority thread
            // spinning in flush_parcels waiting for that count to drop.
        }

    public:
        std::size_t get_next_num_thread()
        {
            return ++num_thread_ % max_background_thread_;
        }

    protected:
        /// The pool of io_service objects used to perform asynchronous operations.
        util::io_service_pool io_service_pool_;

        /// The connection cache for sending connections
        util::connection_cache<connection, locality> connection_cache_;

        using mutex_type = hpx::spinlock;

        int archive_flags_;
        bool receive_device_memory_ = false;
        hpx::util::atomic_count operations_in_flight_;

        // The sends that have given their connection back. A completed send
        // may start the next one before it leaves operations_in_flight_, so
        // that count alone doesn't show that the sends go on.
        std::atomic<std::size_t> completed_sends_ = 0;

        // get_connection_and_send_parcels calls running on HPX threads
        hpx::util::atomic_count sends_on_hpx_threads_;

        // These handoffs stay claimable until a worker actually starts them.
        // flush_parcels executes any that shutdown leaves in the worker queue.
        std::mutex pending_connect_sends_mtx_;
        std::vector<std::shared_ptr<pending_connect_send>>
            pending_connect_sends_;

        std::atomic<std::size_t> num_thread_;
        std::size_t const max_background_thread_;

        // which parcels to try to send with one encode pass
        // (hpx.parcel.fast_path: 1 all, -1 those that need no preprocessing,
        // 0 none)
        int const fast_path_;

        std::chrono::milliseconds const flush_timeout_;

        // when flush_parcels_for_shutdown gives up
        static constexpr std::chrono::steady_clock::duration no_deadline =
            (std::chrono::steady_clock::duration::max) ();
        std::atomic<std::chrono::steady_clock::duration> flush_deadline_ =
            no_deadline;

        std::error_code flush_abort_reason_;    // set once, under mtx_
        std::atomic<bool> aborting_flush_ = false;

        // set once early parcel handling is finished (see initialized)
        std::atomic<bool> initialized_ = false;
    };
}    // namespace hpx::parcelset

#include <hpx/config/warnings_suffix.hpp>

#endif
