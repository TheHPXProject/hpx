//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

//  How quickly the scheduler gets idle or sleeping workers to new work. Each
//  timed step is a sequence of rounds, and each round waits for its work to
//  start or finish before the next one begins, so a round that stalls makes
//  its whole step longer:
//    sparse: a busy worker creates one small task every --sparse-gap us and
//            waits until another worker has started it;
//    burst:  after --burst-gap us in which all workers are idle, 16 tasks of
//            100 us each are created at once;
//    batch:  a busy worker places 4 tasks of 20 us each on its own queue
//            every --batch-gap us and waits until other workers have run
//            them;
//    loop:   a short parallel loop (about 2 us of work per iteration, 4
//            iterations per worker) after --loop-gap us in which all workers
//            are idle.
//  The steps of the sparse, batch and loop cases have 100 or more rounds, so
//  that a stall in 1% of the rounds shows up in most steps. The idle gaps of
//  the burst and loop cases suspend the calling task; on systems with a
//  coarse timer they last longer than requested. The sparse, burst and
//  batch cases need other workers to take tasks from the creating worker's
//  queue; they are skipped with a scheduler that does not steal and with
//  only one worker. The steps wait in real time, so each case runs only
//  --warmup untimed steps before the timed ones, instead of the default of
//  the performance tests (40 with nanobench), which took most of the time.
//  With --cpu-time, each case also prints to std::cerr the wall time and the
//  process CPU time (user + system) of its timed steps, and their ratio, the
//  average number of busy cores; std::cout stays unchanged.
//  With --percentiles, each case also prints to std::cerr the 50th, 95th and
//  99th percentile of the times of the rounds of its timed steps, in us. The
//  time of a round starts after its gap and ends when the round stops waiting
//  for its work, so it includes the work of the burst, batch and loop cases.

#include <hpx/config.hpp>
#include <hpx/algorithm.hpp>
#include <hpx/chrono.hpp>
#include <hpx/execution.hpp>
#include <hpx/format.hpp>
#include <hpx/init.hpp>
#include <hpx/latch.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

#if defined(HPX_WINDOWS)
#include <windows.h>
#elif __has_include(<sys/resource.h>)
#include <sys/resource.h>
#endif

using hpx::program_options::options_description;
using hpx::program_options::value;
using hpx::program_options::variables_map;

///////////////////////////////////////////////////////////////////////////////
namespace {

    // The static schedulers do not steal: tasks placed on one worker stay
    // there. With only one worker there is no other worker to steal them.
    bool scheduler_steals()
    {
        return hpx::get_num_worker_threads() > 1 &&
            hpx::threads::get_self_id_data()
                ->get_scheduler_base()
                ->has_scheduler_mode(
                    hpx::threads::policies::scheduler_mode::enable_stealing,
                    hpx::get_worker_thread_num());
    }

    std::uint64_t now_ns()
    {
        return hpx::chrono::high_resolution_clock::now();
    }

    void spin_ns(std::uint64_t const ns)
    {
        auto const start = now_ns();
        while (now_ns() - start < ns)
        {
        }
    }

    // Keep the calling worker busy until the predicate holds. After 100 ms
    // let the calling worker run other tasks, so that a step ends even if no
    // other worker picks up the work.
    template <typename Pred>
    void spin_until(Pred&& pred)
    {
        auto const deadline = now_ns() + 100'000'000;
        while (!pred())
        {
            if (now_ns() > deadline)
                hpx::this_thread::yield();
        }
    }

    // The times of rounds in ns. The cases below add the time of each of
    // their rounds, from the end of its gap, unless they are given a nullptr.
    using round_times = std::vector<std::uint64_t>;

    std::uint64_t start_round(round_times const* const times)
    {
        return times != nullptr ? now_ns() : 0;
    }

    void end_round(round_times* const times, std::uint64_t const start)
    {
        if (times != nullptr)
        {
            // store the time only after it was taken
            std::uint64_t const elapsed = now_ns() - start;
            times->push_back(elapsed);
        }
    }

    void sparse(std::size_t const rounds, std::uint64_t const gap_us,
        round_times* const times)
    {
        for (std::size_t i = 0; i != rounds; ++i)
        {
            spin_ns(gap_us * 1000);
            auto const start = start_round(times);

            std::atomic<bool> started(false);
            hpx::post([&] { started.store(true, std::memory_order_release); });
            spin_until([&] { return started.load(std::memory_order_acquire); });
            end_round(times, start);
        }
    }

