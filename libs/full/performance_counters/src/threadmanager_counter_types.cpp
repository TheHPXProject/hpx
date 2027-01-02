//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c)      2011 Bryce Lelbach, Katelyn Kufahl
//  Copyright (c) 2008-2009 Chirag Dekate, Anshul Tandon
//  Copyright (c) 2015 Patricia Grubel
//  Copyright (c) 2017 Shoshana Jakobovits
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/runtime_local.hpp>
#ifdef HPX_HAVE_THREAD_QUEUE_WAITTIME
#include <hpx/modules/schedulers.hpp>
#endif
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/threadmanager.hpp>

#include <hpx/performance_counters/counter_creators.hpp>
#include <hpx/performance_counters/counters.hpp>
#include <hpx/performance_counters/manage_counter_type.hpp>
#include <hpx/performance_counters/threadmanager_counter_types.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace hpx::performance_counters::detail {

    using threadmanager_counter_func = std::int64_t (threads::threadmanager::*)(
        bool reset) const;
    using threadpool_counter_func = std::int64_t (threads::thread_pool_base::*)(
        std::size_t num_thread, bool reset);

    naming::gid_type locality_pool_thread_counter_creator(
        threads::threadmanager* tm, threadmanager_counter_func total_func,
        threadpool_counter_func pool_func, counter_info const& info,
        error_code& ec);

#ifdef HPX_HAVE_THREAD_QUEUE_WAITTIME
    naming::gid_type queue_wait_time_counter_creator(threads::threadmanager* tm,
        threadmanager_counter_func total_func,
        threadpool_counter_func pool_func, counter_info const& info,
        error_code& ec)
    {
        naming::gid_type gid = locality_pool_thread_counter_creator(
            tm, total_func, pool_func, info, ec);

        if (!ec)
        {
            threads::policies::set_maintain_queue_wait_times_enabled(true);
        }
        return gid;
    }
