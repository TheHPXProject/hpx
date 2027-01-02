//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The updates of a tuner and its end (see scheduler_tuner_driver): the
// record part writes the counts since its last update when the scheduler
// is destroyed (also a run shorter than its period), and the updates come on
// time while the workers run short or longer tasks, while most of them are
// busy, and while the pool is idle. For local-priority-tuned-fifo and, if
// available, local-workrequesting-tuned-fifo.

#include <hpx/config.hpp>
#include <hpx/init.hpp>
#include <hpx/latch.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace policies = hpx::threads::policies;

int argc_ = 0;
char** argv_ = nullptr;

constexpr std::size_t num_threads = 4;

// the scheduler of the default pool, regardless of --hpx:queuing
hpx::resource::scheduling_policy tested_policy =
    hpx::resource::scheduling_policy::local_priority_tuned_fifo;
char const* tested_name = "local-priority-tuned-fifo";

void use_tested_scheduler(hpx::local::init_params& init_args)
{
    init_args.rp_callback = [](hpx::resource::partitioner& rp,
                                hpx::program_options::variables_map const&) {
        rp.create_thread_pool("default", tested_policy);
    };
}

std::vector<std::vector<std::string>> parse_csv(std::string const& text)
{
    std::vector<std::vector<std::string>> rows;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line))
    {
        std::vector<std::string> row;
        std::istringstream fields(line);
        std::string field;
        while (std::getline(fields, field, ','))
        {
            row.push_back(field);
        }
        if (!line.empty() && line.back() == ',')
        {
            row.emplace_back();
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

std::size_t column_of(
    std::vector<std::string> const& header, std::string_view const name)
{
    for (std::size_t i = 0; i != header.size(); ++i)
    {
        if (header[i] == name)
            return i;
    }
    HPX_TEST(false);
    return 0;
}

// the sum of a column over all rows (the CSV has the counts per row)
std::uint64_t column_sum(std::vector<std::vector<std::string>> const& rows,
    std::string_view const name)
{
    std::size_t const c = column_of(rows.front(), name);
    std::uint64_t sum = 0;
    for (std::size_t r = 1; r != rows.size(); ++r)
    {
        sum += std::stoull(rows[r][c]);
    }
    return sum;
}

///////////////////////////////////////////////////////////////////////////////
// tuner_recorder::finish on its own, without a runtime
void test_recorder_finish()
{
    constexpr std::size_t workers = 2;
    constexpr std::size_t per_record = workers + 1;
    auto const created_nano = policies::scheduler_counter::created_nano;

    // nothing recorded yet: the header and one row per worker and external
    {
        policies::scheduler_tuning_counters counters(workers);
        policies::scheduler_tuning_parameters parameters(workers);
        std::ostringstream out;
        {
            policies::tuner_recorder recorder(out, false, "p");
            counters.add(0, created_nano, 3);
            recorder.finish(counters, parameters);
        }
        auto const rows = parse_csv(out.str());
        HPX_TEST_EQ(rows.size(), 1 + per_record);
        HPX_TEST_EQ(column_sum(rows, "created_nano"), std::uint64_t(3));
    }

    // nothing counted since the last record: no more rows
    {
        policies::scheduler_tuning_counters counters(workers);
        policies::scheduler_tuning_parameters parameters(workers);
        std::ostringstream out;
        {
            policies::tuner_recorder recorder(out, false, "p");
            counters.add(1, created_nano, 2);
            recorder.record(counters, parameters);
            recorder.finish(counters, parameters);
        }
        auto const rows = parse_csv(out.str());
        HPX_TEST_EQ(rows.size(), 1 + per_record);
        HPX_TEST_EQ(column_sum(rows, "created_nano"), std::uint64_t(2));
    }

    // counted since the last record: one more record, and only one
    {
        policies::scheduler_tuning_counters counters(workers);
        policies::scheduler_tuning_parameters parameters(workers);
        std::ostringstream out;
        {
            policies::tuner_recorder recorder(out, false, "p");
            counters.add(0, created_nano, 2);
            recorder.record(counters, parameters);
            counters.add(
                policies::scheduler_tuning_counters::external, created_nano, 5);
            recorder.finish(counters, parameters);
            counters.add(1, created_nano, 7);
            recorder.finish(counters, parameters);
        }
        auto const rows = parse_csv(out.str());
        HPX_TEST_EQ(rows.size(), 1 + 2 * per_record);
        HPX_TEST_EQ(column_sum(rows, "created_nano"), std::uint64_t(7));
    }
}

///////////////////////////////////////////////////////////////////////////////
// a run shorter than the period of the record part: its counts are
// written when the scheduler is destroyed
std::filesystem::path record_file;
constexpr std::size_t flush_tasks = 200;
std::uint64_t created_nano_at_end = 0;

// the workers of the run (--hpx:threads may give fewer than num_threads)
std::size_t threads_at_end = 0;

std::uint64_t total(policies::scheduler_tuning_counters const& counters,
    policies::scheduler_counter const c)
{
    std::uint64_t sum =
        counters.get(policies::scheduler_tuning_counters::external, c);
    for (std::size_t w = 0; w != counters.num_workers(); ++w)
    {
        sum += counters.get(w, c);
    }
    return sum;
}

int short_run()
{
    hpx::latch done(static_cast<std::ptrdiff_t>(flush_tasks + 1));
    for (std::size_t i = 0; i != flush_tasks; ++i)
    {
        hpx::post(hpx::threads::nano_task([&done] { done.count_down(1); }));
    }
    done.arrive_and_wait();

    auto const* counters = hpx::threads::get_self_id_data()
                               ->get_scheduler_base()
                               ->get_tuning_counters();
    HPX_TEST(counters != nullptr);
    created_nano_at_end =
        total(*counters, policies::scheduler_counter::created_nano);
    threads_at_end = hpx::get_os_thread_count();
    return hpx::local::finalize();
}

void test_flush()
{
    // the record part writes <prefix>-<pool>.csv
    std::string const record_prefix = (std::filesystem::temp_directory_path() /
        ("tuner_driver_flush_" +
            std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count())))
                                          .generic_string();
    record_file = record_prefix + "-default.csv";

    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.os_threads=" + std::to_string(num_threads),
        "hpx.scheduler_tuner=record", "hpx.scheduler_tuner.period=1000",
        "hpx.scheduler_tuner.record=" + record_prefix};
    use_tested_scheduler(init_args);
    auto const start = std::chrono::steady_clock::now();
    HPX_TEST_EQ(hpx::local::init(short_run, argc_, argv_, init_args), 0);
    bool const shorter_than_period =
        std::chrono::steady_clock::now() - start < std::chrono::seconds(1);

    std::string text;
    {
        std::ifstream in(record_file);
        HPX_TEST(in.is_open());
        std::ostringstream content;
        content << in.rdbuf();
        text = content.str();
    }
    std::filesystem::remove(record_file);

    auto const rows = parse_csv(text);
    HPX_TEST_LTE(std::size_t(1) + threads_at_end + 1, rows.size());
    if (rows.size() < 2)
        return;

    // the run was shorter than the period: only the rows of the end
    if (shorter_than_period)
    {
        HPX_TEST_EQ(rows.size(), std::size_t(1) + threads_at_end + 1);
    }

    // all of the run is in the file
    HPX_TEST_EQ(column_sum(rows, "created_nano"), created_nano_at_end);
    HPX_TEST_LTE(std::uint64_t(flush_tasks), created_nano_at_end);
    HPX_TEST_LTE(std::uint64_t(flush_tasks), column_sum(rows, "run_nano"));
}

