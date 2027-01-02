//  Copyright (c) 2023-2026 Christopher Taylor
//  Copyright (c) 2019-2021 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <algorithm>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_GASNET)
#include <hpx/modules/command_line_handling.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/gasnet_base.hpp>
#include <hpx/modules/parcelport_mailbox.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/plugin.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/util.hpp>
#include <hpx/parcelport_gasnet/locality.hpp>
#include <hpx/parcelport_gasnet/mailbox_policy.hpp>
#include <hpx/parcelport_gasnet/mailbox_transport.hpp>
#include <hpx/plugin_factories/parcelport_factory.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::parcelset {

    namespace policies::gasnet {
        class HPX_EXPORT parcelport;
    }    // namespace policies::gasnet

    template <>
    struct connection_handler_traits<policies::gasnet::parcelport>
      : policies::mailbox::connection_traits<policies::gasnet::mailbox_policy>
    {
        static constexpr char const* pool_name() noexcept
        {
            return "parcel-pool-gasnet";
        }

        static constexpr char const* pool_name_postfix() noexcept
        {
            return "-gasnet";
        }
    };

    namespace policies::gasnet {

        class HPX_EXPORT parcelport
          : public mailbox::parcelport_base<parcelport, mailbox_policy>
        {
            using base_type =
                mailbox::parcelport_base<parcelport, mailbox_policy>;

            // Page size.  0 (the default) selects it automatically: as large
            // as 1 MiB (fewer active messages / region events per byte), but
            // shrunk as the job grows so that the registered rx+tx rings
            // (npes * slots * mtu * 2) stay within ~256 MiB.  The result
            // depends only on npes and slots, so it is identical on every PE,
            // as the wire protocol requires.  A configured value overrides.
            static std::size_t mtu(util::runtime_configuration const& ini,
                std::size_t num_pes, std::size_t slots)
            {
                std::size_t const mtu =
                    util::gasnet_environment::mtu(ini, num_pes, slots);
                if (mtu <= mailbox::header_size)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "hpx::parcelset::policies::gasnet::parcelport",
                        "hpx.parcel.gasnet.mtu must be larger than the page "
                        "header ({} bytes, is {})",
                        mailbox::header_size, mtu);
                }
                return mtu;
            }

            // In-flight chunks per (sender,receiver) pair.  Must be
            // identical on every PE (the rx ring modulo is part of the wire
            // protocol), same caveat as mtu.
            static std::size_t slots(util::runtime_configuration const& ini)
            {
                return util::gasnet_environment::slots(ini);
            }

            static mailbox_array create_mailboxes(
                util::runtime_configuration const& ini, std::size_t num_pes,
                std::size_t my_pe)
            {
                // a parcelport that is compiled in but not selected for this
                // run (another one is) has no GASNet segment to carve from, and
                // its settings don't matter
                if (!util::gasnet_environment::enabled())
                {
                    return mailbox_array();
                }

                // gasnet_environment::init() has checked the settings before
                // those given for a single locality (--hpx:N:ini) were applied.
                // Check them again, all localities have to give up together:
                // the others would wait in do_run() for one that fails here.
                util::gasnet_environment::check_settings(ini);

                std::size_t const num_slots = slots(ini);
                return mailbox_array(num_pes, my_pe,
                    mtu(ini, num_pes, num_slots), num_slots, checksum(ini),
                    scan_window(ini));
            }

        public:
            parcelport(util::runtime_configuration const& ini,
                threads::policies::callback_notifier const& notifier)
              : base_type(ini, notifier,
                    [&](std::size_t num_pes, std::size_t my_pe) {
                        return create_mailboxes(ini, num_pes, my_pe);
                    })
              , uniform_check_(uniform_check(ini))
            {
                receiver_.set_poll_interval(static_cast<std::uint32_t>(
                    get_setting(ini, "progress_interval", 1)));
            }

            // Every PE must run the same wire-protocol parameters (mtu, slots,
            // checksum): the rx-ring modulo, the page geometry and the
            // checksum agreement are all part of the wire format, so a
            // mismatch corrupts transfers silently.  Each PE publishes a
            // fingerprint of the trio into its own word of the collective
            // scratch region carved out of the registered segments, then reads
            // every PE's fingerprint and aborts loudly on any mismatch.
            // Called from do_run() while the transport is still
            // single-threaded and no parcel traffic exists.
            //
            // The publish is routed through GASNet as a self-RMA put rather
            // than a plain local store: GASNet's memory model only guarantees
            // that an RMA read of a peer's segment observes the peer's writes
            // which that peer has flushed to the fabric, and an actual RMA
            // operation is the unambiguous way to make GASNet flush it.  The
            // subsequent team barrier then synchronizes every PE's publish
            // (barriers order RMA operations, this one included), so the
            // remote gets below are guaranteed to observe every completed
            // publish.
            void check_protocol_config_uniformity() const
            {
                std::size_t const mtu = mailboxes_.mtu();
                std::size_t const slots = mailboxes_.slots();
                std::uint32_t const hash =
                    (static_cast<std::uint32_t>(mtu) * 31u +
                        static_cast<std::uint32_t>(slots)) *
                        31u +
                    (mailboxes_.checksum_enabled() ? 1u : 0u);

                auto* const words =
                    reinterpret_cast<std::uint32_t*>(mailboxes_.scratch());

                // Publish my fingerprint into my own scratch word via GASNet
                // (self-RMA).  mailbox_array's constructor zeroed the whole
                // carve, so before this put the word reads as 0 on every peer.
                void* const my_word =
                    mailboxes_.transport().remote_ptr(my_pe_, &words[my_pe_]);
                util::gasnet_environment::put_uint32(
                    static_cast<int>(my_pe_), my_word, hash);

                // All publishes are now RMA operations; this barrier makes
                // each one performed at its target before any peer returns.
                util::gasnet_environment::barrier();

                bool mismatch = false;
                for (std::size_t pe = 0; pe < num_pes_; ++pe)
                {
                    std::uint32_t other_hash = 0;
                    if (pe == my_pe_)
                    {
                        // Own word: the blocking self-put above implies local
                        // completion, so a plain load sees it.
                        other_hash = words[pe];
                    }
                    else
                    {
                        // Remote fetch of peer pe's fingerprint.  A plain
                        // local load of words[pe] would read OUR OWN element
                        // (there is no symmetric shared memory, only RMA), so
                        // the cross-PE comparison has to be an actual get.
                        void* const remote_word =
                            mailboxes_.transport().remote_ptr(pe, &words[pe]);
                        util::gasnet_environment::get(static_cast<int>(pe),
                            &other_hash, remote_word, sizeof(other_hash));
                    }
                    if (other_hash != hash)
                    {
                        mismatch = true;
                    }
                }

                if (mismatch)
                {
                    // All PEs converge on the same mismatch, so every PE
                    // aborts here: no single-PE hang.
                    std::cerr << "gasnet: PE " << my_pe_
                              << ": wire-protocol parameter mismatch across "
                                 "PEs (mtu="
                              << mtu << " slots=" << slots << " checksum="
                              << (mailboxes_.checksum_enabled() ? 1 : 0)
                              << " fingerprint=0x" << std::hex << hash
                              << std::dec
                              << ").  This PE must be launched "
                                 "with the same hpx.parcel.gasnet.mtu, "
                                 "hpx.parcel.gasnet.slots and "
                                 "hpx.parcel.gasnet.checksum values as "
                                 "every other PE.\n";
                    std::abort();
                }
            }

            bool do_run()
            {
                // Collective rendezvous: every PE must have attached its
                // registered segment, built the remote-segment base table
                // (gasnet_environment::init) and zeroed its mailbox carve
                // (mailbox_transport::allocate) before any parcel traffic is
                // allowed to start.
                util::gasnet_environment::barrier();

                // Every PE must run the same wire-protocol parameters; a
                // mismatch corrupts transfers silently.  Disable only via
                // hpx.parcel.gasnet.uniform_check=0 (not recommended).
                if (uniform_check_)
                {
                    check_protocol_config_uniformity();
                }
                return base_type::do_run();
            }

        private:
            bool uniform_check_;
        };
    }    // namespace policies::gasnet
}    // namespace hpx::parcelset