#endif

    naming::gid_type locality_pool_thread_counter_creator(
        threads::threadmanager* tm, threadmanager_counter_func total_func,
        threadpool_counter_func pool_func, counter_info const& info,
        error_code& ec)
    {
        // verify the validity of the counter instance name
        counter_path_elements paths;
        get_counter_path_elements(info.fullname_, paths, ec);
        if (ec)
        {
            return naming::invalid_gid;
        }

        if (paths.parentinstance_is_basename_)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "queue_length_counter_creator",
                "invalid counter instance parent name: {}",
                paths.parentinstancename_);
            return naming::invalid_gid;
        }

        threads::thread_pool_base& pool = tm->default_pool();
        if (paths.instancename_ == "total" && paths.instanceindex_ == -1)
        {
            // overall counter
            using detail::create_raw_counter;
            hpx::function<std::int64_t(bool)> f =
                hpx::bind_front(total_func, tm);
            return create_raw_counter(info, HPX_MOVE(f), ec);
        }
        else if (paths.instancename_ == "pool")
        {
            if (auto const index =
                    static_cast<std::size_t>(paths.instanceindex_);
                paths.instanceindex_ >= 0 &&
                index < hpx::resource::get_num_thread_pools())
            {
                // specific for given pool counter
                threads::thread_pool_base& pool_instance =
                    hpx::resource::get_thread_pool(index);

                // -1 stands for the whole pool; a worker the pool doesn't
                // have would index past its queues
                if (paths.subinstanceindex_ < -1 ||
                    (paths.subinstanceindex_ >= 0 &&
                        static_cast<std::size_t>(paths.subinstanceindex_) >=
                            pool_instance.get_os_thread_count()))
                {
                    HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                        "locality_pool_thread_counter_creator",
                        "invalid worker thread of pool {}: {}",
                        pool_instance.get_pool_name(), info.fullname_);
                    return naming::invalid_gid;
                }

                using detail::create_raw_counter;
                hpx::function<std::int64_t(bool)> f =
                    hpx::bind_front(pool_func, &pool_instance,
                        static_cast<std::size_t>(paths.subinstanceindex_));
                return create_raw_counter(info, HPX_MOVE(f), ec);
            }
        }
        else if (paths.instancename_ == "worker-thread" &&
            paths.instanceindex_ >= 0 &&
            static_cast<std::size_t>(paths.instanceindex_) <
                pool.get_os_thread_count())
        {
            // specific counter from default
            using detail::create_raw_counter;
            hpx::function<std::int64_t(bool)> f = hpx::bind_front(pool_func,
                &pool, static_cast<std::size_t>(paths.instanceindex_));
            return create_raw_counter(info, HPX_MOVE(f), ec);
        }

        HPX_THROWS_IF(ec, hpx::error::bad_parameter,
            "locality_pool_thread_counter_creator",
            "invalid counter instance name: {}", paths.instancename_);
        return naming::invalid_gid;
    }

    ///////////////////////////////////////////////////////////////////////////
    // The counters a scheduler with a tuner keeps (see
    // scheduler_tuning_counters), nullptr if the pool's scheduler doesn't
    // count.
    threads::policies::scheduler_tuning_counters const* get_tuning_counters(
        threads::thread_pool_base const& pool) noexcept
    {
        auto const* scheduler = pool.get_scheduler();
        return scheduler != nullptr ? scheduler->get_tuning_counters() :
                                      nullptr;
    }

    // Does the scheduler of the pool with the given index count?
    bool pool_has_tuning_counters(std::size_t const index)
    {
        return get_tuning_counters(hpx::resource::get_thread_pool(index)) !=
            nullptr;
    }

    // Does the scheduler of any pool count?
    bool any_pool_has_tuning_counters()
    {
        std::size_t const num_pools = hpx::resource::get_num_thread_pools();
        for (std::size_t i = 0; i != num_pools; ++i)
        {
            if (pool_has_tuning_counters(i))
            {
                return true;
            }
        }
        return false;
    }

    // The current value of a counter of one worker of a pool, or of all of
    // its workers and the threads outside of the pool (worker == -1). The
    // counters are those the tuner reads, so they are 32 bits wide, wrap
    // around and are not reset.
    std::int64_t get_scheduler_tuning_counter(
        threads::policies::scheduler_tuning_counters const* counters,
        threads::policies::scheduler_counter const c, std::size_t const worker,
        bool /* reset */)
    {
        if (worker != static_cast<std::size_t>(-1))
        {
            return counters->get(worker, c);
        }

        std::int64_t value = counters->get(
            threads::policies::scheduler_tuning_counters::external, c);
        for (std::size_t i = 0; i != counters->num_workers(); ++i)
        {
            value += counters->get(i, c);
        }
        return value;
    }

    // The values of a step counter (see scheduler_step_counter), one per
    // step of the idle backoff, of one worker of a pool or of all of its
    // workers (worker == -1; threads outside the pool don't back off).
    std::vector<std::int64_t> get_scheduler_tuning_counter(
        threads::policies::scheduler_tuning_counters const* counters,
        threads::policies::scheduler_step_counter const c,
        std::size_t const worker, bool /* reset */)
    {
        using threads::policies::scheduler_tuning_counters;
        std::vector<std::int64_t> values(scheduler_tuning_counters::steps, 0);
        for (std::size_t step = 0; step != values.size(); ++step)
        {
            if (worker != static_cast<std::size_t>(-1))
            {
                values[step] = counters->get_step(worker, c, step);
                continue;
            }
            for (std::size_t i = 0; i != counters->num_workers(); ++i)
            {
                values[step] += counters->get_step(i, c, step);
            }
        }
        return values;
    }

    // the sum over all pools whose scheduler counts
    std::int64_t get_scheduler_tuning_counter_total(
        threads::policies::scheduler_counter const c, bool reset)
    {
        std::int64_t value = 0;
        std::size_t const num_pools = hpx::resource::get_num_thread_pools();
        for (std::size_t i = 0; i != num_pools; ++i)
        {
            if (auto const* counters =
                    get_tuning_counters(hpx::resource::get_thread_pool(i)))
            {
                value += get_scheduler_tuning_counter(
                    counters, c, static_cast<std::size_t>(-1), reset);
            }
        }
        return value;
    }

    std::vector<std::int64_t> get_scheduler_tuning_counter_total(
        threads::policies::scheduler_step_counter const c, bool reset)
    {
        std::vector<std::int64_t> values(
            threads::policies::scheduler_tuning_counters::steps, 0);
        std::size_t const num_pools = hpx::resource::get_num_thread_pools();
        for (std::size_t i = 0; i != num_pools; ++i)
        {
            if (auto const* counters =
                    get_tuning_counters(hpx::resource::get_thread_pool(i)))
            {
                auto const pool_values = get_scheduler_tuning_counter(
                    counters, c, static_cast<std::size_t>(-1), reset);
                for (std::size_t step = 0; step != values.size(); ++step)
                {
                    values[step] += pool_values[step];
                }
            }
        }
        return values;
    }

    // what a counter of the given kind returns: a number for a counter, an
    // array (one value per step) for a step counter
    template <typename Counter>
    using scheduler_tuning_counter_value = std::conditional_t<
        std::is_same_v<Counter, threads::policies::scheduler_step_counter>,
        std::vector<std::int64_t>, std::int64_t>;

    // a counter of the given worker of the given pool (worker == -1: of the
    // pool), if the pool's scheduler counts
    template <typename Counter>
    naming::gid_type scheduler_tuning_pool_counter_creator(
        threads::thread_pool_base const& pool, Counter const c,
        std::int64_t const worker, counter_info const& info, error_code& ec)
    {
        auto const* counters = get_tuning_counters(pool);
        if (counters == nullptr)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "scheduler_tuning_counter_creator",
                "the scheduler of pool {} has no tuning counters: {}",
                pool.get_pool_name(), info.fullname_);
            return naming::invalid_gid;
        }

        if (worker < -1 ||
            (worker >= 0 &&
                static_cast<std::size_t>(worker) >= counters->num_workers()))
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "scheduler_tuning_counter_creator",
                "invalid worker thread of pool {}: {}", pool.get_pool_name(),
                info.fullname_);
            return naming::invalid_gid;
        }

        hpx::function<scheduler_tuning_counter_value<Counter>(bool)> f =
            [counters, c, w = static_cast<std::size_t>(worker)](
                bool const reset) {
                return get_scheduler_tuning_counter(counters, c, w, reset);
            };
        return detail::create_raw_counter(info, HPX_MOVE(f), ec);
    }

    template <typename Counter>
    naming::gid_type scheduler_tuning_counter_creator(
        threads::threadmanager* tm, Counter const c, counter_info const& info,
        error_code& ec)
    {
        // verify the validity of the counter instance name
        counter_path_elements paths;
        get_counter_path_elements(info.fullname_, paths, ec);
        if (ec)
        {
            return naming::invalid_gid;
        }

        if (paths.parentinstance_is_basename_)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "scheduler_tuning_counter_creator",
                "invalid counter instance parent name: {}",
                paths.parentinstancename_);
            return naming::invalid_gid;
        }

        if (paths.instancename_ == "total" && paths.instanceindex_ == -1)
        {
            // overall counter
            hpx::function<scheduler_tuning_counter_value<Counter>(bool)> f =
                [c](bool const reset) {
                    return get_scheduler_tuning_counter_total(c, reset);
                };
            return detail::create_raw_counter(info, HPX_MOVE(f), ec);
        }

        if (paths.instancename_ == "pool" && paths.instanceindex_ >= 0 &&
            static_cast<std::size_t>(paths.instanceindex_) <
                hpx::resource::get_num_thread_pools())
        {
            // counter for the given pool, or one of its workers (the
            // discovery passes the wildcard worker-thread#* as it is)
            if (!paths.subinstancename_.empty() &&
                paths.subinstancename_ != "worker-thread" &&
                paths.subinstancename_ != "worker-thread#*")
            {
                HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                    "scheduler_tuning_counter_creator",
                    "invalid counter subinstance name: {}",
                    paths.subinstancename_);
                return naming::invalid_gid;
            }
            return scheduler_tuning_pool_counter_creator(
                hpx::resource::get_thread_pool(
                    static_cast<std::size_t>(paths.instanceindex_)),
                c, paths.subinstanceindex_, info, ec);
        }

        if (paths.instancename_ == "worker-thread" && paths.instanceindex_ >= 0)
        {
            // counter for the given worker of the default pool
            return scheduler_tuning_pool_counter_creator(
                tm->default_pool(), c, paths.instanceindex_, info, ec);
        }

        HPX_THROWS_IF(ec, hpx::error::bad_parameter,
            "scheduler_tuning_counter_creator",
            "invalid counter instance name: {}", paths.instancename_);
        return naming::invalid_gid;
    }

    // The tunable settings of a scheduler with a tuner (see
    // scheduler_tuning_parameters), nullptr if the pool's scheduler has none.
    threads::policies::scheduler_tuning_parameters const*
    find_tuning_parameters(threads::thread_pool_base const& pool) noexcept
    {
        auto const* scheduler = pool.get_scheduler();
        return scheduler != nullptr ? scheduler->find_tuning_parameters() :
                                      nullptr;
    }

    // The name of the counter of a setting: the name of its configuration
    // entry without "hpx.", with '-' in place of '_' and '.', for instance
    // min-idle-backoff-time for hpx.min_idle_backoff_time.
    std::string get_tuning_setting_counter_name(std::string_view entry)
    {
        if (entry.starts_with("hpx."))
        {
            entry.remove_prefix(4);
        }
        std::string name(entry);
        std::ranges::replace(name, '_', '-');
        std::ranges::replace(name, '.', '-');
        return name;
    }

    // The value of a setting for a worker, as a double.
    double get_tuning_setting_value(
        threads::policies::scheduler_tuning_parameters const& parameters,
        std::size_t const worker, std::size_t const id) noexcept
    {
        using threads::policies::tuning_parameter_type;
        if (parameters.info(id).type == tuning_parameter_type::real)
        {
            return static_cast<double>(parameters.get<float>(worker, id));
        }
        return static_cast<double>(parameters.get<std::uint32_t>(worker, id));
    }

    // The current value of a setting of one worker of a pool, or of the
    // pool (worker == -1): the value that holds for the whole pool, or the
    // mean over its workers if each worker has a value of its own. Rounded
    // to an integer.
    std::int64_t get_scheduler_tuning_setting(
        threads::policies::scheduler_tuning_parameters const* parameters,
        std::size_t const id, std::size_t const worker, bool /* reset */)
    {
        if (worker != static_cast<std::size_t>(-1))
        {
            return std::llround(
                get_tuning_setting_value(*parameters, worker, id));
        }

        std::size_t const num_workers = parameters->num_workers();
        if (!parameters->info(id).per_worker || num_workers == 0)
        {
            return std::llround(get_tuning_setting_value(*parameters, 0, id));
        }

        double sum = 0.0;
        for (std::size_t i = 0; i != num_workers; ++i)
        {
            sum += get_tuning_setting_value(*parameters, i, id);
        }
        return std::llround(sum / static_cast<double>(num_workers));
    }

    // a setting of the given worker of the given pool (worker == -1: of the
    // pool), if the pool's scheduler has it
    naming::gid_type scheduler_tuning_pool_setting_creator(
        threads::thread_pool_base const& pool, std::string const& entry,
        std::int64_t const worker, counter_info const& info, error_code& ec)
    {
        auto const* parameters = find_tuning_parameters(pool);
        std::size_t const id = parameters != nullptr ?
            parameters->find(entry) :
            threads::policies::scheduler_tuning_parameters::npos;
        if (id == threads::policies::scheduler_tuning_parameters::npos)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "scheduler_tuning_setting_creator",
                "the scheduler of pool {} has no setting {}: {}",
                pool.get_pool_name(), entry, info.fullname_);
            return naming::invalid_gid;
        }

        if (worker < -1 ||
            (worker >= 0 &&
                static_cast<std::size_t>(worker) >= parameters->num_workers()))
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "scheduler_tuning_setting_creator",
                "invalid worker thread of pool {}: {}", pool.get_pool_name(),
                info.fullname_);
            return naming::invalid_gid;
        }

        hpx::function<std::int64_t(bool)> f =
            hpx::bind_front(&get_scheduler_tuning_setting, parameters, id,
                static_cast<std::size_t>(worker));
        return detail::create_raw_counter(info, HPX_MOVE(f), ec);
    }

    // the settings exist for a pool and its workers, there is no total
    naming::gid_type scheduler_tuning_setting_creator(
        threads::threadmanager* tm, std::string const& entry,
        counter_info const& info, error_code& ec)
    {
        // verify the validity of the counter instance name
        counter_path_elements paths;
        get_counter_path_elements(info.fullname_, paths, ec);
        if (ec)
        {
            return naming::invalid_gid;
        }

        if (paths.parentinstance_is_basename_)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "scheduler_tuning_setting_creator",
                "invalid counter instance parent name: {}",
                paths.parentinstancename_);
            return naming::invalid_gid;
        }

        if (paths.instancename_ == "pool" && paths.instanceindex_ >= 0 &&
            static_cast<std::size_t>(paths.instanceindex_) <
                hpx::resource::get_num_thread_pools())
        {
            // setting of the given pool, or of one of its workers
            return scheduler_tuning_pool_setting_creator(
                hpx::resource::get_thread_pool(
                    static_cast<std::size_t>(paths.instanceindex_)),
                entry, paths.subinstanceindex_, info, ec);
        }

        if (paths.instancename_ == "worker-thread" && paths.instanceindex_ >= 0)
        {
            // setting of the given worker of the default pool
            return scheduler_tuning_pool_setting_creator(
                tm->default_pool(), entry, paths.instanceindex_, info, ec);
        }

        HPX_THROWS_IF(ec, hpx::error::bad_parameter,
            "scheduler_tuning_setting_creator",
            "invalid counter instance name: {}", paths.instancename_);
        return naming::invalid_gid;
    }

    // whether the scheduler of the given pool has the given setting
    bool pool_has_tuning_setting(
        std::size_t const index, std::string const& entry)
    {
        auto const* parameters =
            find_tuning_parameters(hpx::resource::get_thread_pool(index));
        return parameters != nullptr &&
            parameters->find(entry) !=
            threads::policies::scheduler_tuning_parameters::npos;
    }

    // Like locality_pool_thread_counter_discoverer, but only for the pools
    // the counter exists for (has_counter): pool#* would be expanded to all
    // pools. The counters have a total for the locality if with_total is
    // given.
    bool scheduler_tuning_discoverer(
        hpx::function<bool(std::size_t)> const& has_counter,
        bool const with_total, counter_info const& info,
        discover_counter_func const& f, discover_counters_mode mode,
        error_code& ec)
    {
        counter_info i = info;

        // compose the counter name templates
        counter_path_elements p;
        counter_status status =
            get_counter_path_elements(info.fullname_, p, ec);
        if (!status_is_valid(status))
        {
            return false;
        }

        if (mode == discover_counters_mode::minimal ||
            p.parentinstancename_.empty() || p.instancename_.empty())
        {
            if (p.parentinstancename_.empty())
            {
                p.parentinstancename_ = "locality#*";
                p.parentinstanceindex_ = -1;
            }

            if (with_total)
            {
                p.instancename_ = "total";
                p.instanceindex_ = -1;
                p.subinstancename_.clear();
                p.subinstanceindex_ = -1;

                status = get_counter_name(p, i.fullname_, ec);
                if (!status_is_valid(status) || !f(i, ec) || ec)
                {
                    return false;
                }
            }

            std::size_t const num_pools = hpx::resource::get_num_thread_pools();
            for (std::size_t pool = 0; pool != num_pools; ++pool)
            {
                if (!has_counter(pool))
                {
                    continue;
                }

                // the pool, and each of its workers
                p.instancename_ = "pool";
                p.instanceindex_ = static_cast<std::int64_t>(pool);
                p.subinstancename_.clear();
                p.subinstanceindex_ = -1;

                status = get_counter_name(p, i.fullname_, ec);
                if (!status_is_valid(status) || !f(i, ec) || ec)
                {
                    return false;
                }

                p.subinstancename_ = "worker-thread#*";

                status = get_counter_name(p, i.fullname_, ec);
                if (!status_is_valid(status) || !f(i, ec) || ec)
                {
                    return false;
                }
            }
        }
        else if (p.instancename_ == "pool#*")
        {
            // pool#* stands for the pools whose scheduler counts: the
            // registry would expand it to all pools
            std::size_t const num_pools = hpx::resource::get_num_thread_pools();
            for (std::size_t pool = 0; pool != num_pools; ++pool)
            {
                if (!has_counter(pool))
                {
                    continue;
                }

                p.instancename_ = "pool";
                p.instanceindex_ = static_cast<std::int64_t>(pool);

                status = get_counter_name(p, i.fullname_, ec);
                if (!status_is_valid(status) || !f(i, ec) || ec)
                {
                    return false;
                }
            }
        }
        else if (!f(i, ec) || ec)
        {
            return false;
        }

        if (&ec != &throws)
        {
            ec = make_success_code();
        }
        return true;
    }

    // the counters of the pools whose scheduler counts
    bool scheduler_tuning_counter_discoverer(counter_info const& info,
        discover_counter_func const& f, discover_counters_mode mode,
        error_code& ec)
    {
        return scheduler_tuning_discoverer(
            &pool_has_tuning_counters, true, info, f, mode, ec);
    }

    // a setting, of the pools whose scheduler has it
    bool scheduler_tuning_setting_discoverer(std::string const& entry,
        counter_info const& info, discover_counter_func const& f,
        discover_counters_mode mode, error_code& ec)
    {
        return scheduler_tuning_discoverer(
            [&entry](std::size_t const pool) {
                return pool_has_tuning_setting(pool, entry);
            },
            false, info, f, mode, ec);
    }

    // scheduler utilization counter creation function
    naming::gid_type scheduler_utilization_counter_creator(
        threads::threadmanager const* tm, counter_info const& info,
        error_code& ec)
    {
        // verify the validity of the counter instance name
        counter_path_elements paths;
        get_counter_path_elements(info.fullname_, paths, ec);
        if (ec)
        {
            return naming::invalid_gid;
        }
        // /scheduler{locality#%d/total}/utilization/instantaneous
        // /scheduler{locality#%d/pool#%s/total}/utilization/instantaneous
        if (paths.parentinstance_is_basename_)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "scheduler_utilization_creator",
                "invalid counter instance parent name: {}",
                paths.parentinstancename_);
            return naming::invalid_gid;
        }

        using detail::create_raw_counter;

        threads::thread_pool_base& pool = tm->default_pool();
        if (paths.instancename_ == "total" && paths.instanceindex_ == -1)
        {
            // counter for default pool
            hpx::function<std::int64_t()> f = hpx::bind_back(
                &threads::thread_pool_base::get_scheduler_utilization, &pool);
            return create_raw_counter(info, HPX_MOVE(f), ec);
        }
        else if (paths.instancename_ == "pool")
        {
            if (paths.instanceindex_ < 0)
            {
                // counter for default pool
                hpx::function<std::int64_t()> f = hpx::bind_back(
                    &threads::thread_pool_base::get_scheduler_utilization,
                    &pool);
                return create_raw_counter(info, HPX_MOVE(f), ec);
            }
            else if (auto const index =
                         static_cast<std::size_t>(paths.instanceindex_);
                index < hpx::resource::get_num_thread_pools())
            {
                // counter specific for given pool
                threads::thread_pool_base& pool_instance =
                    hpx::resource::get_thread_pool(index);

                hpx::function<std::int64_t()> f = hpx::bind_back(
                    &threads::thread_pool_base::get_scheduler_utilization,
                    &pool_instance);
                return create_raw_counter(info, HPX_MOVE(f), ec);
            }
        }

        HPX_THROWS_IF(ec, hpx::error::bad_parameter,
            "scheduler_utilization_creator",
            "invalid counter instance name: {}", paths.instancename_);
        return naming::invalid_gid;
    }

    ///////////////////////////////////////////////////////////////////////
    // locality/pool/worker-thread counter creation function with no total
    // /threads{locality#%d/worker-thread#%d}/idle-loop-count/instantaneous
    // /threads{locality#%d/pool#%s/worker-thread#%d}/idle-loop-count/instantaneous
    naming::gid_type locality_pool_thread_no_total_counter_creator(
        threads::threadmanager const* tm, threadpool_counter_func pool_func,
        counter_info const& info, error_code& ec)
    {
        // verify the validity of the counter instance name
        counter_path_elements paths;
        get_counter_path_elements(info.fullname_, paths, ec);
        if (ec)
        {
            return naming::invalid_gid;
        }
        if (paths.parentinstance_is_basename_)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "locality_pool_thread_no_total_counter_creator",
                "invalid counter instance parent name: {}",
                paths.parentinstancename_);
            return naming::invalid_gid;
        }

        threads::thread_pool_base& pool = tm->default_pool();
        if (paths.instancename_ == "total" && paths.instanceindex_ == -1)
        {
            // overall counter, not supported
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "locality_pool_thread_no_total_counter_creator",
                "invalid counter instance name: {} 'total' is not supported",
                paths.instancename_);
        }
        else if (paths.instancename_ == "pool")
        {
            if (auto const index =
                    static_cast<std::size_t>(paths.instanceindex_);
                paths.instanceindex_ >= 0 &&
                index < hpx::resource::get_num_thread_pools())
            {
                // specific for given pool counter
                threads::thread_pool_base& pool_instance =
                    hpx::resource::get_thread_pool(index);

                // -1 stands for the whole pool; a worker the pool doesn't
                // have would index past its queues
                if (paths.subinstanceindex_ < -1 ||
                    (paths.subinstanceindex_ >= 0 &&
                        static_cast<std::size_t>(paths.subinstanceindex_) >=
                            pool_instance.get_os_thread_count()))
                {
                    HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                        "locality_pool_thread_no_total_counter_creator",
                        "invalid worker thread of pool {}: {}",
                        pool_instance.get_pool_name(), info.fullname_);
                    return naming::invalid_gid;
                }

                using detail::create_raw_counter;
                hpx::function<std::int64_t(bool)> f =
                    hpx::bind_front(pool_func, &pool_instance,
                        static_cast<std::size_t>(paths.subinstanceindex_));
                return create_raw_counter(info, HPX_MOVE(f), ec);
            }
        }
        else if (paths.instancename_ == "worker-thread" &&
            paths.instanceindex_ >= 0 &&
            static_cast<std::size_t>(paths.instanceindex_) <
                pool.get_os_thread_count())
        {
            // specific counter
            using detail::create_raw_counter;
            hpx::function<std::int64_t(bool)> f = hpx::bind_front(pool_func,
                &pool, static_cast<std::size_t>(paths.instanceindex_));
            return create_raw_counter(info, HPX_MOVE(f), ec);
        }

        HPX_THROWS_IF(ec, hpx::error::bad_parameter,
            "locality_pool_thread_no_total_counter_creator",
            "invalid counter instance name: {}", paths.instancename_);
        return naming::invalid_gid;
    }

    ///////////////////////////////////////////////////////////////////////////
    naming::gid_type counter_creator(counter_info const& info,
        counter_path_elements const& paths,
        hpx::function<std::int64_t(bool)> const& total_creator,
        hpx::function<std::int64_t(bool)> const& individual_creator,
        char const* individual_name, std::size_t individual_count,
        error_code& ec)
    {
        if (paths.parentinstance_is_basename_)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter, "counter_creator",
                "invalid counter instance parent name: {}",
                paths.parentinstancename_);
            return naming::invalid_gid;
        }

        if (!total_creator.empty() && paths.instancename_ == "total" &&
            paths.instanceindex_ == -1)
        {
            // overall counter
            using detail::create_raw_counter;
            return create_raw_counter(info, total_creator, ec);
        }
        else if (!individual_creator.empty() &&
            paths.instancename_ == individual_name &&
            paths.instanceindex_ >= 0 &&
            static_cast<std::size_t>(paths.instanceindex_) < individual_count)
        {
            // specific counter
            using detail::create_raw_counter;
            return create_raw_counter(info, individual_creator, ec);
        }

        HPX_THROWS_IF(ec, hpx::error::bad_parameter, "counter_creator",
            "invalid counter instance name: {}", paths.instancename_);
        return naming::invalid_gid;
    }

    ///////////////////////////////////////////////////////////////////////
    // thread counts counter creation function
