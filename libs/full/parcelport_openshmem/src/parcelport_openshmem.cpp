//  Copyright (c) 2026 Christopher Taylor
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_OPENSHMEM)
#include <hpx/modules/command_line_handling.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/parcelport_mailbox.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/plugin.hpp>
#include <hpx/modules/preprocessor.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/util.hpp>
#include <hpx/openshmem_base/openshmem_environment.hpp>
#include <hpx/parcelport_openshmem/locality.hpp>
#include <hpx/parcelport_openshmem/mailbox_policy.hpp>
#include <hpx/parcelport_openshmem/mailbox_transport.hpp>
#include <hpx/plugin_factories/parcelport_factory.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <ranges>
#include <string>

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
      : policies::mailbox::connection_traits<
            policies::openshmem::mailbox_policy>
    {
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

        class HPX_EXPORT parcelport
          : public mailbox::parcelport_base<parcelport, mailbox_policy>
        {
            using base_type =
                mailbox::parcelport_base<parcelport, mailbox_policy>;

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

            // Page size.  0 (the default) selects it automatically. If all
            // PEs share a node, 64 KiB: the receiver copies a page out of its
            // ring once the whole page is there, so small pages let it copy
            // while the sender writes the next ones (4 MiB one way 43% faster
            // than with 1 MiB pages on a Xeon, 30% on a GB10). Otherwise as
            // large as 1 MiB (fewer atomics/fences/loop iterations per byte,
            // about 25% faster on 8 nodes than 64 KiB), but shrunk as the job
            // grows so that the symmetric receive ring (npes * slots * mtu,
            // the pages aren't staged) stays within 64 MiB, a quarter of the
            // default 256 MiB symmetric heap. The result depends only on
            // npes, slots and whether all PEs share a node, so it is identical
            // on every PE, as the wire protocol requires.
            static std::size_t mtu(util::runtime_configuration const& ini,
                std::size_t num_pes, std::size_t slots, bool one_node)
            {
                std::size_t const configured =
                    get_size_setting(ini, "hpx.parcel.openshmem.mtu", 0);
                if (configured != 0)
                {
                    // Very small pages hold hardly more than their header and
                    // limit the size of a message (max_message_chunks pages);
                    // the credit counters after the pages need the alignment.
                    if (configured < mailbox_transport::min_mtu ||
                        configured % 64 != 0)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                            "hpx::parcelset::policies::openshmem::parcelport",
                            "hpx.parcel.openshmem.mtu must be 0 or a multiple "
                            "of 64 that is at least {} (is {})",
                            mailbox_transport::min_mtu, configured);
                    }
                    return configured;
                }

                constexpr std::size_t budget = std::size_t(64) << 20;
                constexpr std::size_t max_mtu = std::size_t(1) << 20;
                constexpr std::size_t min_mtu = std::size_t(64) << 10;
                if (one_node)
                {
                    return min_mtu;
                }

                std::size_t const denom =
                    (std::max) (std::size_t(1), num_pes * slots);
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
                        mailbox_transport::default_slots_per_dst);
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
                    mailbox_transport::default_symmetric_memory_size);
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

                // All PEs share a node if this PE can reach the memory of each
                // of them with loads and stores. Every PE comes to the same
                // answer; a library that maps no memory of other PEs gives
                // the page size for several nodes.
                bool const one_node = std::ranges::all_of(
                    std::views::iota(std::size_t(0), num_pes),
                    [shared](std::size_t const pe) {
                        return shmem_ptr(shared, static_cast<int>(pe)) !=
                            nullptr;
                    });

                page_settings settings;
                std::exception_ptr error;
                try
                {
                    settings.slots = slots(ini);
                    settings.mtu = mtu(ini, num_pes, settings.slots, one_node);
                    mailbox_transport::check_geometry(num_pes, settings.slots,
                        settings.mtu, symmetric_memory_size(ini));
                }
                catch (...)
                {
                    error = std::current_exception();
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
                std::size_t my_pe)
            {
                // a parcelport that is compiled in but not selected for this
                // run (another one is) has no OpenSHMEM runtime to allocate
                // from, and its settings don't matter
                if (!util::openshmem_environment::enabled())
                {
                    return mailbox_array();
                }
                page_settings const settings =
                    get_page_settings(ini, num_pes, my_pe);
                return mailbox_array(num_pes, my_pe, settings.mtu,
                    settings.slots, checksum(ini), scan_window(ini),
                    symmetric_memory_size(ini));
            }

        public:
            parcelport(util::runtime_configuration const& ini,
                threads::policies::callback_notifier const& notifier)
              : base_type(
                    ini, notifier, [&](std::size_t num_pes, std::size_t my_pe) {
                        return create_mailboxes(ini, num_pes, my_pe);
                    })
            {
                mailboxes_.transport().set_progress_interval(
                    static_cast<std::uint32_t>(
                        get_setting(ini, "progress_interval", 16)));
                mailboxes_.transport().set_remote_delivery(
                    get_setting(ini, "remote_delivery", 0) != 0);
            }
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
               // mailbox_transport::default_symmetric_memory_size).
               "symmetric_memory_size = 268435456\n"
               // Seconds of zero page activity at shutdown before the empty wait
               // aborts and remaining in-flight transfers are dropped.  An
               // empty that keeps transferring pages waits as long as it needs;
               // only a genuine stall terminates early.
               "stop_timeout = 30\n"
               // Milliseconds without a completed send until stopping the
               // parcelport gives up on the parcels not sent yet (0: never).
               "flush_timeout = 30000\n"
               // checksum over received pages, off: OpenSHMEM delivers a page
               // completely before the counter that publishes it, the headers
               // are checked anyway. Turn it on to look for a damaged page; it
               // must be identical on every PE.
               "checksum = 0\n"
               // Compare mtu, slots and checksum across all PEs at startup.
               "uniform_check = 1\n"
               // Max source PEs probed per receive-scan pass (0 = all).
               // Bounds the per-pass remote round-trip cost at large n.
               "scan_window = 8\n"
               // 1: the HPX worker threads progress the transport from their
               // background work (default), N>1: worker threads 0..N-1 only,
               // 0: dedicated io drivers instead (io_pool_size of them).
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
               // Number of io drivers with worker_progress = 0.  The base
               // parcelport reads hpx.parcel.<pp>.io_pool_size (default 2).
               "io_pool_size = 2\n";
    }
};

HPX_REGISTER_PARCELPORT(
    hpx::parcelset::policies::openshmem::parcelport, openshmem)

#endif
