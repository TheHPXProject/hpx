//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_SHM)
#include <hpx/modules/command_line_handling.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/parcelport_mailbox.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/plugin.hpp>
#include <hpx/modules/plugin_factories.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/parcelport_shm/locality.hpp>
#include <hpx/parcelport_shm/mailbox_transport.hpp>
#include <hpx/parcelport_shm/node_segments.hpp>

#include <bit>
#include <cstddef>

#include <hpx/config/warnings_prefix.hpp>

// Connects the localities of an application that run on one node through
// shared memory. Another parcelport (TCP) has to start the application, and
// connects the localities on other nodes.
namespace hpx::parcelset {

    namespace policies::shm {
        class parcelport;
    }    // namespace policies::shm

    template <>
    struct connection_handler_traits<policies::shm::parcelport>
      : policies::mailbox::connection_traits<policies::shm::mailbox_policy>
    {
        static constexpr char const* pool_name() noexcept
        {
            return "parcel-pool-shm";
        }
        static constexpr char const* pool_name_postfix() noexcept
        {
            return "-shm";
        }
    };

    namespace policies::shm {

        class parcelport
          : public mailbox::parcelport_base<parcelport, mailbox_policy>
        {
            using base_type =
                mailbox::parcelport_base<parcelport, mailbox_policy>;
            using mailbox_array = mailbox_policy::mailbox_type;

            // The page size and the number of pages in flight for each pair
            // of localities, the same for all of them (see
            // node_segments::connect).
            static std::size_t mtu(util::runtime_configuration const& ini)
            {
                auto const mtu =
                    get_setting(ini, "mtu", static_cast<std::size_t>(65536));
                if (mtu <= mailbox::header_size)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "hpx::parcelset::policies::shm::parcelport",
                        "hpx.parcel.shm.mtu must be larger than the page "
                        "header ({} bytes, is {})",
                        mailbox::header_size, mtu);
                }
                return mtu;
            }

            static std::size_t slots(util::runtime_configuration const& ini)
            {
                auto const slots =
                    get_setting(ini, "slots", static_cast<std::size_t>(8));
                if (!std::has_single_bit(slots))
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "hpx::parcelset::policies::shm::parcelport",
                        "hpx.parcel.shm.slots must be a power of two, is {}",
                        slots);
                }
                return slots;
            }

            static mailbox_array create_mailboxes(
                util::runtime_configuration const& ini, std::size_t num_pes,
                std::size_t my_pe)
            {
                // a parcelport that is compiled in but not used in this run
                // has no slot
                if (!node_segments::enabled())
                {
                    return mailbox_array();
                }
                bool const with_checksum = checksum(ini);
                return mailbox_array(num_pes, my_pe, mtu(ini), slots(ini),
                    with_checksum, scan_window(ini), with_checksum);
            }

        public:
            parcelport(util::runtime_configuration const& ini,
                threads::policies::callback_notifier const& notifier)
              : base_type(
                    ini, notifier, [&](std::size_t num_pes, std::size_t my_pe) {
                        return create_mailboxes(ini, num_pes, my_pe);
                    })
            {
            }

            // A locality on another node has a slot of its own there, in a
            // directory of its own: it is never reached through this
            // parcelport, whatever its slot and generation.
            bool can_connect(parcelset::locality const& l,
                bool const use_alternative_parcelport) override
            {
                return l.get<locality_type>().node() == this_node() &&
                    base_type::can_connect(l, use_alternative_parcelport);
            }

            // The slot of a locality says nothing about whether it is the
            // AGAS locality: the one that runs AGAS may have any slot, or run
            // on another node. So only that locality itself names it here;
            // the others learn where it is when they register.
            parcelset::locality agas_locality(
                util::runtime_configuration const& ini) const override
            {
                if (ini.get_agas_service_mode() ==
                    agas::service_mode::bootstrap)
                {
                    return run_locality(my_pe_);
                }
                return parcelset::locality(locality_type());
            }
        };
    }    // namespace policies::shm
}    // namespace hpx::parcelset

#include <hpx/config/warnings_suffix.hpp>

template <>
struct hpx::traits::plugin_config_data<
    hpx::parcelset::policies::shm::parcelport>
{
    static constexpr char const* priority() noexcept
    {
        // preferred over TCP, also with the 1000 that hpxrun.py gives to it
        return "1001";
    }

    static void init(int*, char***, util::command_line_handling& cfg)
    {
        hpx::parcelset::policies::shm::node_segments::init(cfg.rtcfg_);
    }
    static constexpr void init(hpx::resource::partitioner&) noexcept {}

    // when the parcelport's factory is destroyed, after the runtime stopped
    static void destroy() noexcept
    {
        hpx::parcelset::policies::shm::node_segments::finalize();
    }

    static constexpr char const* call() noexcept
    {
        return
            // The number of slots in the directory of an application on a
            // node: how many of its localities may run there at the same
            // time. The same for all of them.
            "peers = ${HPX_PARCELPORT_SHM_PEERS:16}\n"
            // tells the applications on a node apart, empty: hpx.agas.address
            // and hpx.agas.port, which all localities of an application share
            "key = ${HPX_PARCELPORT_SHM_KEY:}\n"
            // the size of a page and the number of pages in flight for each
            // pair of localities, the same for all of them
            "mtu = 65536\n"
            "slots = 8\n"
            // milliseconds the control thread sleeps between its steps
            "control_period = 10\n"
            // seconds a locality that starts waits for the others to answer
            "connect_timeout = 60\n"
            // 0: don't test the pages that arrive, for measurements only
            "checksum = ${HPX_PARCELPORT_SHM_CHECKSUM:1}\n"
            // 1: the worker threads progress the transport from their
            // background work, 0: the io threads of the parcelport do
            "worker_progress = 1\n"
            "sendimm = 1\n"
            "stop_timeout = 30\n"
            "scan_window = 8\n";
    }
};

HPX_REGISTER_PARCELPORT(hpx::parcelset::policies::shm::parcelport, shm)

#endif
