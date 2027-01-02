//  Copyright (c) 2023-2026 Christopher Taylor
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/config_registry.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/gasnet_base.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/modules/util.hpp>

#include <asio/ip/host_name.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
#if (defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_GASNET)) ||   \
    defined(HPX_HAVE_MODULE_GASNET_BASE)
namespace hpx::util {

    // the GASNet library, for hpx::complete_version()
    namespace {

        std::string gasnet_library_version()
        {
            return "GASNET_VERSION:" +
                std::to_string(GASNET_RELEASE_VERSION_MAJOR) + ':' +
                std::to_string(GASNET_RELEASE_VERSION_MINOR) + ':' +
                std::to_string(GASNET_RELEASE_VERSION_PATCH) + '-' +
                "GASNET_CONDUIT:" + GASNET_CONDUIT_NAME_STR;
        }

        config_registry::add_library_version_helper register_gasnet_version{
            {"GASNET", &gasnet_library_version}};
    }    // namespace
}    // namespace hpx::util
#endif

namespace hpx::util {

    bool gasnet_environment::check_gasnet_environment(
        util::runtime_configuration const& cfg)
    {
#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_MODULE_GASNET_BASE)
        // a local runtime doesn't use any parcelport
        if (cfg.mode_ == hpx::runtime_mode::local)
        {
            return false;
        }

        // The gasnet parcelport is used only if it is enabled
        // (hpx.parcel.gasnet.enable=1) and no other parcelport bootstraps
        // the job (hpx.parcel.bootstrap unset or gasnet): otherwise every
        // process of a run with another parcelport would start a GASNet job
        // of its own. The parcelport's default configuration enables all
        // parcelports, so the setting alone doesn't tell.
        if (!get_entry_as(cfg, "hpx.parcel.gasnet.enable", false))
        {
            LBT_(info) << "GASNET support not enabled via configuration "
                          "settings\n";
            return false;
        }
        if (std::string const bootstrap =
                cfg.get_entry("hpx.parcel.bootstrap", "");
            !bootstrap.empty() && bootstrap != "gasnet")
        {
            LBT_(info) << "GASNET support not enabled, the job is "
                          "bootstrapped by the "
                       << bootstrap << " parcelport\n";
            return false;
        }

        return true;
#else
        return false;
#endif
    }

    namespace {