    void burst(std::size_t const rounds, std::uint64_t const gap_us,
        round_times* const times)
    {
        constexpr std::ptrdiff_t tasks = 16;
        for (std::size_t i = 0; i != rounds; ++i)
        {
            hpx::this_thread::sleep_for(std::chrono::microseconds(gap_us));
            auto const start = start_round(times);

            hpx::latch done(tasks);
            for (std::ptrdiff_t t = 0; t != tasks; ++t)
            {
                hpx::post([&] {
                    spin_ns(100'000);
                    done.count_down(1);
                });
            }
            done.wait();
            end_round(times, start);
        }
    }

    void batch(std::size_t const rounds, std::uint64_t const gap_us,
        round_times* const times)
    {
        constexpr std::size_t tasks = 4;
        hpx::execution::parallel_executor const exec_self(
            hpx::threads::thread_schedule_hint(
                static_cast<std::int16_t>(hpx::get_worker_thread_num())));

        for (std::size_t i = 0; i != rounds; ++i)
        {
            spin_ns(gap_us * 1000);
            auto const start = start_round(times);

            std::atomic<std::size_t> left(tasks);
            for (std::size_t t = 0; t != tasks; ++t)
            {
                hpx::post(exec_self, [&] {
                    spin_ns(20'000);
                    left.fetch_sub(1, std::memory_order_release);
                });
            }
            spin_until(
                [&] { return left.load(std::memory_order_acquire) == 0; });
            end_round(times, start);
        }
    }

    // The CPU time (user + system) of all threads of the process in seconds,
    // or a negative value where it is not available.
    double process_cpu_time()
    {
#if defined(HPX_WINDOWS)
        FILETIME creation, exited, kernel, user;
        if (!GetProcessTimes(
                GetCurrentProcess(), &creation, &exited, &kernel, &user))
        {
            return -1.0;
        }
        // FILETIME counts 100 ns intervals
        auto const seconds = [](FILETIME const& t) {
            return static_cast<double>(
                       (static_cast<std::uint64_t>(t.dwHighDateTime) << 32) |
                       t.dwLowDateTime) *
                1e-7;
        };
        return seconds(kernel) + seconds(user);
#elif __has_include(<sys/resource.h>)
        rusage usage{};
        if (getrusage(RUSAGE_SELF, &usage) != 0)
            return -1.0;
        auto const seconds = [](timeval const& t) {
            return static_cast<double>(t.tv_sec) +
                static_cast<double>(t.tv_usec) * 1e-6;
        };
        return seconds(usage.ru_utime) + seconds(usage.ru_stime);
#else
        return -1.0;
#endif
    }

    // The given percentile of the sorted, non-empty samples (nearest rank):
    // the smallest sample that at least percent % of all samples don't exceed
    std::uint64_t percentile(
        round_times const& sorted, std::size_t const percent)
    {
        // ceil(size * percent / 100), without overflow
        std::size_t const size = sorted.size();
        std::size_t const rank =
            size / 100 * percent + (size % 100 * percent + 99) / 100;
        return sorted[rank - 1];
    }

    // Run a case through perftests_report, each step with the given number of
    // rounds. With cpu_time, also measure the wall and process CPU time of its
    // timed steps (the calls after the first warmup ones) and print them to
    // std::cerr. With percentiles, do the same for the times of the rounds of
    // these steps.
    void report(std::string const& name, std::string const& exec,
        std::size_t const steps, std::size_t const warmup, bool cpu_time,
        bool const percentiles, std::size_t const rounds,
        std::uint64_t const gap_us,
        void (*step)(std::size_t, std::uint64_t, round_times*))
    {
        cpu_time = cpu_time && process_cpu_time() >= 0;
        if (!cpu_time && !percentiles)
        {
            hpx::util::perftests_report(name, exec, steps, warmup,
                [&] { step(rounds, gap_us, nullptr); });
            return;
        }

        std::size_t calls = 0;
        std::uint64_t wall_ns = 0;
        double cpu_s = 0.0;
        round_times times;
        if (percentiles)
        {
            // don't allocate during the steps
            times.reserve(steps * rounds);
        }

        hpx::util::perftests_report(name, exec, steps, warmup, [&] {
            if (calls++ < warmup)
            {
                step(rounds, gap_us, nullptr);
                return;
            }
            round_times* const step_times = percentiles ? &times : nullptr;
            if (!cpu_time)
            {
                step(rounds, gap_us, step_times);
                return;
            }
            double const cpu_start = process_cpu_time();
            auto const start = now_ns();
            step(rounds, gap_us, step_times);
            wall_ns += now_ns() - start;
            cpu_s += process_cpu_time() - cpu_start;
        });

        if (wall_ns != 0)
        {
            double const wall_s = static_cast<double>(wall_ns) * 1e-9;
            hpx::util::format_to(std::cerr,
                "{}: wall {:.3f} s, cpu {:.3f} s, busy cores {:.2f}\n", name,
                wall_s, cpu_s, cpu_s / wall_s);
        }

        if (!times.empty())
        {
            std::sort(times.begin(), times.end());
            auto const us = [&](std::size_t const percent) {
                return static_cast<double>(percentile(times, percent)) * 1e-3;
            };
            hpx::util::format_to(std::cerr,
                "{}: p50 {:.2f} us, p95 {:.2f} us, p99 {:.2f} us ({} rounds)\n",
                name, us(50), us(95), us(99), times.size());
        }
    }

    void loop(std::size_t const rounds, std::uint64_t const gap_us,
        round_times* const times)
    {
        std::size_t const n = 4 * hpx::get_num_worker_threads();
        for (std::size_t i = 0; i != rounds; ++i)
        {
            hpx::this_thread::sleep_for(std::chrono::microseconds(gap_us));
            auto const start = start_round(times);
            hpx::experimental::for_loop(hpx::execution::par, std::size_t(0), n,
                [](std::size_t) { spin_ns(2'000); });
            end_round(times, start);
        }
    }
}    // namespace

///////////////////////////////////////////////////////////////////////////////
int hpx_main(variables_map& vm)
{
    std::size_t const steps = vm["test_count"].as<std::size_t>();
    std::size_t const warmup = vm["warmup"].as<std::size_t>();
    bool const cpu_time = vm.count("cpu-time") != 0;
    bool const percentiles = vm.count("percentiles") != 0;

    hpx::util::perftests_init(vm, "scheduler_latency_report");

    // let the runtime settle, all workers go idle
    hpx::this_thread::sleep_for(std::chrono::milliseconds(100));

    if (scheduler_steals())
    {
        report("scheduler latency - sparse", "post", steps, warmup, cpu_time,
            percentiles, 200, vm["sparse-gap"].as<std::uint64_t>(), &sparse);

        report("scheduler latency - burst", "post", steps, warmup, cpu_time,
            percentiles, 10, vm["burst-gap"].as<std::uint64_t>(), &burst);

        report("scheduler latency - batch", "parallel_executor", steps, warmup,
            cpu_time, percentiles, 100, vm["batch-gap"].as<std::uint64_t>(),
            &batch);
    }
    else
    {
        std::cerr << "the scheduler does not steal or runs only one worker, "
                     "skipping the sparse, burst and batch cases\n";
    }

    report("scheduler latency - loop", "par", steps, warmup, cpu_time,
        percentiles, 100, vm["loop-gap"].as<std::uint64_t>(), &loop);

    hpx::util::perftests_print_times();

    return hpx::local::finalize();
}

///////////////////////////////////////////////////////////////////////////////
int main(int argc, char* argv[])
{
    options_description cmdline("usage: " HPX_APPLICATION_STRING " [options]");

    // clang-format off
    cmdline.add_options()
        ("sparse-gap", value<std::uint64_t>()->default_value(500),
         "time between the tasks of the sparse case (in us)")

        ("burst-gap", value<std::uint64_t>()->default_value(20000),
         "idle time before each burst (in us)")

        ("batch-gap", value<std::uint64_t>()->default_value(2000),
         "time between the batches of the batch case (in us)")

        ("loop-gap", value<std::uint64_t>()->default_value(1000),
         "idle time before each parallel loop (in us)")

        ("test_count", value<std::size_t>()->default_value(10),
         "number of timed steps of each case")

        ("warmup", value<std::size_t>()->default_value(2),
         "number of untimed steps of each case before the timed ones (a "
         "step takes 0.1 to 0.3 s)")

        ("cpu-time",
         "also print the wall and process CPU time of the timed steps of "
         "each case, and the average number of busy cores, to std::cerr")

        ("percentiles",
         "also print the 50th, 95th and 99th percentile of the times of the "
         "rounds of the timed steps of each case (in us, without the gaps) "
         "to std::cerr");
    // clang-format on

    hpx::util::perftests_cfg(cmdline);
    hpx::local::init_params init_args;
    init_args.desc_cmdline = cmdline;

    return hpx::local::init(hpx_main, argc, argv, init_args);
}