#if defined(HPX_HAVE_COROUTINE_COUNTERS)
    naming::gid_type thread_counts_counter_creator(
        counter_info const& info, error_code& ec)
    {
        // verify the validity of the counter instance name
        counter_path_elements paths;
        get_counter_path_elements(info.fullname_, paths, ec);
        if (ec)
        {
            return naming::invalid_gid;
        }

        struct creator_data
        {
            char const* const countername;
            hpx::function<std::int64_t(bool)> total_func;
            hpx::function<std::int64_t(bool)> individual_func;
            char const* const individual_name;
            std::size_t individual_count;
        };

        creator_data data[] = {
            // /threads{locality#%d/total}/count/stack-recycles
            {"count/stack-recycles",
                hpx::bind_front(&threads::coroutine_type::impl_type::
                        get_stack_recycle_count),
                hpx::function<std::uint64_t(bool)>(), "", 0},
#if !defined(HPX_WINDOWS) && !defined(HPX_HAVE_GENERIC_CONTEXT_COROUTINES)
            // /threads{locality#%d/total}/count/stack-unbinds
            {"count/stack-unbinds",
                hpx::bind_front(&threads::coroutine_type::impl_type::
                        get_stack_unbind_count),
                hpx::function<std::uint64_t(bool)>(), "", 0},
#endif
        };
        std::size_t const data_size = sizeof(data) / sizeof(data[0]);

        for (creator_data const* d = data; d < &d[data_size]; ++d)
        {
            if (paths.countername_ == d->countername)
            {
                return counter_creator(info, paths, d->total_func,
                    d->individual_func, d->individual_name, d->individual_count,
                    ec);
            }
        }

        HPX_THROWS_IF(ec, hpx::error::bad_parameter,
            "thread_counts_counter_creator",
            "invalid counter instance name: {}", paths.instancename_);
        return naming::invalid_gid;
    }
