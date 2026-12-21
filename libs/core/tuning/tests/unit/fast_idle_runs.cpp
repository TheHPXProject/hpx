//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The runs of fast idle rounds: the time of a full run from a worker's
// rounds, the lines a child writes, where the caps of a configuration's pool
// sizes go, and short measurements of the default pool. The runtime starts
// twice, under the measuring cap and under a cap a tenth of it: the pool
// takes the cap it is given, and the cap cuts its runs (they last about as
// long as the cap, so the shorter cap gives runs less than half as long).

#include <hpx/config.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/tuning.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace tuning = hpx::tuning;

namespace {

    void check_run_time()
    {
        // 2048 rounds in 4 ms: a full run of 1024 rounds takes 2000 us
        tuning::worker_fast_idle_runs const runs{3, 10, 2048, 4000000};
        std::optional<double> const us = tuning::fast_idle_run_us(runs);
        HPX_TEST(us.has_value());
        if (us)
            HPX_TEST_EQ(*us, 2000.0);

        // no runs, or runs without rounds: nothing
        HPX_TEST(
            !tuning::fast_idle_run_us(tuning::worker_fast_idle_runs{0, 0, 0, 0})
                .has_value());
        HPX_TEST(!tuning::fast_idle_run_us(
            tuning::worker_fast_idle_runs{0, 4, 0, 100})
                .has_value());

        // only the workers that measured runs count
        std::vector<double> const all =
            tuning::fast_idle_run_us(std::vector<tuning::worker_fast_idle_runs>{
                runs, {1, 0, 0, 0}, {2, 1, 1024, 500000}});
        HPX_TEST_EQ(all.size(), std::size_t(2));
        if (all.size() == 2)
        {
            HPX_TEST_EQ(all[0], 2000.0);
            HPX_TEST_EQ(all[1], 500.0);
        }
    }

    void check_lines()
    {
        tuning::worker_fast_idle_runs const runs{5, 12, 123456789, 9876543210};
        std::string const line = tuning::to_line(runs);
        HPX_TEST_EQ(line, std::string("runs 5 12 123456789 9876543210"));
        std::optional<tuning::worker_fast_idle_runs> const back =
            tuning::fast_idle_runs_from_line(line);
        HPX_TEST(back.has_value());
        if (back)
        {
            HPX_TEST_EQ(back->worker, std::size_t(5));
            HPX_TEST_EQ(back->count, 12);
            HPX_TEST_EQ(back->rounds, 123456789);
            HPX_TEST_EQ(back->time_ns, 9876543210);
        }
        HPX_TEST(!tuning::fast_idle_runs_from_line("pool default 4 1 2 3")
                .has_value());
        HPX_TEST(!tuning::fast_idle_runs_from_line("runs 1 2").has_value());
    }

    tuning::tuning_row cap_row(std::size_t const size, std::string const& value,
        std::string const& reason)
    {
        return tuning::tuning_row{"local-priority-fifo", "", size,
            {tuning::tuned_setting{
                "hpx.fast_idle_cap_time", value, reason, false}}};
    }

