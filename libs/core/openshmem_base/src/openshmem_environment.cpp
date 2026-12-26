//  Copyright (c) 2026 Christopher Taylor
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_OPENSHMEM)
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/string_util.hpp>
#include <hpx/modules/util.hpp>
#include <hpx/openshmem_base/openshmem_environment.hpp>

#include <asio/ip/host_name.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

namespace hpx::util {

    namespace detail {

        // Whether a parcel is sent with OpenSHMEM if its destination has all of
        // the enabled parcelports. Every parcelport of this build has a section
        // with its priority.
        bool has_highest_priority(runtime_configuration const& cfg)
        {
            section const* parcelports = cfg.get_section("hpx.parcel");
            if (parcelports == nullptr)
            {
                return false;
            }

            int const priority =
                get_entry_as<int>(cfg, "hpx.parcel.openshmem.priority", 0);
            for (auto const& [name, settings] : parcelports->get_sections())
            {
                if (name == "openshmem" || !settings.has_entry("priority"))
                {
                    continue;
                }
                if (get_entry_as<int>(settings, "enable", 0) != 0 &&
                    get_entry_as<int>(settings, "priority", 0) >= priority)
                {
                    return false;
                }
            }
            return true;
        }

        // The launchers of OpenSHMEM jobs are those of MPI jobs, or set the
        // same variables.
        bool started_by_launcher(runtime_configuration const& cfg)
        {
            std::string const variables = cfg.get_entry(
                "hpx.parcel.openshmem.env",
                "OMPI_COMM_WORLD_SIZE,PMIX_RANK,PMI_RANK,MV2_COMM_WORLD_RANK,"
                "ALPS_APP_PE,PALS_NODEID");

            hpx::string_util::char_separator const sep(";,: ");
            hpx::string_util::tokenizer const tokens(variables, sep);
            return std::any_of(
                tokens.begin(), tokens.end(), [](std::string const& name) {
                    return std::getenv(name.c_str()) != nullptr;
                });
        }
    }    // namespace detail

    openshmem_environment::mutex_type openshmem_environment::mtx_{};

    bool openshmem_environment::enabled_ = false;
    bool openshmem_environment::has_called_init_ = false;
    int openshmem_environment::provided_thread_level_ = SHMEM_THREAD_SINGLE;

    bool openshmem_environment::check_openshmem_environment(
        runtime_configuration const& cfg)
    {
        // a local runtime doesn't use any parcelport
        if (cfg.mode_ == hpx::runtime_mode::local ||
            !hpx::util::get_entry_as<bool>(
                cfg, "hpx.parcel.openshmem.enable", false))
        {
            return false;
        }

        if (bootstraps_localities(cfg))
        {
            return true;
        }

        // Another parcelport bootstraps the job. OpenSHMEM can still connect
        // those localities that are PEs of one OpenSHMEM job. The default
        // configuration enables all parcelports, so that setting alone doesn't
        // tell: use OpenSHMEM only if it would be preferred over all others,
        // and if a launcher has started this process. Otherwise every process
        // of a run with another parcelport would start an OpenSHMEM job of its
        // own, which also initializes MPI.
        return detail::has_highest_priority(cfg) &&
            detail::started_by_launcher(cfg);
    }

    bool openshmem_environment::bootstraps_localities(
        runtime_configuration const& cfg)
    {
        std::string const bootstrap = cfg.get_entry("hpx.parcel.bootstrap", "");
        return bootstrap.empty() || bootstrap == "openshmem";
    }

