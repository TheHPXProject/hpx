//  Copyright (c) 2026 Christopher Taylor
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_OPENSHMEM)
#include <hpx/modules/command_line_handling.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/plugin.hpp>
#include <hpx/modules/preprocessor.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/util.hpp>
#include <hpx/openshmem_base/openshmem_environment.hpp>
#include <hpx/parcelport_openshmem/locality.hpp>
#include <hpx/parcelport_openshmem/mailbox_array.hpp>
#include <hpx/parcelport_openshmem/receiver.hpp>
#include <hpx/parcelport_openshmem/sender.hpp>
#include <hpx/parcelport_openshmem/sender_connection.hpp>
#include <hpx/parcelset/parcelport_impl.hpp>
#include <hpx/plugin_factories/parcelport_factory.hpp>

#include <asio/io_context.hpp>
#include <asio/post.hpp>
#include <asio/version.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>

#include <shmem.h>

// The defaults of hpx.parcel.openshmem.mtu and .slots, as strings.
#define HPX_OPENSHMEM_DEFAULT_MTU                                              \
    HPX_PP_STRINGIZE(HPX_PP_EXPAND(HPX_HAVE_PARCELPORT_OPENSHMEM_MTU))
#define HPX_OPENSHMEM_DEFAULT_SLOTS                                            \
    HPX_PP_STRINGIZE(HPX_PP_EXPAND(HPX_HAVE_PARCELPORT_OPENSHMEM_SLOTS))

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::parcelset {

    namespace policies::openshmem {
        class HPX_EXPORT parcelport;
    }    // namespace policies::openshmem

    template <>
    struct connection_handler_traits<policies::openshmem::parcelport>
    {
        using connection_type = policies::openshmem::sender_connection;
        using send_early_parcel = std::true_type;
        using do_background_work = std::true_type;
        using send_immediate_parcels = std::true_type;
        using is_connectionless = std::true_type;

        static constexpr char const* type() noexcept
        {
            return "openshmem";
        }

        static constexpr char const* pool_name() noexcept
        {
            return "parcel-pool-openshmem";
        }

        static constexpr char const* pool_name_postfix() noexcept
        {
            return "-openshmem";
        }
    };

    namespace policies::openshmem {

        class HPX_EXPORT parcelport : public parcelport_impl<parcelport>
        {
            using base_type = parcelport_impl<parcelport>;

            static parcelset::locality here(std::size_t my_pe)
            {
                return parcelset::locality(
                    locality(static_cast<std::int32_t>(my_pe)));
            }

            // Unlike get_entry_as(), this doesn't replace a value that is not a
            // number by the default.
            static std::size_t get_size_setting(
                util::runtime_configuration const& ini, std::string const& key,
                std::size_t const dflt)
            {
                std::string const entry = ini.get_entry(key, "");
                if (entry.empty())
                {
                    return dflt;
                }
                try
                {
                    return hpx::util::from_string<std::size_t>(entry);
                }
                catch (hpx::util::bad_lexical_cast const&)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "hpx::parcelset::policies::openshmem::parcelport",
                        "{} must be a number (is '{}')", key, entry);
                }
            }

            // Page size.  0 (the default) selects it automatically: as large
            // as 1 MiB (fewer atomics/fences/loop iterations per byte, about
            // 25% faster on 8 nodes than 64 KiB), but shrunk as the job grows
            // so that the symmetric rx+tx rings (npes * slots * mtu * 2) stay
            // within 128 MiB, half of the default 256 MiB symmetric heap. The
            // result depends only on npes and slots, so it is identical on
            // every PE, as the wire protocol requires.
            static std::size_t mtu(util::runtime_configuration const& ini,
                std::size_t num_pes, std::size_t slots)
            {
                std::size_t const configured =
                    get_size_setting(ini, "hpx.parcel.openshmem.mtu", 0);
                if (configured != 0)
                {
                    // Very small pages hold hardly more than their header and
                    // limit the size of a message (max_message_chunks pages);
                    // the credit counters after the pages need the alignment.
                    if (configured < mailbox_array::min_mtu ||
                        configured % 64 != 0)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                            "hpx::parcelset::policies::openshmem::parcelport",
                            "hpx.parcel.openshmem.mtu must be 0 or a multiple "
                            "of 64 that is at least {} (is {})",
                            mailbox_array::min_mtu, configured);
                    }
                    return configured;
                }

                constexpr std::size_t budget = std::size_t(128) << 20;
                constexpr std::size_t max_mtu = std::size_t(1) << 20;
                constexpr std::size_t min_mtu = std::size_t(64) << 10;

                std::size_t const denom =
                    (std::max) (std::size_t(1), num_pes * slots * 2);
                std::size_t m = (std::min) (max_mtu, budget / denom);
                // round down to a power of two
                std::size_t p = min_mtu;
                while (p * 2 <= m)
                {
                    p *= 2;
                }
                return p;
            }

            // In-flight chunks per (sender,receiver) pair.  Must be
            // identical on every PE (the rx ring modulo is part of the wire
            // protocol), same caveat as mtu.
            static std::size_t slots(util::runtime_configuration const& ini)
            {
                std::size_t const slots =
                    get_size_setting(ini, "hpx.parcel.openshmem.slots",
                        mailbox_array::default_slots_per_dst);
                if (slots == 0)
                {
                    return 1;
                }
                // the ring slot of a page is its 32-bit counter modulo
                // slots, which stays consistent across the counter's wrap
                // only for a power of two
                if (!std::has_single_bit(slots))
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "hpx::parcelset::policies::openshmem::parcelport",
                        "hpx.parcel.openshmem.slots must be a power of two "
                        "(is {})",
                        slots);
                }
                return slots;
            }

            // Expected size (bytes) of the symmetric data segment the job was
            // launched with; used only to warn about large mappings at mailbox
            // construction time (an advisory, not a hard failure).
            static std::size_t symmetric_memory_size(
                util::runtime_configuration const& ini)
            {
                return hpx::util::get_entry_as<std::size_t>(ini,
                    "hpx.parcel.openshmem.symmetric_memory_size",
                    mailbox_array::default_symmetric_memory_size);
            }

            // Bound (seconds) for the empty wait in do_stop(). Shutdown must
            // terminate even if a peer stops returning credit for its last
            // in-flight transfers; when the timeout fires the few stranded
            // parcels are dropped.  The time is measured as *zero transfer
            // activity*: an empty that keeps moving pages waits as long as it
            // needs (no premature message drops), only a genuinely stalled
            // empty aborts.  Override with hpx.parcel.openshmem.stop_timeout.
            static std::size_t stop_timeout(
                util::runtime_configuration const& ini)
            {
                return hpx::util::get_entry_as<std::size_t>(
                    ini, "hpx.parcel.openshmem.stop_timeout", 30);
            }

            // checksum guard over received pages.  Off is only slightly faster
            // on checksum-heavy workloads and removes the corruption
            // tripwire, so leave it on unless profiling says otherwise.
            // Must be identical on every PE (sender and receiver must agree).
            static bool checksum(util::runtime_configuration const& ini)
            {
                return hpx::util::get_entry_as<bool>(
                    ini, "hpx.parcel.openshmem.checksum", true);
            }

            // Max source PEs probed per receive-scan pass.  0 = full scan
            // every pass.  Each probe issues a delivery-push (a remote
            // shmem_uint32_atomic_fetch) before reading the source's produced
            // counter, so this chiefly bounds the per-pass remote round-trip
            // cost at large n (see mailbox_array::default_probe_window).
            static std::size_t scan_window(
                util::runtime_configuration const& ini)
            {
                return hpx::util::get_entry_as<std::size_t>(ini,
                    "hpx.parcel.openshmem.scan_window",
                    mailbox_array::default_probe_window);
            }

            // Whether to compare the settings below across all PEs at startup.
            static bool uniform_check(util::runtime_configuration const& ini)
            {
                return hpx::util::get_entry_as<bool>(
                    ini, "hpx.parcel.openshmem.uniform_check", true);
            }

            struct page_settings
            {
                std::size_t mtu = 0;
                std::size_t slots = 1;
            };

            // Read the settings of the pages and make sure that all PEs can use
            // them. Every PE must use the same mtu, slots and checksum: the
            // size of the rings, the position of a page in them and its layout
            // depend on these values, a mismatch corrupts transfers silently.
            //
            // Collective.  This runs before the rings are allocated, as
            // shmem_calloc() needs the same size on every PE and waits for all
            // of them.  If the settings can't be used on one PE, all PEs throw:
            // the others would wait for it forever otherwise.
            static page_settings get_page_settings(
                util::runtime_configuration const& ini, std::size_t num_pes,
                std::size_t my_pe)
            {
                // a parcelport that is compiled in but not selected for this
                // run (another one is) has no OpenSHMEM runtime to carve from,
                // and its settings don't matter
                page_settings settings;
                if (!util::openshmem_environment::enabled())
                {
                    return settings;
                }

                std::exception_ptr error;
                try
                {
                    settings.slots = slots(ini);
                    settings.mtu = mtu(ini, num_pes, settings.slots);
                    mailbox_array::check_geometry(num_pes, settings.slots,
                        settings.mtu, symmetric_memory_size(ini));
                }
                catch (...)
                {
                    error = std::current_exception();
                }

                // mtu, slots, checksum, whether this PE has valid settings, and
                // whether any PE has failed; the memory has a fixed size
                constexpr std::size_t count = 5;
                constexpr std::size_t valid = 3;
                constexpr std::size_t failed = 4;
                auto* const shared = static_cast<std::uint64_t*>(
                    shmem_malloc(count * sizeof(std::uint64_t)));
                if (!shared)
                {
                    HPX_THROW_EXCEPTION(hpx::error::out_of_memory,
                        "openshmem::parcelport::get_page_settings",
                        "shmem_malloc failed on PE {}", my_pe);
                }

                shared[0] = settings.mtu;
                shared[1] = settings.slots;
                shared[2] = checksum(ini) ? 1 : 0;
                shared[valid] = error ? 0 : 1;
                shared[failed] = 0;
                shmem_barrier_all();

                if (!error && uniform_check(ini))
                {
                    std::uint64_t root[valid + 1] = {};
                    shmem_getmem(root, shared, sizeof(root), 0);
                    if (root[valid] != 0 &&
                        !std::equal(root, root + valid, shared))
                    {
                        error = HPX_GET_EXCEPTION(hpx::error::bad_parameter,
                            "openshmem::parcelport::get_page_settings",
                            hpx::util::format(
                                "the settings of PE {} differ from those of PE "
                                "0: hpx.parcel.openshmem.mtu={} (PE 0: {}), "
                                "hpx.parcel.openshmem.slots={} (PE 0: {}), "
                                "hpx.parcel.openshmem.checksum={} (PE 0: {}); "
                                "all PEs must use the same values",
                                my_pe, shared[0], root[0], shared[1], root[1],
                                shared[2], root[2]));
                    }
                }

                if (error)
                {
                    for (std::size_t pe = 0; pe != num_pes; ++pe)
                    {
                        shmem_uint64_atomic_set(
                            shared + failed, 1, static_cast<int>(pe));
                    }
                }

                // completes the updates above on all PEs
                shmem_barrier_all();
                bool const any_failed =
                    shmem_uint64_atomic_fetch(
                        shared + failed, static_cast<int>(my_pe)) != 0;
                shmem_free(shared);

                if (error)
                {
                    std::rethrow_exception(error);
                }
                if (any_failed)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "openshmem::parcelport::get_page_settings",
                        "the settings of the OpenSHMEM parcelport (mtu, slots, "
                        "checksum, or the size of the symmetric heap) are "
                        "invalid on another locality or differ between the "
                        "localities");
                }
                return settings;
            }

            static mailbox_array create_mailboxes(
                util::runtime_configuration const& ini, std::size_t num_pes,
                std::size_t my_pe, page_settings const& settings)
            {
                if (!util::openshmem_environment::enabled())
                {
                    return mailbox_array();
                }
                return mailbox_array(num_pes, my_pe, settings.mtu,
                    settings.slots, symmetric_memory_size(ini), checksum(ini),
                    scan_window(ini));
            }

        public:
            using sender_type = sender;
            parcelport(util::runtime_configuration const& ini,
                threads::policies::callback_notifier const& notifier)
              : base_type(ini, here(0), notifier)
              , stopped_(false)
              , num_pes_(static_cast<std::size_t>(
                    util::openshmem_environment::enabled() ? shmem_n_pes() : 1))
              , my_pe_(static_cast<std::size_t>(
                    util::openshmem_environment::enabled() ? shmem_my_pe() : 0))
              , settings_(get_page_settings(ini, num_pes_, my_pe_))
              , stop_timeout_(stop_timeout(ini))
              , mailboxes_(create_mailboxes(ini, num_pes_, my_pe_, settings_))
              , sender_(&mailboxes_)
              , receiver_(*this)
            {
                // The flag is process-global, do_stop() of an earlier runtime
                // of this process has set it.
                detail::g_discard_received.store(
                    false, std::memory_order_release);

                here_ = here(my_pe_);
                mailboxes_.set_progress_interval(
                    static_cast<std::uint32_t>(hpx::util::get_entry_as<int>(
                        ini, "hpx.parcel.openshmem.progress_interval", 16)));
                mailboxes_.set_remote_delivery(
                    hpx::util::get_entry_as<int>(
                        ini, "hpx.parcel.openshmem.remote_delivery", 0) != 0);
                // 1 (default): the HPX worker threads progress the transport
                // from their background work; 0: dedicated io drivers.
                worker_progress_ =
                    hpx::util::get_entry_as<int>(
                        ini, "hpx.parcel.openshmem.worker_progress", 1) != 0;
                send_immediate_ = hpx::util::get_entry_as<int>(ini,
                                      "hpx.parcel.openshmem.sendimm", 1) != 0;
            }

            parcelport(parcelport const&) = delete;
            parcelport(parcelport&&) = delete;
            parcelport& operator=(parcelport const&) = delete;
            parcelport& operator=(parcelport&&) = delete;

            ~parcelport() override = default;

            bool do_run()
            {
                sender_.run();
                receiver_.run();

                // Unlike the GASNet-EX port (whose teams are always
                // thread-multiple), an OpenSHMEM runtime may only provide
                // SHMEM_THREAD_SERIALIZED, in which case concurrent drivers
                // would be illegal.  Clamp to a single driver in that case so
                // the spin loop below stays valid under either thread model.
                // With worker progress (the default) the HPX worker threads
                // drive the transport from their background work, no io
                // driver is started and every worker scans all sources (one
                // arena).  Under SHMEM_THREAD_SERIALIZED only one of them at a
                // time is inside shmem_* (see progress_gated()).
                if (worker_progress_)
                {
                    // The worker threads don't run yet while the runtime
                    // starts (AGAS bootstrap), so one io driver progresses the
                    // transport until the runtime is up, as in the MPI
                    // parcelport.
                    arena_count_ = 1;
#if ASIO_VERSION >= 103400
                    ::asio::post(io_service_pool_.get_io_service(0),
                        hpx::bind(&parcelport::io_startup_work, this));
#else
                    io_service_pool_.get_io_service(0).post(
                        hpx::bind(&parcelport::io_startup_work, this));
#endif
                    return true;
                }

                arena_count_ = io_service_pool_.size();
                if (!util::openshmem_environment::thread_multiple())
                {
                    if (arena_count_ > 1)
                    {
                        std::cerr << "openshmem: PE " << my_pe_
                                  << ": OpenSHMEM runtime provided only "
                                     "SHMEM_THREAD_SERIALIZED (not "
                                     "SHMEM_THREAD_MULTIPLE), so concurrent "
                                     "drivers would be illegal; limiting "
                                     "hpx.parcel.openshmem.io_pool_size from "
                                  << arena_count_ << " to 1\n";
                    }
                    arena_count_ = 1;
                }

                for (std::size_t i = 0; i < arena_count_; ++i)
                {
#if ASIO_VERSION >= 103400
                    ::asio::post(
                        io_service_pool_.get_io_service(static_cast<int>(i)),
                        hpx::bind(&parcelport::io_service_work, this, i));
#else
                    io_service_pool_.get_io_service(static_cast<int>(i))
                        .post(hpx::bind(&parcelport::io_service_work, this, i));
#endif
                }
                return true;
            }

            void do_stop()
            {
                // Wait until all queued work is done. With worker_progress=1
                // this thread drives the progress as well, as nothing else may
                // be left to do so. Otherwise the io_service drivers do, and it
                // only waits: they run until 'stopped_' is set below, and
                // shmem_* may not allow calls from another thread at the same
                // time.  The wait deliberately uses no HPX
                // thread suspension: nothing wakes a suspended thread, and
                // the loop must not depend on the scheduler.
                //
                // The abort condition is *stall*, not a wall-clock budget: an
                // empty that keeps transferring pages is allowed to take as
                // long as it needs (otherwise a legitimately slow-but-moving
                // empty would drop messages), and only a genuinely stalled
                // empty -- no page movement for stop_timeout_ seconds -- aborts
                // so shutdown still terminates when a peer never returns
                // credit (or never publishes) again.  Transfer activity is
                // measured via mailbox_array::transfer_count(), which changes
                // exactly as often as pages move.
                detail::g_discard_received.store(
                    true, std::memory_order_release);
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
                        std::cerr << "openshmem: PE " << my_pe_
                                  << ": do_stop: no transport activity for "
                                  << stop_timeout_
                                  << " s; dropping pending transfers and "
                                     "proceeding with shutdown\n";
                        break;
                    }
                    // without io drivers nothing else may be left to drain
                    // the queues: drive progress here
                    if (worker_progress_)
                    {
                        progress_gated(0, parcelport_background_mode::all);
                    }
                    else
                    {
                        std::this_thread::sleep_for(
                            std::chrono::milliseconds(1));
                    }
                }

                if (util::openshmem_environment::thread_multiple())
                {
                    // SHMEM_THREAD_MULTIPLE: the drivers may still be
                    // pumping a stalled peer's straggler while we quiesce;
                    // the barrier (legal while other threads run
                    // non-collective shmem_* calls under this model) orders
                    // every PE's stores issued before it (data pages via
                    // putmem, produced/consumed credits via atomic_set).
                    // When it returns, no remote write is outstanding
                    // anywhere in the job, so no peer can write into our
                    // symmetric heap once we stop empty.  'stopped_' is
                    // set only below, so no driver is signalled to leave in
                    // the middle of the quiesce.
                    shmem_barrier_all();
                }

                // The drivers exit only after observing 'stopped_' below.
                // Under SHMEM_THREAD_SERIALIZED nothing below may touch
                // shmem_* until the last driver has left (io_service_work
                // decrements drivers_running_), so wait for them here.

                stopped_.store(true, std::memory_order_seq_cst);
                while (drivers_running_.load(std::memory_order_acquire) != 0 ||
                    workers_in_progress_.load(std::memory_order_seq_cst) != 0)
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }

                if (!util::openshmem_environment::thread_multiple())
                {
                    // SHMEM_THREAD_SERIALIZED: now exclusively
                    // single-threaded, so the final barrier is safe.  It
                    // guarantees every peer has observed our stores (and we
                    // theirs) before the transport is finalized by destroy().
                    shmem_barrier_all();
                }
            }

            // the host name: the localities on one host are assigned
            // different cores by it
            std::string get_locality_name() const override
            {
                return util::openshmem_environment::get_processor_name();
            }

            std::shared_ptr<sender_connection> create_connection(
                parcelset::locality const& l, error_code&)
            {
                int const dest_rank = l.get<locality>().rank();
                return sender_.create_connection(dest_rank, &mailboxes_);
            }

            parcelset::locality agas_locality(
                util::runtime_configuration const&) const override
            {
                return parcelset::locality(locality(0));
            }

            parcelset::locality create_locality() const override
            {
                return parcelset::locality(locality());
            }

            // Drive one step of transport progress.  Called from the io_service
            // drivers and (under SHMEM_THREAD_MULTIPLE) from any HPX thread that
            // runs the background-works scheduler callback.  'arena_idx' selects
            // the receive arena (a disjoint range of source PEs) so concurrent
            // scanners do not duplicate each other's probes.  Never blocks.
            bool progress(
                std::size_t arena_idx, parcelport_background_mode mode)
            {
                bool has_work = false;
                if (mode & parcelport_background_mode::send)
                {
                    has_work = sender_.background_work();
                }
                if (mode & parcelport_background_mode::receive)
                {
                    bool const r =
                        receiver_.background_work(arena_idx, arena_count_);
                    has_work = r || has_work;
                }
                return has_work;
            }

            // progress() for any thread: under SHMEM_THREAD_SERIALIZED the
            // threads must not be inside shmem_* at the same time, so a thread
            // that finds another one driving progress returns right away.
            // The received messages are dispatched after the gate is released
            // (see receiver::dispatch_received).
            bool progress_gated(
                std::size_t arena_idx, parcelport_background_mode mode)
            {
                bool has_work = false;
                if (util::openshmem_environment::thread_multiple())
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

                // outside of the gate: an action may suspend this thread
                if (mode & parcelport_background_mode::receive)
                {
                    has_work = receiver_.dispatch_received() || has_work;
                }
                return has_work;
            }

            // All shmem_* calls happen here (and in the io_service drivers
            // with worker_progress = 0).  Under SHMEM_THREAD_MULTIPLE any
            // number of worker threads drive progress at the same time; under
            // SHMEM_THREAD_SERIALIZED one at a time (progress_gated()).
            bool background_work(
                std::size_t num_thread, parcelport_background_mode mode)
            {
                if (stopped_.load(std::memory_order_acquire))
                {
                    return false;
                }

                // With worker_progress = 0 the io drivers progress the
                // transport instead.
                if (!worker_progress_)
                {
                    return false;
                }

                // Register as an in-flight caller *before* re-checking
                // 'stopped_' (seq_cst on both sides pairs with do_stop()):
                // either we see the stop flag and leave, or do_stop() sees
                // our count and waits, so no worker can still be inside
                // shmem_* when the symmetric heap is freed and the runtime
                // finalized.
                workers_in_progress_.fetch_add(1, std::memory_order_seq_cst);
                bool has_work = false;
                if (!stopped_.load(std::memory_order_seq_cst))
                {
                    std::size_t const arena_idx =
                        arena_count_ == 0 ? 0 : num_thread % arena_count_;
                    try
                    {
                        has_work = progress_gated(arena_idx, mode);
                    }
                    catch (...)
                    {
                        workers_in_progress_.fetch_sub(
                            1, std::memory_order_seq_cst);
                        throw;
                    }
                }
                workers_in_progress_.fetch_sub(1, std::memory_order_seq_cst);
                return has_work;
            }

            // Bootstrap is over: the worker threads take over the progress
            // from the startup driver (see io_startup_work).
            void initialized() override
            {
                startup_done_.store(true, std::memory_order_release);
                base_type::initialized();
            }

            bool can_send_immediate() const noexcept
            {
                return send_immediate_;
            }

            // Hybrid: a parcel goes out right away only if nothing is being
            // sent to its destination; otherwise it is queued by the
            // parcelport_impl, and the parcels queued for a destination are
            // sent together once it is free (option sendimm=0 always queues).
            bool can_send_immediate(parcelset::locality const& dest)
            {
                return send_immediate_ &&
                    !sender_.busy(dest.get<locality>().rank());
            }

            mailbox_array const& get_mailboxes() const noexcept
            {
                return mailboxes_;
            }

            mailbox_array& get_mailboxes() noexcept
            {
                return mailboxes_;
            }

            constexpr std::size_t num_pes() const noexcept
            {
                return num_pes_;
            }

            constexpr std::size_t my_pe() const noexcept
            {
                return my_pe_;
            }

            constexpr std::size_t mtu() const noexcept
            {
                return settings_.mtu;
            }

            bool send_immediate(parcelset::parcelport* pp,
                parcelset::locality const& dest,
                sender::parcel_buffer_type buffer,
                sender::callback_fn_type&& callbackFn)
            {
                (void) pp;
                return sender_.send_immediate(
                    dest, HPX_MOVE(buffer), HPX_MOVE(callbackFn));
            }

        private:
            // Progress during bootstrap, until the worker threads take over
            // (worker_progress = 1). The runtime calls initialized() once
            // the early parcels are handled, before the workers start.
            void io_startup_work()
            {
                drivers_running_.fetch_add(1, std::memory_order_relaxed);
                try
                {
                    std::size_t k = 0;
                    while (!startup_done_.load(std::memory_order_acquire) &&
                        !stopped_.load(std::memory_order_acquire))
                    {
                        if (progress_gated(0, parcelport_background_mode::all))
                        {
                            k = 0;
                        }
                        else
                        {
                            util::detail::yield_k(++k,
                                "hpx::parcelset::policies::openshmem::"
                                "parcelport::io_startup_work");
                        }
                    }
                }
                catch (...)
                {
                    drivers_running_.fetch_sub(1, std::memory_order_relaxed);
                    throw;
                }
                drivers_running_.fetch_sub(1, std::memory_order_relaxed);
            }

            void io_service_work(std::size_t arena_idx)
            {
                // Deliberate hot spin (no OS yield).  The receiver arena scan
                // continuously pumps the transport so a published page (data
                // + credit, both written into our symmetric heap) is picked up
                // promptly.  Yielding starves delivery and the sender window
                // fills.  Each driver only scans its own arena.
                //
                // Track the number of running drivers so do_stop() can wait
                // for the last of them to exit: under SHMEM_THREAD_SERIALIZED
                // this thread must be the only one touching shmem_* once the
                // empty completes.  The try/catch guarantees the count never
                // leaks if progress() throws.
                try
                {
                    drivers_running_.fetch_add(1, std::memory_order_relaxed);
                    while (!stopped_.load(std::memory_order_acquire))
                    {
                        progress(arena_idx, parcelport_background_mode::all);
                        receiver_.dispatch_received();
                    }
                }
                catch (...)
                {
                    drivers_running_.fetch_sub(1, std::memory_order_relaxed);
                    throw;
                }
                drivers_running_.fetch_sub(1, std::memory_order_relaxed);
            }

            std::atomic<bool> stopped_;
            bool worker_progress_ = true;
            bool send_immediate_ = true;
            std::atomic<bool> startup_done_ = false;
            // serializes progress() under SHMEM_THREAD_SERIALIZED
            std::mutex serialized_mtx_;
            std::atomic<std::size_t> drivers_running_{0};
            std::atomic<std::size_t> workers_in_progress_{0};

            std::size_t num_pes_;
            std::size_t my_pe_;
            page_settings settings_;
            std::size_t stop_timeout_ = 30;
            std::size_t arena_count_ = 1;
            mailbox_array mailboxes_;

            sender sender_;
            receiver<parcelport> receiver_;
        };
    }    // namespace policies::openshmem
}    // namespace hpx::parcelset

