//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/threading.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/tuning/fast_idle_runs.hpp>
#include <hpx/tuning/tuning_table.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace hpx::tuning {

    void run_idle_bursts(threads::thread_pool_base& pool,
        std::chrono::steady_clock::duration const length)
    {
        using clock = std::chrono::steady_clock;
        constexpr std::size_t tasks = 16;
        hpx::execution::parallel_executor const exec(&pool);
        auto const end = clock::now() + length;
        while (clock::now() < end)
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
            // each task keeps the latch alive, so that it outlives them
            // however the wait for them ends (a failed post, an interruption
            // of this thread)
            auto const done = std::make_shared<hpx::latch>(
                static_cast<std::ptrdiff_t>(tasks));
            std::size_t posted = 0;
            try
            {
                for (; posted != tasks; ++posted)
                {
                    hpx::post(exec,
                        hpx::threads::with_task_size<
                            hpx::threads::task_size::medium>([done] {
                            auto const busy_until =
                                clock::now() + std::chrono::microseconds(10);
                            while (clock::now() < busy_until)
                            {
                            }
                            done->count_down(1);
                        }));
                }
            }
            catch (...)
            {
                // the tasks not posted never count down
                done->count_down(static_cast<std::ptrdiff_t>(tasks - posted));
                throw;
            }
            done->wait();
        }
    }

    std::vector<worker_fast_idle_runs> measure_fast_idle_runs(
        threads::thread_pool_base& pool,
        std::chrono::steady_clock::duration const warm_up,
        std::chrono::steady_clock::duration const measured)
    {
        namespace policies = hpx::threads::policies;
        policies::scheduler_base* const scheduler = pool.get_scheduler();
        threads::mask_type const pus = pool.get_used_processing_units();
        scheduler->add_scheduler_mode(
            policies::scheduler_mode::fast_idle_mode, pus);
        // the pool leaves fast idle mode however this ends
        auto const leave = hpx::experimental::scope_exit([&]() noexcept {
            scheduler->remove_scheduler_mode(
                policies::scheduler_mode::fast_idle_mode, pus);
        });

        std::size_t const workers = pool.get_os_thread_count();
        run_idle_bursts(pool, warm_up);
        std::vector<threads::fast_idle_runs> before(workers);
        for (std::size_t w = 0; w != workers; ++w)
            before[w] = pool.get_fast_idle_runs(w);
        run_idle_bursts(pool, measured);

        std::vector<worker_fast_idle_runs> result;
        result.reserve(workers);
        for (std::size_t w = 0; w != workers; ++w)
        {
            threads::fast_idle_runs const after = pool.get_fast_idle_runs(w);
            result.push_back({w, after.count - before[w].count,
                after.rounds - before[w].rounds,
                after.time_ns - before[w].time_ns});
        }

        return result;
    }

    std::optional<double> fast_idle_run_us(worker_fast_idle_runs const& runs)
    {
        if (runs.count <= 0 || runs.rounds <= 0)
            return std::nullopt;
        return fast_idle_rounds_per_run * static_cast<double>(runs.time_ns) /
            static_cast<double>(runs.rounds) / 1000.0;
    }

    std::vector<double> fast_idle_run_us(
        std::vector<worker_fast_idle_runs> const& runs)
    {
        std::vector<double> result;
        for (worker_fast_idle_runs const& r : runs)
        {
            if (std::optional<double> const us = fast_idle_run_us(r))
                result.push_back(*us);
        }
        return result;
    }

    std::string to_line(worker_fast_idle_runs const& runs)
    {
        return "runs " + std::to_string(runs.worker) + " " +
            std::to_string(runs.count) + " " + std::to_string(runs.rounds) +
            " " + std::to_string(runs.time_ns);
    }

    std::optional<worker_fast_idle_runs> fast_idle_runs_from_line(
        std::string const& line)
    {
        std::istringstream in(line);
        std::string tag;
        worker_fast_idle_runs runs;
        if (!(in >> tag >> runs.worker >> runs.count >> runs.rounds >>
                runs.time_ns) ||
            tag != "runs")
        {
            return std::nullopt;
        }
        return runs;
    }

    std::vector<tuning_row> place_idle_caps(
        tuning_row any_size, std::vector<tuning_row> cap_rows)
    {
        bool const agree = cap_rows.size() > 1 &&
            std::all_of(
                cap_rows.begin(), cap_rows.end(), [&](tuning_row const& r) {
                    return r.settings.size() == 1 &&
                        r.settings.front().value ==
                        cap_rows.front().settings.front().value;
                });
        if (agree)
        {
            tuned_setting cap = cap_rows.front().settings.front();
            cap.reason = "the same for every pool size measured";
            for (tuning_row const& r : cap_rows)
            {
                cap.reason += "; " + std::to_string(r.pool_size) +
                    " workers: " + r.settings.front().reason;
            }
            any_size.settings.push_back(HPX_MOVE(cap));
            cap_rows.clear();
        }

        std::vector<tuning_row> rows;
        rows.reserve(1 + cap_rows.size());
        rows.push_back(HPX_MOVE(any_size));
        rows.insert(rows.end(), std::make_move_iterator(cap_rows.begin()),
            std::make_move_iterator(cap_rows.end()));
        return rows;
    }
}    // namespace hpx::tuning