        // Unlike get_entry_as(), this doesn't replace a value that is not a
        // number by the default.
        std::size_t get_size_setting(runtime_configuration const& cfg,
            std::string const& key, std::size_t const dflt)
        {
            std::string const entry = cfg.get_entry(key, "");
            if (entry.empty())
            {
                return dflt;
            }
            try
            {
                return from_string<std::size_t>(entry);
            }
            catch (bad_lexical_cast const&)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "hpx::util::gasnet_environment",
                    "{} must be a number (is '{}')", key, entry);
            }
        }
    }    // namespace

    std::size_t gasnet_environment::slots(runtime_configuration const& cfg)
    {
        std::size_t const configured = get_size_setting(
            cfg, "hpx.parcel.gasnet.slots", default_slots_per_dst);
        if (configured == 0)
        {
            return 1;
        }
        // the ring slot of a page is its 32-bit counter modulo slots, which
        // stays consistent across the counter's wrap only for a power of two
        if (!std::has_single_bit(configured))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::util::gasnet_environment::slots",
                "hpx.parcel.gasnet.slots must be a power of two (is {})",
                configured);
        }
        return configured;
    }

    // Page size: hpx.parcel.gasnet.mtu if given, otherwise the largest power
    // of two (64 KiB to 1 MiB) that keeps the tx and rx rings of all peers
    // within a 256 MiB budget.  Must be identical on every PE.
    std::size_t gasnet_environment::mtu(runtime_configuration const& cfg,
        std::size_t num_pes, std::size_t slots)
    {
        std::size_t const configured =
            get_size_setting(cfg, "hpx.parcel.gasnet.mtu", 0);

        constexpr std::size_t budget = std::size_t(256) << 20;
        constexpr std::size_t max_mtu = std::size_t(1) << 20;
        constexpr std::size_t min_auto_mtu = std::size_t(64) << 10;

        // symmetric_bytes() must not overflow (nor the product below); half
        // of the address space leaves ample room for the rows besides the
        // pages. Pages larger than min_auto_mtu are selected below only if
        // they fit into the budget.
        if ((configured != 0 ? configured : min_auto_mtu) >
            (std::numeric_limits<std::size_t>::max)() / 4 / num_pes / slots)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::util::gasnet_environment::mtu",
                "hpx.parcel.gasnet.slots ({}) and hpx.parcel.gasnet.mtu ({}) "
                "are too large",
                slots, configured);
        }

        // nor must the credit matrices, they take at most another quarter of
        // the address space
        if (num_pes > (std::numeric_limits<std::size_t>::max)() / 4 /
                (2 * sizeof(std::uint32_t)) / num_pes)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::util::gasnet_environment::mtu",
                "the GASNet parcelport can't address the memory needed for {} "
                "localities",
                num_pes);
        }

        if (configured != 0)
        {
            // a multiple of 64 keeps the pages aligned to cache lines
            if (configured < min_mtu || configured % 64 != 0)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "hpx::util::gasnet_environment::mtu",
                    "hpx.parcel.gasnet.mtu must be 0 or a multiple of 64 that "
                    "is at least {} (is {})",
                    min_mtu, configured);
            }
            return configured;
        }

        std::size_t const denom =
            (std::max) (std::size_t(1), num_pes * slots * 2);
        std::size_t const m = (std::min) (max_mtu, budget / denom);
        std::size_t p = min_auto_mtu;
        while (p * 2 <= m)
        {
            p *= 2;
        }
        return p;
    }

    std::size_t gasnet_environment::check_settings(
        runtime_configuration const& cfg)
    {
        std::size_t const num_pes = static_cast<std::size_t>(size());
        std::size_t needed = 0;
        std::exception_ptr error;
        try
        {
            std::size_t const slots_per_dst = slots(cfg);
            needed = symmetric_bytes(
                num_pes, slots_per_dst, mtu(cfg, num_pes, slots_per_dst));

            // the segment of the first runtime can't be enlarged
            if (has_called_init_ && needed > segment_size_)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "hpx::util::gasnet_environment",
                    "hpx.parcel.gasnet.mtu and hpx.parcel.gasnet.slots need {} "
                    "bytes, this process has attached {} bytes only",
                    needed, segment_size_);
            }
            if (!has_called_init_ && needed > max_local_segment_size_)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "hpx::util::gasnet_environment",
                    "hpx.parcel.gasnet.mtu and hpx.parcel.gasnet.slots need {} "
                    "bytes, GASNet allows for {} bytes only",
                    needed, max_local_segment_size_);
            }
        }
        catch (...)
        {
            error = std::current_exception();
        }

        // The settings may be invalid on some of the localities only. The
        // others would wait for those in the next collective operation, thus
        // all localities have to agree on giving up (gasnet_exit() may wait
        // for the other localities as well).
        std::uint32_t const invalid = error ? 1 : 0;
        std::uint32_t any_invalid = 0;
        gex_Event_Wait(gex_Coll_ReduceToAllNB(tm_, &any_invalid, &invalid,
            GEX_DT_U32, sizeof(invalid), 1, GEX_OP_MAX, nullptr, nullptr, 0));

        if (error)
        {
            std::rethrow_exception(error);
        }
        if (any_invalid != 0)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::util::gasnet_environment",
                "hpx.parcel.gasnet.mtu or hpx.parcel.gasnet.slots are "
                "invalid on another locality");
        }
        return needed;
    }

    gasnet_environment::mutex_type gasnet_environment::mtx_{};

    bool gasnet_environment::enabled_ = false;
    bool gasnet_environment::has_called_init_ = false;

    gex_Client_t gasnet_environment::client_ = GEX_CLIENT_INVALID;
    gex_EP_t gasnet_environment::ep_ = GEX_EP_INVALID;
    gex_TM_t gasnet_environment::tm_ = GEX_TM_INVALID;
    gex_Segment_t gasnet_environment::segment_ = GEX_SEGMENT_INVALID;
    void* gasnet_environment::segment_addr_ = nullptr;
    std::size_t gasnet_environment::segment_size_ = 0;
    std::vector<void*> gasnet_environment::remote_segment_addrs_;
    std::size_t gasnet_environment::max_local_segment_size_ = 0;

    void gasnet_environment::init(
        int* argc, char*** argv, util::runtime_configuration& cfg)
    {
        scoped_lock l(mtx_);

        // called twice for each runtime, the first call has selected this
        // parcelport already (see below)
        if (enabled_ && cfg.has_entry("hpx.parcel.gasnet.rank"))
        {
            return;
        }

        // An earlier runtime of this process may have used GASNet: whether
        // this one does depends on its own configuration. GASNet itself
        // stays initialized until the process ends.
        enabled_ = check_gasnet_environment(cfg);
        if (!enabled_)
        {
            cfg.add_entry("hpx.parcel.gasnet.enable", "0");
            return;
        }

        cfg.add_entry("hpx.parcel.bootstrap", "gasnet");

        if (!has_called_init_)
        {
            // gex_Client_Init() can be called once only
            if (client_ != GEX_CLIENT_INVALID)
            {
                cfg.add_entry("hpx.parcel.gasnet.enable", "0");
                enabled_ = false;
                throw std::runtime_error(
                    "gasnet_environment::init: an earlier attempt to "
                    "initialize GASNet in this process has failed");
            }

            // Create the GASNet-EX client, primordial endpoint and team.  This
            // is collective over the whole job and carries an implicit barrier.
            // The optional GEX_FLAG_USES_GASNET1 legacy support is deliberately
            // NOT requested: we only need gex_* calls plus the restricted-context
            // helpers gasnet_exit() and gasnet_getMaxLocalSegmentSize(), which
            // are available without it.
            //
            // AMMPI's default network depth (4 outstanding messages per peer)
            // starves the page pipeline; 64 is ~1.7x faster on all-to-all
            // traffic.  An explicit GASNET_NETWORKDEPTH always wins.
            ::setenv("GASNET_NETWORKDEPTH", "64", 0);

            if (gex_Client_Init(&client_, &ep_, &tm_, "HPX", argc, argv, 0) !=
                GASNET_OK)
            {
                // explicitly disable gasnet if not run by a GASNet job launcher
                cfg.add_entry("hpx.parcel.gasnet.enable", "0");
                enabled_ = false;

                throw std::runtime_error(
                    "gasnet_environment::init: gex_Client_Init failed (is the "
                    "application launched under a GASNet job launcher such as "
                    "gasnetrun_*?)");
            }

            // The parcelport issues GASNet-EX calls concurrently from the parcels
            // io driver strands, which requires a thread-multiple (PAR/PARSYNC)
            // build of GASNet.  QueryMaxThreads() reports the number of threads
            // that may call the GASNet API inside this process (1 in a SEQ build),
            // so refuse to run under a single-threaded build, where concurrent
            // io-driver RMA would be undefined behavior.
            std::uint64_t const max_threads = gex_System_QueryMaxThreads();
            if (max_threads < 2)
            {
                cfg.add_entry("hpx.parcel.gasnet.enable", "0");
                enabled_ = false;
                throw std::runtime_error(
                    "gasnet_environment::init: GASNet build does not support "
                    "thread-multiple mode (gex_System_QueryMaxThreads() == " +
                    std::to_string(max_threads) +
                    "); a PAR gex build is required");
            }

            // Size of the single registered segment this locality attaches.  The
            // parcelport mailbox carves its tx/rx pools and credit matrices out
            // of the first bytes of this segment.  Attaching the largest segment
            // the runtime permits would pin almost all physical memory of a big
            // node, so attach only what the mailbox needs (it reports a clear
            // error if that exceeds what the runtime permits).
            max_local_segment_size_ =
                static_cast<std::size_t>(gasnet_getMaxLocalSegmentSize());
            if (max_local_segment_size_ == 0)
            {
                // Some conduits may conservatively disallow segment attachment.
                cfg.add_entry("hpx.parcel.gasnet.enable", "0");
                enabled_ = false;
                throw std::runtime_error(
                    "gasnet_environment::init: no usable registered segment "
                    "(gasnet_getMaxLocalSegmentSize() == 0); the gasnet "
                    "parcelport requires a registered segment for RMA");
            }
        }

        std::size_t const needed = check_settings(cfg);

        if (!has_called_init_)
        {
            // gex_Segment_Attach() wants a whole number of pages
            std::size_t const page = static_cast<std::size_t>(GASNET_PAGESIZE);
            std::size_t const attach_size = (std::min) (max_local_segment_size_,
                (needed + page - 1) / page * page);

            // Collective attach of our (zero-initialized by the runtime, but we
            // still zero the mailbox carve later) segment, bound to the
            // primordial endpoint.  Implicit barrier on return.
            if (gex_Segment_Attach(&segment_, tm_, attach_size) != GASNET_OK)
            {
                cfg.add_entry("hpx.parcel.gasnet.enable", "0");
                enabled_ = false;
                throw std::runtime_error(
                    "gasnet_environment::init: gex_Segment_Attach failed");
            }
            HPX_ASSERT(segment_ != GEX_SEGMENT_INVALID);

            segment_addr_ = gex_Segment_QueryAddr(segment_);
            segment_size_ =
                static_cast<std::size_t>(gex_Segment_QuerySize(segment_));
            HPX_ASSERT(segment_addr_ != nullptr);
            HPX_ASSERT(segment_size_ >= attach_size);

            // Discover the base address of every peer's segment in that peer's
            // own address space.  After the collective attach every primordial
            // segment is implicitly 'published', so the non-blocking query below
            // succeeds for every rank.  Each query event is waited before the
            // next query re-uses its OUT arguments.
            std::size_t const npes = static_cast<std::size_t>(size());
            remote_segment_addrs_.clear();
            remote_segment_addrs_.reserve(npes);
            for (std::size_t r = 0; r < npes; ++r)
            {
                void* owneraddr = nullptr;
                void* localaddr = nullptr;
                std::uintptr_t len = 0;
                gex_Event_t const ev =
                    gex_EP_QueryBoundSegmentNB(tm_, static_cast<gex_Rank_t>(r),
                        &owneraddr, &localaddr, &len, 0);
                gex_Event_Wait(ev);
                if (gex_Event_Test(ev) != GASNET_OK || owneraddr == nullptr)
                {
                    throw std::runtime_error(
                        std::string(
                            "gasnet_environment::init: "
                            "gex_EP_QueryBoundSegmentNB failed for rank ") +
                        std::to_string(r) + " (result " +
                        std::to_string(gex_Event_Test(ev)) + ")");
                }
                remote_segment_addrs_.push_back(owneraddr);
            }

            // Make sure every PE has finished attaching its segment, discovered
            // the peer addresses and zeroed its carve before any parcel traffic
            // is allowed to start (the parcelport re-uses this barrier in
            // do_run()).
            barrier();

            has_called_init_ = true;
        }

        cfg.set_num_localities(static_cast<std::uint32_t>(size()));

        int const this_rank = rank();
        if (this_rank == 0)
        {
            cfg.mode_ = hpx::runtime_mode::console;
        }
        else
        {
            cfg.mode_ = hpx::runtime_mode::worker;
        }

        cfg.add_entry("hpx.parcel.gasnet.rank", std::to_string(this_rank));
        cfg.add_entry("hpx.parcel.gasnet.processorname", get_processor_name());
    }

    void gasnet_environment::finalize() noexcept
    {
        // finalize() also runs from the process exit handlers; a failing
        // init() may exit() while still holding mtx_ on this thread, and
        // blocking on it here would hang the rank instead of letting the job
        // abort.  If init is still in progress there is nothing to finalize.
        scoped_lock l(mtx_, std::try_to_lock);
        if (!l.owns_lock())
        {
            return;
        }

        if (has_called_init_)
        {
            has_called_init_ = false;

            // GASNet-EX in specification v0.19 has no gex_Client_Close();
            // gasnet_exit() is the standard (restricted-context) termination
            // call: it tears down the job, joining any progress threads.
            // Only one client per process, and this module owns it.
#if defined(GASNET_CONDUIT_IBV)
            // ibv-conduit registers its own at-exit handler, which (when it
            // runs first, as it does after our atexit registration) takes
            // the one-shot exit path and returns; a second gasnet_exit()
            // from here would then spin forever waiting for the first
            // caller to finish.  The handler performs the coordinated
            // job shutdown, so there is nothing left to do.
#else
            gasnet_exit(0);
#endif
            remote_segment_addrs_.clear();
        }
    }

    bool gasnet_environment::enabled() noexcept
    {
        return enabled_;
    }

    bool gasnet_environment::has_called_init() noexcept
    {
        return has_called_init_;
    }

    int gasnet_environment::rank() noexcept
    {
        if (client_ == GEX_CLIENT_INVALID)
        {
            return -1;
        }
        return static_cast<int>(gex_System_QueryJobRank());
    }

    int gasnet_environment::size() noexcept
    {
        if (client_ == GEX_CLIENT_INVALID)
        {
            return -1;
        }
        return static_cast<int>(gex_System_QueryJobSize());
    }

    // The name of the host: localities on the same host share its cores
    // (see runtime_distributed::assign_cores), so it must not be unique per
    // rank.
    std::string gasnet_environment::get_processor_name()
    {
        return asio::ip::host_name();
    }

    gex_Client_t gasnet_environment::client() noexcept
    {
        return client_;
    }

    gex_EP_t gasnet_environment::ep() noexcept
    {
        return ep_;
    }

    gex_TM_t gasnet_environment::tm() noexcept
    {
        return tm_;
    }

    gex_Segment_t gasnet_environment::segment() noexcept
    {
        return segment_;
    }

    void* gasnet_environment::segment_addr() noexcept
    {
        return segment_addr_;
    }

    std::size_t gasnet_environment::segment_size() noexcept
    {
        return segment_size_;
    }

    std::size_t gasnet_environment::max_local_segment_size() noexcept
    {
        return max_local_segment_size_;
    }

    void* gasnet_environment::remote_segment_addr(int rank) noexcept
    {
        if (rank < 0 || rank >= static_cast<int>(remote_segment_addrs_.size()))
        {
            return nullptr;
        }
        return remote_segment_addrs_[static_cast<std::size_t>(rank)];
    }

    void gasnet_environment::barrier() noexcept
    {
        gex_Event_t const ev = gex_Coll_BarrierNB(tm_, 0);
        gex_Event_Wait(ev);
        HPX_ASSERT(gex_Event_Test(ev) == GASNET_OK);
    }

    void gasnet_environment::put(
        int rank, void* raddr, void const* laddr, std::size_t nbytes)
    {
        HPX_ASSERT(tm_ != GEX_TM_INVALID);
        gex_RMA_PutBlocking(tm_, static_cast<gex_Rank_t>(rank), raddr,
            const_cast<void*>(laddr), nbytes, 0);
    }

    void gasnet_environment::get(
        int rank, void* laddr, void const* raddr, std::size_t nbytes)
    {
        HPX_ASSERT(tm_ != GEX_TM_INVALID);
        gex_RMA_GetBlocking(tm_, laddr, static_cast<gex_Rank_t>(rank),
            const_cast<void*>(raddr), nbytes, 0);
    }

    gex_Event_t gasnet_environment::put_batch_nb(int rank, std::size_t n,
        void* const* raddr, void const* const* laddr, std::size_t const* nbytes)
    {
        HPX_ASSERT(tm_ != GEX_TM_INVALID);

        gex_NBI_BeginAccessRegion(0);
        for (std::size_t i = 0; i < n; ++i)
        {
            gex_RMA_PutNBI(tm_, static_cast<gex_Rank_t>(rank), raddr[i],
                const_cast<void*>(laddr[i]), nbytes[i], GEX_EVENT_DEFER, 0);
        }
        return gex_NBI_EndAccessRegion(0);
    }

    gex_Event_t gasnet_environment::put_batch_and_credit_nb(int rank,
        std::size_t n, void* const* raddr, void const* const* laddr,
        std::size_t const* nbytes, void* credit_raddr, void const* credit_laddr)
    {
        HPX_ASSERT(tm_ != GEX_TM_INVALID);

        gex_NBI_BeginAccessRegion(0);
        for (std::size_t i = 0; i < n; ++i)
        {
            gex_RMA_PutNBI(tm_, static_cast<gex_Rank_t>(rank), raddr[i],
                const_cast<void*>(laddr[i]), nbytes[i], GEX_EVENT_DEFER, 0);
        }
        // the credit word goes last; on the smp conduit the puts are local
        // memcpy's, so a release fence keeps the credit behind the data on
        // weakly ordered hosts
        hpx::atomic_thread_fence(std::memory_order_release);
        gex_RMA_PutNBI(tm_, static_cast<gex_Rank_t>(rank), credit_raddr,
            const_cast<void*>(credit_laddr), sizeof(std::uint32_t),
            GEX_EVENT_DEFER, 0);

        return gex_NBI_EndAccessRegion(0);
    }

    gex_Event_t gasnet_environment::put_uint32_nb(
        int rank, void* raddr, void const* laddr)
    {
        HPX_ASSERT(tm_ != GEX_TM_INVALID);

        gex_NBI_BeginAccessRegion(0);
        gex_RMA_PutNBI(tm_, static_cast<gex_Rank_t>(rank), raddr,
            const_cast<void*>(laddr), sizeof(std::uint32_t), GEX_EVENT_DEFER,
            0);
        return gex_NBI_EndAccessRegion(0);
    }

    void gasnet_environment::put_uint32(
        int rank, void* raddr, std::uint32_t value)
    {
        HPX_ASSERT(tm_ != GEX_TM_INVALID);

        std::uint32_t const tmp = value;
        gex_RMA_PutBlocking(tm_, static_cast<gex_Rank_t>(rank), raddr,
            const_cast<std::uint32_t*>(&tmp), sizeof(tmp), 0);
    }

    bool gasnet_environment::poll_event(gex_Event_t ev) noexcept
    {
        HPX_ASSERT(ev != nullptr);
        return gex_Event_Test(ev) == GASNET_OK;
    }

    void gasnet_environment::poll() noexcept
    {
        gasnet_AMPoll();
    }

}    // namespace hpx::util