#include <hpx/config/warnings_suffix.hpp>

template <>
struct hpx::traits::plugin_config_data<
    hpx::parcelset::policies::openshmem::parcelport>
{
    static constexpr char const* priority() noexcept
    {
        return "100";
    }

    static void init(int* argc, char*** argv, util::command_line_handling& cfg)
    {
        util::openshmem_environment::init(argc, argv, cfg.rtcfg_);

        // another parcelport (or this one being disabled) leaves the
        // openshmem runtime uninitialised; do not query it then.
        // A local runtime doesn't use OpenSHMEM either, even if an earlier
        // runtime of this process has initialised it.
        if (!util::openshmem_environment::enabled() ||
            cfg.rtcfg_.mode_ == hpx::runtime_mode::local)
        {
            return;
        }

        // otherwise the parcelport that bootstraps the localities sets these
        if (!util::openshmem_environment::bootstraps_localities(cfg.rtcfg_))
        {
            return;
        }

        // Zero-copy chunks travel in the same page stream as the serialized
        // data (see sender_connection::prepare()).
        cfg.num_localities_ =
            static_cast<std::size_t>(util::openshmem_environment::size());
        cfg.node_ =
            static_cast<std::size_t>(util::openshmem_environment::rank());
    }

    static constexpr void init(hpx::resource::partitioner&) noexcept {}

    static void destroy() noexcept
    {
        util::openshmem_environment::finalize();
    }

    static constexpr char const* call() noexcept
    {
        // The io pool is sized freely under SHMEM_THREAD_MULTIPLE: every io
        // driver drives progress on its own arena (a disjoint range of source
        // PEs).  The value below is only a default; do_run() clamps it to 1
        // when the OpenSHMEM runtime provides only SHMEM_THREAD_SERIALIZED.
        return "mtu = "
               "${HPX_HAVE_PARCELPORT_OPENSHMEM_MTU:" HPX_OPENSHMEM_DEFAULT_MTU
               "}\n"
               // In-flight chunks per (sender,receiver) pair; raises
               // symmetric tx/rx memory linearly, so keep it small for very
               // large runs and increase it for high-latency links.
               "slots = "
               "${HPX_HAVE_PARCELPORT_OPENSHMEM_"
               "SLOTS:" HPX_OPENSHMEM_DEFAULT_SLOTS "}\n"
               // Expected symmetric data segment size (bytes; see
               // mailbox_array::default_symmetric_memory_size).
               "symmetric_memory_size = 268435456\n"
               // Seconds of zero page activity at shutdown before the empty wait
               // aborts and remaining in-flight transfers are dropped.  An
               // empty that keeps transferring pages waits as long as it needs;
               // only a genuine stall terminates early.
               "stop_timeout = 30\n"
               // CRC32 guard over received pages.  Leave on unless profiling
               // shows the pass; setting it to 0 removes the corruption
               // tripwire and must be identical on every PE.
               "checksum = 1\n"
               // Compare mtu, slots and checksum across all PEs at startup.
               "uniform_check = 1\n"
               // Max source PEs probed per receive-scan pass (0 = all).
               // Bounds the per-pass remote round-trip cost at large n.
               "scan_window = 8\n"
               // 1 (default): the HPX worker threads progress the transport
               // from their background work; 0: dedicated io drivers instead
               // (io_pool_size of them).
               "worker_progress = 1\n"
               // 1: send a parcel right away if nothing is being sent to its
               // destination, otherwise queue it and send the queued parcels
               // together once the destination is free (default); 0: queue
               // all parcels.
               "sendimm = 1\n"
               // 1 restores the legacy per-peer remote delivery fetches
               "remote_delivery = 0\n"
               // local progress every Nth scan (1 = every scan, 0 = never)
               "progress_interval = 16\n"
               // 1 prints io-thread timing/page statistics when stopping
               // Number of io drivers with worker_progress = 0.  The base
               // parcelport reads hpx.parcel.<pp>.io_pool_size (default 2).
               "io_pool_size = 2\n";
    }
};

HPX_REGISTER_PARCELPORT(
    hpx::parcelset::policies::openshmem::parcelport, openshmem)

#endif