    void check_cap_placement()
    {
        tuning::tuning_row const any_size{"local-priority-fifo", "",
            tuning::any_pool_size,
            {tuning::tuned_setting{
                "hpx.max_idle_backoff_time", "20", "longest", false}}};

        // two sizes agree: the cap goes to the row for any size, with both
        // reasons
        std::vector<tuning::tuning_row> const agreed =
            tuning::place_idle_caps(any_size,
                {cap_row(8, "40", "eight"), cap_row(16, "40", "sixteen")});
        HPX_TEST_EQ(agreed.size(), std::size_t(1));
        if (agreed.size() == 1)
        {
            HPX_TEST_EQ(agreed[0].pool_size, tuning::any_pool_size);
            HPX_TEST_EQ(agreed[0].settings.size(), std::size_t(2));
            if (agreed[0].settings.size() == 2)
            {
                tuning::tuned_setting const& cap = agreed[0].settings[1];
                HPX_TEST_EQ(cap.key, std::string("hpx.fast_idle_cap_time"));
                HPX_TEST_EQ(cap.value, std::string("40"));
                HPX_TEST_EQ(cap.reason,
                    std::string("the same for every pool size measured; 8 "
                                "workers: eight; 16 workers: sixteen"));
            }
        }

        // they differ: each size keeps a row of its own, after the row for
        // any size
        std::vector<tuning::tuning_row> const apart =
            tuning::place_idle_caps(any_size,
                {cap_row(8, "40", "eight"), cap_row(16, "60", "sixteen")});
        HPX_TEST_EQ(apart.size(), std::size_t(3));
        if (apart.size() == 3)
        {
            HPX_TEST_EQ(apart[0].settings.size(), std::size_t(1));
            HPX_TEST_EQ(apart[1].pool_size, std::size_t(8));
            HPX_TEST_EQ(apart[2].pool_size, std::size_t(16));
            HPX_TEST_EQ(apart[2].settings.front().value, std::string("60"));
        }

        // one size: no agreement, it keeps its row
        std::vector<tuning::tuning_row> const one =
            tuning::place_idle_caps(any_size, {cap_row(8, "40", "eight")});
        HPX_TEST_EQ(one.size(), std::size_t(2));

        // none: the row for any size alone
        std::vector<tuning::tuning_row> const none =
            tuning::place_idle_caps(any_size, {});
        HPX_TEST_EQ(none.size(), std::size_t(1));
    }

    // the mean time of a run of the workers' runs, in microseconds; 0
    // without runs
    double mean_run_us(std::vector<tuning::worker_fast_idle_runs> const& runs)
    {
        std::int64_t count = 0;
        std::int64_t time_ns = 0;
        for (tuning::worker_fast_idle_runs const& r : runs)
        {
            count += r.count;
            time_ns += r.time_ns;
        }
        return count == 0 ?
            0.0 :
            static_cast<double>(time_ns) / static_cast<double>(count) / 1000.0;
    }

    // a short measurement of the default pool: one entry per worker and a
    // full run's time for each that measured runs; returns their mean time
    // in microseconds
    double measure_once()
    {
        auto& pool = hpx::resource::get_thread_pool("default");
        std::size_t const workers = hpx::resource::get_num_threads("default");
        std::vector<tuning::worker_fast_idle_runs> const runs =
            tuning::measure_fast_idle_runs(pool, std::chrono::milliseconds(50),
                std::chrono::milliseconds(200));
        HPX_TEST_EQ(runs.size(), workers);
        std::size_t with_runs = 0;
        for (std::size_t w = 0; w != runs.size(); ++w)
        {
            HPX_TEST_EQ(runs[w].worker, w);
            HPX_TEST(runs[w].count >= 0);
            if (runs[w].count > 0)
            {
                HPX_TEST(runs[w].rounds > 0);
                HPX_TEST(runs[w].time_ns > 0);
                ++with_runs;
            }
        }
        std::vector<double> const us = tuning::fast_idle_run_us(runs);
        HPX_TEST_EQ(us.size(), with_runs);
        for (double const u : us)
            HPX_TEST(u > 0.0);

#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
        HPX_TEST(with_runs > 0);
#endif
        return mean_run_us(runs);
    }

#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
    // whether check_measurement() checks the mean run against its cap; not
    // when the caps are measured again only to compare them (see main)
    bool check_each_cap = true;
#endif