#endif
}    // namespace hpx::performance_counters::detail

namespace hpx::performance_counters {

    ///////////////////////////////////////////////////////////////////////////
    void register_threadmanager_counter_types(threads::threadmanager& tm)
    {
#if defined(HPX_HAVE_COROUTINE_COUNTERS)
        create_counter_func counts_creator(
            hpx::bind_front(&detail::thread_counts_counter_creator));
#endif

        generic_counter_type_data const counter_types[] = {
            // length of thread queue(s)
            {"/threadqueue/length", counter_type::raw,
                "returns the current queue length for the referenced queue",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_queue_length,
                    &threads::thread_pool_base::get_queue_length),
                &locality_pool_thread_counter_discoverer, ""},
#ifdef HPX_HAVE_THREAD_QUEUE_WAITTIME
            // average thread wait time for queue(s)
            {"/threads/wait-time/pending", counter_type::average_timer,
                "returns the average wait time of pending threads for the "
                "referenced queue",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::queue_wait_time_counter_creator, &tm,
                    &threads::threadmanager::get_average_thread_wait_time,
                    &threads::thread_pool_base::get_average_thread_wait_time),
                &locality_pool_thread_counter_discoverer, "ns"},
            // average task wait time for queue(s)
            {"/threads/wait-time/staged", counter_type::average_timer,
                "returns the average wait time of staged threads (task "
                "descriptions) for the referenced queue",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::queue_wait_time_counter_creator, &tm,
                    &threads::threadmanager::get_average_task_wait_time,
                    &threads::thread_pool_base::get_average_task_wait_time),
                &locality_pool_thread_counter_discoverer, "ns"},
