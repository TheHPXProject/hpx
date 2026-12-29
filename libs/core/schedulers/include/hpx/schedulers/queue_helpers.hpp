////////////////////////////////////////////////////////////////////////////////
//  Copyright (c) 2017-2018 John Biddiscombe
//  Copyright (c) 2007-2022 Hartmut Kaiser
//  Copyright (c)      2011 Bryce Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/schedulers/deadlock_detection.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <type_traits>
#include <utility>
#include <vector>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::threads::policies::detail {

    HPX_CXX_CORE_EXPORT template <typename GetDistance>
    std::vector<std::size_t> get_numa_stealing_domains(numa_sensitive_mode mode,
        std::size_t current_domain, std::size_t num_domains,
        bool is_boundary_worker, GetDistance&& get_distance)
    {
        if (mode == numa_sensitive_mode::strict ||
            (mode == numa_sensitive_mode::boundary && !is_boundary_worker))
        {
            return {};
        }

        std::vector<std::pair<std::size_t, std::size_t>> distances;
        distances.reserve(num_domains > 0 ? num_domains - 1 : 0);
        for (std::size_t domain = 0; domain != num_domains; ++domain)
        {
            if (domain != current_domain)
            {
                distances.emplace_back(
                    get_distance(current_domain, domain), domain);
            }
        }
        std::sort(distances.begin(), distances.end());

        std::vector<std::size_t> domains;
        domains.reserve(distances.size());
        for (auto const& [distance, domain] : distances)
        {
            if (mode == numa_sensitive_mode::boundary &&
                distance != distances.front().first)
            {
                break;
            }
            domains.push_back(domain);
        }
        return domains;
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename IsWorkerActive>
    std::size_t select_numa_worker(
        std::vector<std::size_t> const& domain_workers, std::size_t start,
        IsWorkerActive&& is_active) noexcept(std::is_nothrow_invocable_r_v<bool,
        IsWorkerActive&, std::size_t>)
    {
        std::size_t const num_workers = domain_workers.size();
        for (std::size_t i = 0; i != num_workers; ++i)
        {
            std::size_t const worker =
                domain_workers[(start + i) % num_workers];
            if (is_active(worker))
            {
                return worker;
            }
        }
        return static_cast<std::size_t>(-1);
    }

    HPX_CXX_CORE_EXPORT inline std::size_t select_numa_worker(
        std::vector<std::size_t> const& domain_workers,
        std::size_t start) noexcept
    {
        return select_numa_worker(
            domain_workers, start, [](std::size_t) noexcept { return true; });
    }

    HPX_CXX_CORE_EXPORT struct numa_domain_routing
    {
        std::vector<std::vector<std::size_t>> domain_workers;
        std::unique_ptr<util::cache_aligned_data<std::atomic<std::size_t>>[]>
            counters;
        std::once_flag once;
    };

    HPX_CXX_CORE_EXPORT template <typename IsWorkerActive>
    std::size_t select_numa_domain_worker(numa_domain_routing& routing,
        std::int16_t const hint,
        IsWorkerActive&& is_active) noexcept(std::is_nothrow_invocable_r_v<bool,
        IsWorkerActive&, std::size_t>)
    {
        if (hint < 0 || routing.domain_workers.empty())
        {
            return static_cast<std::size_t>(-1);
        }

        std::size_t const domain =
            static_cast<std::size_t>(hint) % routing.domain_workers.size();
        auto const& workers = routing.domain_workers[domain];
        if (workers.empty())
        {
            return static_cast<std::size_t>(-1);
        }

        std::size_t const start = routing.counters[domain].data_.fetch_add(
                                      1, std::memory_order_relaxed) %
            workers.size();
        std::size_t const worker = select_numa_worker(
            workers, start, HPX_FORWARD(IsWorkerActive, is_active));
        return worker != static_cast<std::size_t>(-1) ? worker : workers[start];
    }

    HPX_CXX_CORE_EXPORT inline std::size_t select_numa_domain_worker(
        numa_domain_routing& routing, std::int16_t const hint) noexcept
    {
        return select_numa_domain_worker(
            routing, hint, [](std::size_t) noexcept { return true; });
    }

    HPX_CXX_CORE_EXPORT template <typename LocalToGlobal>
    void init_numa_domain_routing(numa_domain_routing& routing,
        std::size_t num_queues, detail::affinity_data const& affinity_data,
        LocalToGlobal&& local_to_global)
    {
        std::call_once(routing.once, [&] {
            auto const& topo = create_topology();
            std::size_t num_nodes = topo.get_number_of_numa_nodes();
            if (num_nodes == 0)
            {
                num_nodes = 1;
            }
            routing.domain_workers.resize(num_nodes);
            routing.counters = std::make_unique<
                util::cache_aligned_data<std::atomic<std::size_t>>[]>(
                num_nodes);
            for (std::size_t i = 0; i != num_queues; ++i)
            {
                std::size_t const num_pu =
                    affinity_data.get_pu_num(local_to_global(i));
                std::size_t const domain =
                    static_cast<std::size_t>(topo.get_numa_node_number(num_pu));
                if (domain < num_nodes)
                {
                    routing.domain_workers[domain].push_back(i);
                }
            }
        });
    }

    ///////////////////////////////////////////////////////////////////////////
    // debug helper function, logs all suspended threads this returns true
    // if all threads in the map are currently suspended
    template <typename Map>
    bool dump_suspended_threads([[maybe_unused]] std::size_t num_thread,
        [[maybe_unused]] Map& tm,
        [[maybe_unused]] std::int64_t& idle_loop_count,
        [[maybe_unused]] bool running)
    {
#if !defined(HPX_HAVE_THREAD_MINIMAL_DEADLOCK_DETECTION)
        return false;
#else
        if (!get_minimal_deadlock_detection_enabled())
            return false;

        // attempt to output possibly deadlocked threads occasionally only
        if (HPX_LIKELY((idle_loop_count++ % HPX_IDLE_LOOP_COUNT_MAX) != 0))
            return false;

        bool result = false;
        bool collect_suspended = true;

        bool logged_headline = false;
        typename Map::const_iterator end = tm.end();
        for (typename Map::const_iterator it = tm.begin(); it != end; ++it)
        {
            threads::thread_data const* thrd = get_thread_id_data(*it);
            threads::thread_schedule_state const state =
                thrd->get_state().state();
            threads::thread_schedule_state const marked_state =
                thrd->get_marked_state();

            if (state != marked_state)
            {
                // log each thread only once
                if (!logged_headline)
                {
                    if (running)
                    {
                        LTM_(warning).format("Listing suspended threads "
                                             "while queue ({}) is empty:",
                            num_thread);
                    }
                    else
                    {
                        LHPX_CONSOLE_(hpx::util::logging::level::warning)
                            .format("  [TM] Listing suspended threads "
                                    "while queue ({}) is empty:\n",
                                num_thread);
                    }
                    logged_headline = true;
                }

                if (running)
                {
                    LTM_(warning)
                        .format("queue({}): {}({:08x}.{:02x}/{:08x})",
                            num_thread, get_thread_state_name(state), *it,
                            thrd->get_thread_phase(), thrd->get_component_id())
#ifdef HPX_HAVE_THREAD_PARENT_REFERENCE
                        .format(" P{:08x}", thrd->get_parent_thread_id())
#endif
                        .format(": {}: {}", thrd->get_description(),
                            thrd->get_lco_description());
                }
                else
                {
                    LHPX_CONSOLE_(hpx::util::logging::level::warning)
                        .format("queue({}): {}({:08x}.{:02x}/{:08x})",
                            num_thread, get_thread_state_name(state), *it,
                            thrd->get_thread_phase(), thrd->get_component_id())
#ifdef HPX_HAVE_THREAD_PARENT_REFERENCE
                        .format(" P{:08x}", thrd->get_parent_thread_id())
#endif
                        .format(": {}: {}", thrd->get_description(),
                            thrd->get_lco_description());
                }
                thrd->set_marked_state(state);

                // result should be true if we found only suspended threads
                if (collect_suspended)
                {
                    switch (state)
                    {
                    case threads::thread_schedule_state::suspended:
                        result = true;    // at least one is suspended
                        break;

                    case threads::thread_schedule_state::pending:
                        [[fallthrough]];
                    case threads::thread_schedule_state::active:
                        // one is active, no deadlock (yet)
                        result = false;
                        collect_suspended = false;
                        break;

                    default:
                        // If the thread is terminated we don't care too
                        // much anymore.
                        break;
                    }
                }
            }
        }
        return result;
#endif
    }
}    // namespace hpx::threads::policies::detail