    void openshmem_environment::init(int*, char***, runtime_configuration& cfg)
    {
        // Guard the mutated statics the same way finalize() does, so a
        // re-entrant or concurrent init() cannot race the backend state.
        scoped_lock l(mtx_);

        // called twice for each runtime, the first call has selected this
        // parcelport already (see below)
        if (enabled_ && cfg.has_entry("hpx.parcel.openshmem.rank"))
        {
            return;
        }

        // An earlier runtime of this process may have used OpenSHMEM: whether
        // this one does depends on its own configuration. OpenSHMEM itself
        // stays initialized until the process ends.
        enabled_ = check_openshmem_environment(cfg);
        if (!enabled_)
        {
            cfg.add_entry("hpx.parcel.openshmem.enable", "0");
            return;
        }

        if (!has_called_init_)
        {
            int provided = 0;
            int ret = shmem_init_thread(SHMEM_THREAD_MULTIPLE, &provided);
            if (ret != 0)
            {
                enabled_ = false;
                throw std::runtime_error("Failed to initialize OpenSHMEM");
            }

            // The worker threads take turns in calling OpenSHMEM at least, which
            // SHMEM_THREAD_FUNNELED and SHMEM_THREAD_SINGLE don't allow.
            if (provided != SHMEM_THREAD_MULTIPLE &&
                provided != SHMEM_THREAD_SERIALIZED)
            {
                enabled_ = false;
                shmem_finalize();
                throw std::runtime_error(
                    "OpenSHMEM does not support SHMEM_THREAD_SERIALIZED");
            }

            provided_thread_level_ = provided;

            if (provided != SHMEM_THREAD_MULTIPLE)
            {
                std::cerr << "Warning: OpenSHMEM did not provide "
                             "SHMEM_THREAD_MULTIPLE. "
                          << "Provided level: " << provided << std::endl;
            }

            has_called_init_ = true;
        }

        if (provided_thread_level_ != SHMEM_THREAD_MULTIPLE)
        {
            // Without SHMEM_THREAD_MULTIPLE all shmem_* calls must come from
            // a single thread, so the openshmem io pool collapses to one.
            cfg.add_entry("hpx.parcel.openshmem.io_pool_size", "1");
        }

        int const this_rank = rank();

        // As a secondary parcelport OpenSHMEM may connect only some of the
        // localities. Their number and roles come from the parcelport that
        // bootstraps them, and the rank may differ from the locality id.
        if (bootstraps_localities(cfg))
        {
            cfg.set_num_localities(static_cast<std::uint32_t>(shmem_n_pes()));
            cfg.mode_ = this_rank == 0 ? hpx::runtime_mode::console :
                                         hpx::runtime_mode::worker;
        }

        cfg.add_entry("hpx.parcel.openshmem.rank", std::to_string(this_rank));
        cfg.add_entry(
            "hpx.parcel.openshmem.processorname", get_processor_name());
    }

    void openshmem_environment::finalize() noexcept
    {
        // finalize() also runs from the process exit handlers.  If
        // shmem_init_thread() fails, OpenSHMEM aborts the process from inside
        // init(), which still holds mtx_ on this very thread; blocking on the
        // lock here would hang the rank forever (while its peers wait for it
        // in the init collective) instead of letting the job abort.  If init
        // is still in progress there is nothing to finalize.
        scoped_lock l(mtx_, std::try_to_lock);
        if (!l.owns_lock())
        {
            return;
        }

        if (has_called_init_)
        {
            has_called_init_ = false;
            shmem_finalize();
        }
    }

    bool openshmem_environment::enabled() noexcept
    {
        return enabled_;
    }

    bool openshmem_environment::has_called_init() noexcept
    {
        return has_called_init_;
    }

    int openshmem_environment::rank() noexcept
    {
        return shmem_my_pe();
    }

    int openshmem_environment::size() noexcept
    {
        return shmem_n_pes();
    }

    int openshmem_environment::provided_thread_level() noexcept
    {
        return provided_thread_level_;
    }

    bool openshmem_environment::thread_multiple() noexcept
    {
        return provided_thread_level_ >= SHMEM_THREAD_MULTIPLE;
    }

    // The name of the host: localities on the same host share its cores
    // (see runtime_distributed::assign_cores), so it must not be unique per
    // PE.
    std::string openshmem_environment::get_processor_name()
    {
        return asio::ip::host_name();
    }
}    // namespace hpx::util

#endif