#endif
#ifdef HPX_HAVE_THREAD_IDLE_RATES
            // idle rate
            {"/threads/idle-rate", counter_type::average_count,
                "returns the idle rate for the referenced object",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::avg_idle_rate,
                    &threads::thread_pool_base::avg_idle_rate),
                &locality_pool_thread_counter_discoverer, "0.01%"},
#ifdef HPX_HAVE_THREAD_CREATION_AND_CLEANUP_RATES
            {"/threads/creation-idle-rate", counter_type::average_count,
                "returns the % of idle-rate spent creating HPX-threads for the "
                "referenced object",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::avg_creation_idle_rate,
                    &threads::thread_pool_base::avg_creation_idle_rate),
                &locality_pool_thread_counter_discoverer, "0.01%"},
            {"/threads/cleanup-idle-rate", counter_type::average_count,
                "returns the % of time spent cleaning up terminated "
                "HPX-threads for the referenced object",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::avg_cleanup_idle_rate,
                    &threads::thread_pool_base::avg_cleanup_idle_rate),
                &locality_pool_thread_counter_discoverer, "0.01%"},
#endif
#endif
#ifdef HPX_HAVE_THREAD_CUMULATIVE_COUNTS
            // thread counts
            {"/threads/count/cumulative",
                counter_type::monotonically_increasing,
                "returns the overall number of executed (retired) HPX-threads "
                "for the referenced locality",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_executed_threads,
                    &threads::thread_pool_base::get_executed_threads),
                &locality_pool_thread_counter_discoverer, ""},
            {"/threads/count/cumulative-phases",
                counter_type::monotonically_increasing,
                "returns the overall number of HPX-thread phases executed for "
                "the referenced locality",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_executed_thread_phases,
                    &threads::thread_pool_base::get_executed_thread_phases),
                &locality_pool_thread_counter_discoverer, ""},