///////////////////////////////////////////////////////////////////////////////
// a tuner that counts its updates and its end
constexpr std::chrono::milliseconds period(10);
std::atomic<std::size_t> updates{0};
std::atomic<std::size_t> finishes{0};

struct counting_tuner final : policies::scheduler_tuner_part
{
    [[nodiscard]] std::string_view name() const noexcept override
    {
        return "counting";
    }

    [[nodiscard]] std::span<std::string_view const> settings()
        const noexcept override
    {
        return {};
    }

    // the update period of the test (the part's period hides its name)
    [[nodiscard]] std::chrono::milliseconds period() const override
    {
        return ::period;
    }

    void update(policies::scheduler_tuning_counters const&,
        policies::scheduler_tuning_parameters&) override
    {
        ++updates;
    }

    void finish(policies::scheduler_tuning_counters const&,
        policies::scheduler_tuning_parameters const&) override
    {
        ++finishes;
    }
};

void spin_for(std::chrono::microseconds const duration)
{
    auto const end = std::chrono::steady_clock::now() + duration;
    while (std::chrono::steady_clock::now() < end)
    {
    }
}

// a chain of tasks of the given length, each posting the next one, until
// the deadline
void run_chain(std::chrono::microseconds const length,
    std::chrono::steady_clock::time_point const deadline, hpx::latch& done)
{
    spin_for(length);
    if (std::chrono::steady_clock::now() < deadline)
    {
        hpx::post(
            [length, deadline, &done] { run_chain(length, deadline, done); });
    }
    else
    {
        done.count_down(1);
    }
}