#include <hpx/config/warnings_suffix.hpp>

template <>
struct hpx::traits::plugin_config_data<
    hpx::parcelset::policies::gasnet::parcelport>
{
    static constexpr char const* priority() noexcept
    {
        return "100";
    }

    static void init(int* argc, char*** argv, util::command_line_handling& cfg)
    {
        util::gasnet_environment::init(argc, argv, cfg.rtcfg_);

        // another parcelport (or this one being disabled) leaves the
        // gasnet runtime uninitialised; do not query it then
        if (!util::gasnet_environment::enabled())
            return;

        // Zero-copy chunks travel in the same page stream as the serialized
        // data (see sender_connection::prepare()).
        cfg.num_localities_ =
            static_cast<std::size_t>(util::gasnet_environment::size());
        cfg.node_ = static_cast<std::size_t>(util::gasnet_environment::rank());
    }

    static constexpr void init(hpx::resource::partitioner&) noexcept {}

    static void destroy() noexcept
    {
        util::gasnet_environment::finalize();
    }

    static constexpr char const* call() noexcept
    {
        // The io pool is sized freely: GASNet-EX teams are always
        // thread-multiple, so every io driver drives progress on its own
        // arena (a disjoint range of source PEs) and the base parcelport
        // default io_pool_size applies (no clamp to one driver is needed).
        return "mtu = "
               "${HPX_HAVE_PARCELPORT_GASNET_MTU:0}\n"
               // In-flight chunks per (sender,receiver) pair; raises
               // registered tx/rx memory linearly, so keep it small for
               // very large runs and increase it for high-latency links.
               "slots = ${HPX_HAVE_PARCELPORT_GASNET_SLOTS:8}\n"
               // Seconds of zero page activity at shutdown before the empty
               // wait aborts and remaining in-flight transfers are dropped.
               // An empty that keeps transferring pages waits as long as it
               // needs; only a genuine stall terminates early.
               "stop_timeout = 30\n"
               // Milliseconds without a completed send until stopping the
               // parcelport gives up on the parcels not sent yet (0: never).
               "flush_timeout = 30000\n"
               // 1: the HPX worker threads progress the transport from their
               // background work (default), N>1: worker threads 0..N-1 only,
               // 0: dedicated io drivers instead (io_pool_size of them).
               "worker_progress = 1\n"
               // Number of io drivers with worker_progress = 0.
               "io_pool_size = 2\n"
               // 1: send a parcel right away if nothing is being sent to its
               // destination, otherwise queue it and send the queued parcels
               // together once the destination is free (default); 0: queue
               // all parcels.
               "sendimm = 1\n"
               // AM poll every Nth receive pass (1 = every pass)
               "progress_interval = 1\n"
               // checksum over received pages, off: GASNet delivers a page
               // completely before the counter that publishes it, the headers
               // are checked anyway. Turn it on to look for a damaged page; it
               // must be identical on every PE.
               "checksum = 0\n"
               // Cross-PE wire-protocol uniformity check at startup, enforced by
               // default: identical mtu/slots/checksum on every PE are part
               // of the wire format, and a mismatch corrupts transfers
               // silently (aborts on mismatch).  Set to 0 only to skip it.
               "uniform_check = 1\n"
               // Max source PEs probed per receive-scan pass (0 = all).
               // Each probe is a single local load in the GASNet port; the
               // window bounds the per-pass loop length at large n.
               "scan_window = 8\n";
    }
};

HPX_REGISTER_PARCELPORT(hpx::parcelset::policies::gasnet::parcelport, gasnet)

#endif