#ifdef HPX_HAVE_THREAD_IDLE_RATES
            {"/threads/time/average", counter_type::average_timer,
                "returns the average time spent executing one HPX-thread",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_thread_duration,
                    &threads::thread_pool_base::get_thread_duration),
                &locality_pool_thread_counter_discoverer, "ns"},
            {"/threads/time/average-phase", counter_type::average_timer,
                "returns the average time spent executing one HPX-thread phase",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_thread_phase_duration,
                    &threads::thread_pool_base::get_thread_phase_duration),
                &locality_pool_thread_counter_discoverer, "ns"},
            {"/threads/time/average-overhead", counter_type::average_timer,
                "returns average overhead time executing one HPX-thread",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_thread_overhead,
                    &threads::thread_pool_base::get_thread_overhead),
                &locality_pool_thread_counter_discoverer, "ns"},
            {"/threads/time/average-phase-overhead",
                counter_type::average_timer,
                "returns average overhead time executing one HPX-thread phase",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_thread_phase_overhead,
                    &threads::thread_pool_base::get_thread_phase_overhead),
                &locality_pool_thread_counter_discoverer, "ns"},
            {"/threads/time/cumulative", counter_type::elapsed_time,
                "returns the cumulative time spent executing HPX-threads",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm,
                    &threads::threadmanager::get_cumulative_thread_duration,
                    &threads::thread_pool_base::get_cumulative_thread_duration),
                &locality_pool_thread_counter_discoverer, "ns"},
            {"/threads/time/cumulative-overhead", counter_type::elapsed_time,
                "returns the cumulative overhead time incurred by executing "
                "HPX threads",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm,
                    &threads::threadmanager::get_cumulative_thread_overhead,
                    &threads::thread_pool_base::get_cumulative_thread_overhead),
                &locality_pool_thread_counter_discoverer, "ns"},
#endif
#endif

#if defined(HPX_HAVE_BACKGROUND_THREAD_COUNTERS) &&                            \
    defined(HPX_HAVE_THREAD_IDLE_RATES)
            {"/threads/time/background-work-duration",
                counter_type::elapsed_time,
                "returns the overall time spent running background work",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_background_work_duration,
                    &threads::thread_pool_base::get_background_work_duration),
                &locality_pool_thread_counter_discoverer, "ns"},
            {"/threads/background-overhead", counter_type::aggregating,
                "returns the overall background overhead",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_background_overhead,
                    &threads::thread_pool_base::get_background_overhead),
                &locality_pool_thread_counter_discoverer, "0.1%"},
            {"/threads/time/background-send-duration",
                counter_type::elapsed_time,
                "returns the overall time spent running background work "
                "related to sending parcels",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_background_send_duration,
                    &threads::thread_pool_base::get_background_send_duration),
                &locality_pool_thread_counter_discoverer, "ns"},
            {"/threads/background-send-overhead", counter_type::aggregating,
                "returns the overall background overhead "
                "related to sending parcels",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_background_send_overhead,
                    &threads::thread_pool_base::get_background_send_overhead),
                &locality_pool_thread_counter_discoverer, "0.1%"},
            {"/threads/time/background-receive-duration",
                counter_type::elapsed_time,
                "returns the overall time spent running background work "
                "related to receiving parcels",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm,
                    &threads::threadmanager::get_background_receive_duration,
                    &threads::thread_pool_base::
                        get_background_receive_duration),
                &locality_pool_thread_counter_discoverer, "ns"},
            {"/threads/background-receive-overhead", counter_type::aggregating,
                "returns the overall background overhead "
                "related to receiving parcels",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm,
                    &threads::threadmanager::get_background_receive_overhead,
                    &threads::thread_pool_base::
                        get_background_receive_overhead),
                &locality_pool_thread_counter_discoverer, "0.1%"},