// the updates while all workers run tasks of the given length, twice as many
// chains as workers
std::size_t saturated_updates(std::chrono::microseconds const length,
    std::chrono::milliseconds const duration)
{
    std::size_t const chains = 2 * hpx::get_os_thread_count();
    hpx::latch done(static_cast<std::ptrdiff_t>(chains + 1));
    std::size_t const before = updates.load();
    auto const deadline = std::chrono::steady_clock::now() + duration;
    for (std::size_t i = 0; i != chains; ++i)
    {
        hpx::post(
            [length, deadline, &done] { run_chain(length, deadline, done); });
    }
    done.arrive_and_wait();
    return updates.load() - before;
}

// the updates while all workers but one run a task that doesn't return
std::size_t mostly_busy_updates(std::chrono::milliseconds const duration)
{
    std::size_t const busy = hpx::get_os_thread_count() - 1;
    hpx::latch done(static_cast<std::ptrdiff_t>(busy + 1));
    std::size_t const before = updates.load();
    for (std::size_t i = 0; i != busy; ++i)
    {
        hpx::post([duration, &done] {
            spin_for(duration);
            done.count_down(1);
        });
    }
    done.arrive_and_wait();
    return updates.load() - before;
}

// the updates while nothing runs (the workers back off and sleep)
std::size_t idle_updates(std::chrono::milliseconds const duration)
{
    std::size_t const before = updates.load();
    hpx::this_thread::sleep_for(duration);
    return updates.load() - before;
}

int liveness()
{
    using namespace std::chrono_literals;

    // let the workers start
    hpx::this_thread::sleep_for(5 * period);

    // At most one update per period. Each worker looks at the clock every
    // 64 calls of the polling function (see scheduler_tuner_driver), once
    // per task while it is busy, and the workers' checks are spread over
    // those calls: about one update per period for short tasks, and for
    // medium ones one check per 64 / workers task lengths. The minimum for
    // the medium tasks only fails if the updates stop (the workers may share
    // a core); the others are a fraction of the expected updates.
    std::size_t const short_tasks = saturated_updates(20us, 1000ms);
    std::size_t const medium_tasks = saturated_updates(500us, 1000ms);
    // all workers but one busy needs two workers at least
    bool const has_idle_worker = hpx::get_os_thread_count() >= 2;
    std::size_t const mostly_busy =
        has_idle_worker ? mostly_busy_updates(500ms) : 0;
    std::size_t const idle = idle_updates(500ms);

    std::cout << tested_name << " (" << hpx::get_os_thread_count()
              << " workers): updates of a " << period.count()
              << " ms tuner: short tasks (20 us) " << short_tasks
              << "/s, medium tasks (500 us) " << medium_tasks << "/s, ";
    if (has_idle_worker)
    {
        std::cout << "all but one worker busy " << mostly_busy << "/0.5 s, ";
    }
    std::cout << "idle " << idle << "/0.5 s" << std::endl;

    HPX_TEST_LTE(std::size_t(40), short_tasks);
    HPX_TEST_LTE(std::size_t(2), medium_tasks);
    if (has_idle_worker)
    {
        HPX_TEST_LTE(std::size_t(20), mostly_busy);
    }
    HPX_TEST_LTE(std::size_t(5), idle);

    // no end before the scheduler is destroyed
    HPX_TEST_EQ(finishes.load(), std::size_t(0));
    return hpx::local::finalize();
}

void test_liveness()
{
    updates = 0;
    finishes = 0;

    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.os_threads=" + std::to_string(num_threads),
        "hpx.scheduler_tuner=counting"};
    use_tested_scheduler(init_args);
    HPX_TEST_EQ(hpx::local::init(liveness, argc_, argv_, init_args), 0);

    // finished once, when the scheduler was destroyed
    HPX_TEST_EQ(finishes.load(), std::size_t(1));
}

void test_scheduler()
{
    test_flush();
    test_liveness();
}

int main(int argc, char* argv[])
{
    argc_ = argc;
    argv_ = argv;

    test_recorder_finish();

    policies::register_scheduler_tuner_part(
        "counting", [](policies::scheduler_tuner_context const&) {
            return std::make_unique<counting_tuner>();
        });

    test_scheduler();

#if defined(HPX_HAVE_WORK_REQUESTING_SCHEDULERS)
    tested_policy =
        hpx::resource::scheduling_policy::local_workrequesting_tuned_fifo;
    tested_name = "local-workrequesting-tuned-fifo";
    test_scheduler();
#endif

    return hpx::util::report_errors();
}