    // the measurement under the given cap: runs that the cap cuts; returns
    // their mean time in microseconds
    double check_measurement(double const cap_us)
    {
        // (a worker the operating system takes off its core during a run
        // makes that run as long as the time it was off, which a busy
        // machine, as a CI runner, does now and then: the smallest mean of
        // up to three measurements counts)
        double mean = measure_once();
        for (int i = 1; i != 3 && mean > 3.0 * cap_us; ++i)
        {
            double const again = measure_once();
            if (again > 0.0)
                mean = (std::min) (mean, again);
        }
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
        // the pool has the cap, its idle workers run rounds in the silences
        // of the workload, and the cap cuts them (the rounds before a step
        // follow the rate a worker measured over its last run, so a run can
        // be somewhat longer than the cap)
        auto& pool = hpx::resource::get_thread_pool("default");
        HPX_TEST_EQ(pool.get_fast_idle_cap_time(), cap_us);
        if (check_each_cap)
        {
            HPX_TEST_MSG(mean > 0.0 && mean <= 3.0 * cap_us,
                ("mean run " + std::to_string(mean) + " us under a cap of " +
                    std::to_string(cap_us) + " us")
                    .c_str());
        }
#else
        HPX_UNUSED(cap_us);
#endif
        return mean;
    }

    double const long_cap_us = tuning::fast_idle_measuring_cap_us;
    double const short_cap_us = tuning::fast_idle_measuring_cap_us / 10.0;
    double long_cap_mean_us = 0.0;
    double short_cap_mean_us = 0.0;
}    // namespace

int hpx_main_long_cap()
{
    check_run_time();
    check_lines();
    check_cap_placement();
    long_cap_mean_us = check_measurement(long_cap_us);
    return hpx::local::finalize();
}

// the long cap's measurement alone, for the repeated comparisons below
int hpx_main_long_cap_again()
{
    long_cap_mean_us = check_measurement(long_cap_us);
    return hpx::local::finalize();
}

int hpx_main_short_cap()
{
    short_cap_mean_us = check_measurement(short_cap_us);
    return hpx::local::finalize();
}

// measures the runs under both caps, the long cap's in the given hpx_main
void measure_both_caps(int (*long_cap_main)(), int argc, char* argv[])
{
    // the runs are measured only with a cap set; it is read when the pool
    // starts, so each cap gets a runtime of its own
    for (auto const& [cap, run] : {std::pair(long_cap_us, long_cap_main),
             std::pair(short_cap_us, &hpx_main_short_cap)})
    {
        std::ostringstream value;
        value << cap;
        hpx::local::init_params params;
        params.cfg = {"hpx.fast_idle_cap_time=" + value.str()};
        HPX_TEST_EQ(hpx::local::init(run, argc, argv, params), 0);
    }
}

// whether the runs under the long cap were long enough to show that the short
// cap cuts its runs shorter, but those under the short cap were not shorter:
// under load, as on a CI runner, work arrives early and ends most runs long
// before the long cap. Both means then depend on the load only, and either can
// be the smaller one (19.4 us under the cap of 100 us, 20.5 us under the cap of
// 10 us), so they aren't compared then.
bool caps_disagree()
{
    return long_cap_mean_us >= 4.0 * short_cap_us &&
        short_cap_mean_us >= long_cap_mean_us / 2.0;
}

int main(int argc, char* argv[])
{
    measure_both_caps(&hpx_main_long_cap, argc, argv);

#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
    // the load can also change between the two measurements, which a busy
    // machine does now and then: the long cap's runs are then long enough to
    // be compared, but the short cap's are as long as the load makes them
    // (27.4 us under the cap of 10 us, 45.5 us under the cap of 100 us). Both
    // are measured again, up to two more times, until they agree. Each
    // cap's mean was checked against the cap already, the measurements are
    // repeated only for the comparison.
    check_each_cap = false;
    for (int i = 1; i != 3 && caps_disagree(); ++i)
    {
        measure_both_caps(&hpx_main_long_cap_again, argc, argv);
    }

    // a cap a tenth as long gives runs less than half as long, where the
    // runs under the long cap were long enough to show it (see
    // caps_disagree())
    HPX_TEST(short_cap_mean_us > 0.0);
    HPX_TEST_MSG(!caps_disagree(),
        ("mean run " + std::to_string(short_cap_mean_us) + " us under " +
            std::to_string(short_cap_us) + " us, " +
            std::to_string(long_cap_mean_us) + " us under " +
            std::to_string(long_cap_us) + " us")
            .c_str());
#endif
    return hpx::util::report_errors();
}