#endif    // HPX_HAVE_BACKGROUND_THREAD_COUNTERS

            {"/threads/time/overall", counter_type::elapsed_time,
                "returns the overall time spent running the scheduler on a "
                "core",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_cumulative_duration,
                    &threads::thread_pool_base::get_cumulative_duration),
                &locality_pool_thread_counter_discoverer, "ns"},
            {"/threads/count/instantaneous/all", counter_type::raw,
                "returns the overall current number of HPX-threads "
                "instantiated at the referenced locality",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_thread_count_unknown,
                    &threads::thread_pool_base::get_thread_count_unknown),
                &locality_pool_thread_counter_discoverer, ""},
            {"/threads/count/instantaneous/active", counter_type::raw,
                "returns the current number of active HPX-threads "
                "at the referenced locality",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_thread_count_active,
                    &threads::thread_pool_base::get_thread_count_active),
                &locality_pool_thread_counter_discoverer, ""},
            {"/threads/count/instantaneous/pending", counter_type::raw,
                "returns the current number of pending HPX-threads "
                "at the referenced locality",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_thread_count_pending,
                    &threads::thread_pool_base::get_thread_count_pending),
                &locality_pool_thread_counter_discoverer, ""},
            {"/threads/count/instantaneous/suspended", counter_type::raw,
                "returns the current number of suspended HPX-threads "
                "at the referenced locality",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_thread_count_suspended,
                    &threads::thread_pool_base::get_thread_count_suspended),
                &locality_pool_thread_counter_discoverer, ""},
            {"/threads/count/instantaneous/terminated", counter_type::raw,
                "returns the current number of terminated HPX-threads "
                "at the referenced locality",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_thread_count_terminated,
                    &threads::thread_pool_base::get_thread_count_terminated),
                &locality_pool_thread_counter_discoverer, ""},
            {"/threads/count/instantaneous/staged", counter_type::raw,
                "returns the current number of staged HPX-threads (task "
                "descriptions) "
                "at the referenced locality",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_thread_count_staged,
                    &threads::thread_pool_base::get_thread_count_staged),
                &locality_pool_thread_counter_discoverer, ""},
#if defined(HPX_HAVE_COROUTINE_COUNTERS)
            {"/threads/count/stack-recycles",
                counter_type::monotonically_increasing,
                "returns the total number of HPX-thread recycling operations "
                "performed for the referenced locality",
                HPX_PERFORMANCE_COUNTER_V1, counts_creator,
                &locality_counter_discoverer, ""},
#if !defined(HPX_WINDOWS) && !defined(HPX_HAVE_GENERIC_CONTEXT_COROUTINES)
            {"/threads/count/stack-unbinds",
                counter_type::monotonically_increasing,
                "returns the total number of HPX-thread unbind (madvise) "
                "operations performed for the referenced locality",
                HPX_PERFORMANCE_COUNTER_V1, counts_creator,
                &locality_counter_discoverer, ""},
#endif
#endif
#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
            {"/threads/count/stack-allocations",
                counter_type::monotonically_increasing,
                "returns the number of HPX-thread objects with their own stack "
                "that the referenced worker-thread's queues created because "
                "no cached one could be reused",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_num_stack_allocations,
                    &threads::thread_pool_base::get_num_stack_allocations),
                &locality_pool_thread_counter_discoverer, ""},
            {"/threads/count/stack-cache-overflows",
                counter_type::monotonically_increasing,
                "returns the number of terminated HPX-thread objects with "
                "their own stack that the referenced worker-thread's queues "
                "freed because their cache for that stack size was full",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_num_stack_cache_overflows,
                    &threads::thread_pool_base::get_num_stack_cache_overflows),
                &locality_pool_thread_counter_discoverer, ""},
#endif
#ifdef HPX_HAVE_THREAD_STEALING_COUNTS
            {"/threads/count/pending-misses",
                counter_type::monotonically_increasing,
                "returns the number of times that the referenced worker-thread "
                "on the referenced locality failed to find pending HPX-threads "
                "in its associated queue",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_num_pending_misses,
                    &threads::thread_pool_base::get_num_pending_misses),
                &locality_pool_thread_counter_discoverer, ""},
            {"/threads/count/pending-accesses",
                counter_type::monotonically_increasing,
                "returns the number of times that the referenced worker-thread "
                "on the referenced locality looked for pending HPX-threads "
                "in its associated queue",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_num_pending_accesses,
                    &threads::thread_pool_base::get_num_pending_accesses),
                &locality_pool_thread_counter_discoverer, ""},
            {"/threads/count/stolen-from-pending",
                counter_type::monotonically_increasing,
                "returns the overall number of pending HPX-threads stolen by "
                "neighboring schedulers from &tm scheduler for the referenced "
                "locality",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_num_stolen_from_pending,
                    &threads::thread_pool_base::get_num_stolen_from_pending),
                &locality_pool_thread_counter_discoverer, ""},
            {"/threads/count/stolen-from-staged",
                counter_type::monotonically_increasing,
                "returns the overall number of task descriptions stolen by "
                "neighboring schedulers from tm scheduler for the referenced "
                "locality",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_num_stolen_from_staged,
                    &threads::thread_pool_base::get_num_stolen_from_staged),
                &locality_pool_thread_counter_discoverer, ""},
            {"/threads/count/stolen-to-pending",
                counter_type::monotonically_increasing,
                "returns the overall number of pending HPX-threads stolen from "
                "neighboring schedulers for the referenced locality",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_num_stolen_to_pending,
                    &threads::thread_pool_base::get_num_stolen_to_pending),
                &locality_pool_thread_counter_discoverer, ""},
            {"/threads/count/stolen-to-staged",
                counter_type::monotonically_increasing,
                "returns the overall number of task descriptions stolen from "
                "neighboring schedulers for the referenced locality",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(&detail::locality_pool_thread_counter_creator,
                    &tm, &threads::threadmanager::get_num_stolen_to_staged,
                    &threads::thread_pool_base::get_num_stolen_to_staged),
                &locality_pool_thread_counter_discoverer, ""},
#endif
            // scheduler utilization
            {"/scheduler/utilization/instantaneous", counter_type::raw,
                "returns the current scheduler utilization",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(
                    &detail::scheduler_utilization_counter_creator, &tm),
                &locality_pool_counter_discoverer, "%"},
            // idle-loop count
            {"/threads/idle-loop-count/instantaneous", counter_type::raw,
                "returns the current value of the scheduler idle-loop count",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(
                    &detail::locality_pool_thread_no_total_counter_creator, &tm,
                    &threads::thread_pool_base::get_idle_loop_count),
                &locality_pool_thread_no_total_counter_discoverer, ""},
            // busy-loop count
            {"/threads/busy-loop-count/instantaneous", counter_type::raw,
                "returns the current value of the scheduler busy-loop count",
                HPX_PERFORMANCE_COUNTER_V1,
                hpx::bind_front(
                    &detail::locality_pool_thread_no_total_counter_creator, &tm,
                    &threads::thread_pool_base::get_busy_loop_count),
                &locality_pool_thread_no_total_counter_discoverer, ""}};

        install_counter_types(
            counter_types, sizeof(counter_types) / sizeof(counter_types[0]));

        // the counters of a scheduler with a tuner, one counter type for each
        // (see scheduler_tuning_counters), e.g. /scheduler/tuning/run-small;
        // only if the scheduler of a pool counts
        using threads::policies::scheduler_counter;
        using threads::policies::scheduler_tuning_counters;

        std::vector<generic_counter_type_data> tuning_counter_types;
        tuning_counter_types.reserve(scheduler_tuning_counters::size +
            scheduler_tuning_counters::step_counters);
        if (detail::any_pool_has_tuning_counters())
        {
            for (std::size_t i = 0; i != scheduler_tuning_counters::size; ++i)
            {
                auto const c = static_cast<scheduler_counter>(i);
                std::string name =
                    threads::policies::get_scheduler_counter_name(c);
                std::ranges::replace(name, '_', '-');

                std::string help =
                    "returns the current value of the scheduler tuning "
                    "counter '" +
                    name +
                    "' (a 32-bit count of the events a scheduler with a tuner "
                    "counts for it, which wraps around and is not reset) at "
                    "the referenced locality, pool or worker thread; "
                    "available for the pools whose scheduler has a tuner";

                tuning_counter_types.push_back({"/scheduler/tuning/" + name,
                    counter_type::monotonically_increasing, HPX_MOVE(help),
                    HPX_PERFORMANCE_COUNTER_V1,
                    hpx::bind_front(&detail::scheduler_tuning_counter_creator<
                                        scheduler_counter>,
                        &tm, c),
                    &detail::scheduler_tuning_counter_discoverer, ""});
            }

            // the step counters (see scheduler_step_counter), one value per
            // step of the idle backoff, e.g. /scheduler/tuning/spin-found-work
            using threads::policies::scheduler_step_counter;
            for (std::size_t i = 0;
                i != scheduler_tuning_counters::step_counters; ++i)
            {
                auto const c = static_cast<scheduler_step_counter>(i);
                std::string name =
                    threads::policies::get_scheduler_step_counter_name(c);
                std::ranges::replace(name, '_', '-');

                std::string help =
                    "returns the current values of the scheduler tuning step "
                    "counter '" +
                    name +
                    "', one for each step of the idle backoff (steps of 1, 2, "
                    "4, ... microseconds; the last one also counts the later "
                    "steps), as 32-bit counts that wrap around and are not "
                    "reset, at the referenced locality, pool or worker "
                    "thread; available for the pools whose scheduler has a "
                    "tuner";

                tuning_counter_types.push_back({"/scheduler/tuning/" + name,
                    counter_type::raw_values, HPX_MOVE(help),
                    HPX_PERFORMANCE_COUNTER_V1,
                    hpx::bind_front(&detail::scheduler_tuning_counter_creator<
                                        scheduler_step_counter>,
                        &tm, c),
                    &detail::scheduler_tuning_counter_discoverer, ""});
            }
        }

        // the tunable settings of the schedulers with a tuner, one counter
        // type for each setting any of them has (see
        // scheduler_tuning_parameters), e.g.
        // /scheduler/tuning/setting/min-idle-backoff-time. Pools may have
        // different settings: a setting is discovered for the pools that have
        // it, and creating it for another pool fails. The settings are taken
        // in the order of the pools and of their registration.
        std::vector<std::string> entries;
        std::size_t const num_pools = hpx::resource::get_num_thread_pools();
        for (std::size_t i = 0; i != num_pools; ++i)
        {
            auto const* parameters = detail::find_tuning_parameters(
                hpx::resource::get_thread_pool(i));
            if (parameters == nullptr)
            {
                continue;
            }
            for (std::size_t id = 0; id != parameters->size(); ++id)
            {
                std::string entry = parameters->info(id).name;
                if (std::ranges::find(entries, entry) == entries.end())
                {
                    entries.push_back(HPX_MOVE(entry));
                }
            }
        }

        for (std::string const& entry : entries)
        {
            std::string const name =
                detail::get_tuning_setting_counter_name(entry);

            tuning_counter_types.push_back(
                {"/scheduler/tuning/setting/" + name, counter_type::raw,
                    "returns the current value of the setting '" + entry +
                        "' of a scheduler with a tuner (rounded to an "
                        "integer) at the referenced pool or worker "
                        "thread; the value of a pool is the mean over "
                        "its worker threads for a setting each worker "
                        "thread has a value of; available for the pools "
                        "whose scheduler has this setting",
                    HPX_PERFORMANCE_COUNTER_V1,
                    hpx::bind_front(
                        &detail::scheduler_tuning_setting_creator, &tm, entry),
                    hpx::bind_front(
                        &detail::scheduler_tuning_setting_discoverer, entry),
                    ""});
        }

        if (!tuning_counter_types.empty())
        {
            install_counter_types(
                tuning_counter_types.data(), tuning_counter_types.size());
        }
    }
}    // namespace hpx::performance_counters
