//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An end-to-end test of the idle area's effect: hpx_tune --check shows that
// the settings of a file reach the scheduler (idle_end_to_end), this test that
// the scheduler acts on them. The tool writes a file for the tuned scheduler
// with the static and the adaptive tuner, the runtime is started with it (and
// with files written by hand) several times, and the default pool's workers
// are observed while they run bursts of tasks with silence between them:
//
// - the scheduler mode hpx.default_scheduler_mode gives is the mode of every
//   worker, and the fast idle rounds run in fast idle mode only;
// - the spin time is at work in fast idle mode: a worker spins through the
//   steps of its backoff shorter than its spin time and sleeps through the
//   others, which the scheduler's step counters show (a spin of 9 us, 4
//   steps, sleeps in steps that the default spin of 50 us would spin
//   through); in normal mode a worker seldom gets to the steps in these
//   silences, so its spin isn't checked there;
// - the adaptive tuner from its defaults keeps the program within a fifth of
//   its rate from the tool's file where every idle period is on the path of
//   the program (on 8 workers or more): a tuner that stops spinning there
//   makes the program wait for wake ups.
//
// The test checks that HPX applies the settings, and that the tuner doesn't
// stop spinning where that makes the program wait for wake ups; not whether
// the settings are good for the machine.
//
// HPX_TUNE_EXECUTABLE and HPX_TUNE_TEST_DIRECTORY are set by CMake.

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/latch.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace policies = hpx::threads::policies;

namespace {

    std::string const directory = HPX_TUNE_TEST_DIRECTORY;
    char const* const tuned = "local-priority-tuned-fifo";

    int run_command(std::string command)
    {
#if defined(_WIN32)
        // cmd.exe drops the first and the last quote of a command that
        // starts with one
        command = '"' + command + '"';
#endif
        std::cout << "running: " << command << std::endl;
        return std::system(command.c_str());
    }

    void write_file(std::string const& name, std::string const& text)
    {
        std::ofstream out(name);
        out << text;
    }

    // the workers of the default pool: all cores up to 32 for the tuner,
    // whose decisions show the more the more workers there are, 4 for the
    // rest
    std::size_t cores()
    {
        return (std::clamp) (static_cast<std::size_t>(
                                 std::thread::hardware_concurrency()),
            std::size_t(2), std::size_t(32));
    }

    std::string program = "idle_effect_end_to_end";

    // run f in the runtime started with the given options, on the given
    // number of workers of the default pool (the runtime's own, so that its
    // mode is the one the configuration gives)
    template <typename F>
    void run(std::vector<std::string> options, std::size_t const workers, F&& f)
    {
        options.insert(options.begin(), program);
        options.push_back("--hpx:threads=" + std::to_string(workers));
        std::vector<char*> argv;
        for (std::string& option : options)
            argv.push_back(option.data());
        argv.push_back(nullptr);
        HPX_TEST_EQ(hpx::local::init(
                        [&]() {
                            f();
                            return hpx::local::finalize();
                        },
                        static_cast<int>(argv.size() - 1), argv.data()),
            0);
    }

    std::string mode_option(std::uint32_t const mode)
    {
        return "--hpx:ini=hpx.default_scheduler_mode=" + std::to_string(mode);
    }

    constexpr std::uint32_t default_mode =
        static_cast<std::uint32_t>(policies::scheduler_mode::default_);
    constexpr std::uint32_t fast_idle_mode = default_mode |
        static_cast<std::uint32_t>(policies::scheduler_mode::fast_idle_mode);

    // Bursts of 16 tasks of 10 us each, each after 20 ms of silence, for the
    // given time: in the silence every worker goes through the steps of its
    // backoff, spinning and then sleeping.
    void run_bursts(std::chrono::steady_clock::duration const length)
    {
        using clock = std::chrono::steady_clock;
        constexpr std::size_t tasks = 16;
        auto const end = clock::now() + length;
        while (clock::now() < end)
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
            hpx::latch done(static_cast<std::ptrdiff_t>(tasks));
            for (std::size_t i = 0; i != tasks; ++i)
            {
                hpx::post([&done] {
                    auto const busy_until =
                        clock::now() + std::chrono::microseconds(10);
                    while (clock::now() < busy_until)
                    {
                    }
                    done.count_down(1);
                });
            }
            done.wait();
        }
    }

    // what the default pool did in one second of bursts
    struct effect
    {
        std::vector<std::uint32_t> modes;
        std::vector<float> spins;    // the spin time of each worker
        std::int64_t fast_idle_runs = 0;
        // per worker and step: the sleeps begun in the step, and the spins
        // that found work in it
        std::vector<std::vector<std::uint32_t>> sleeps;
        std::vector<std::vector<std::uint32_t>> spins_found_work;
    };

    effect observe()
    {
        using step = policies::scheduler_step_counter;
        constexpr std::size_t steps =
            policies::scheduler_tuning_counters::steps;

        auto& pool = hpx::resource::get_thread_pool("default");
        policies::scheduler_base const* const scheduler = pool.get_scheduler();
        std::size_t const workers = hpx::resource::get_num_threads("default");
        auto const* const tuned_scheduler =
            dynamic_cast<policies::local_priority_tuned_scheduler<> const*>(
                scheduler);
        policies::scheduler_tuning_counters const* const counters =
            scheduler->get_tuning_counters();
        HPX_TEST(tuned_scheduler != nullptr && counters != nullptr);
        if (tuned_scheduler == nullptr || counters == nullptr)
            return {};

        auto const read = [&](step const c) {
            std::vector<std::vector<std::uint32_t>> values(
                workers, std::vector<std::uint32_t>(steps));
            for (std::size_t w = 0; w != workers; ++w)
            {
                for (std::size_t i = 0; i != steps; ++i)
                    values[w][i] = counters->get_step(w, c, i);
            }
            return values;
        };

        run_bursts(std::chrono::milliseconds(200));
        std::int64_t runs_before = 0;
        for (std::size_t w = 0; w != workers; ++w)
            runs_before += pool.get_fast_idle_runs(w).count;
        auto const sleeps_before = read(step::going_to_sleep);
        auto const spins_before = read(step::spin_found_work);
        run_bursts(std::chrono::seconds(1));

        effect e;
        e.sleeps = read(step::going_to_sleep);
        e.spins_found_work = read(step::spin_found_work);
        for (std::size_t w = 0; w != workers; ++w)
        {
            for (std::size_t i = 0; i != steps; ++i)
            {
                // the counters wrap around (see scheduler_tuning_counters)
                e.sleeps[w][i] -= sleeps_before[w][i];
                e.spins_found_work[w][i] -= spins_before[w][i];
            }
            e.fast_idle_runs += pool.get_fast_idle_runs(w).count;
            e.modes.push_back(
                static_cast<std::uint32_t>(scheduler->get_scheduler_mode(w)));
        }
        e.fast_idle_runs -= runs_before;

        auto const& parameters = tuned_scheduler->get_tuning_parameters();
        std::size_t const spin_id =
            parameters.find("hpx.min_idle_backoff_time");
        HPX_TEST(spin_id != policies::scheduler_tuning_parameters::npos);
        for (std::size_t w = 0; w != workers &&
            spin_id != policies::scheduler_tuning_parameters::npos;
            ++w)
        {
            e.spins.push_back(parameters.get<float>(w, spin_id));
        }
        return e;
    }

    // the mode and the fast idle rounds
    void check_mode(effect const& e, std::uint32_t const mode)
    {
        for (std::uint32_t const m : e.modes)
            HPX_TEST_EQ(m, mode);
        bool const fast_idle =
            (mode &
                static_cast<std::uint32_t>(
                    policies::scheduler_mode::fast_idle_mode)) != 0;
        std::cout << e.fast_idle_runs << " runs of fast idle rounds, mode "
                  << mode << std::endl;
        if (fast_idle)
            HPX_TEST_LT(std::int64_t(0), e.fast_idle_runs);
        else
            HPX_TEST_EQ(e.fast_idle_runs, std::int64_t(0));
    }

    // The spin at work: no sleep in a step shorter than the worker's spin
    // time, no spin that found work in a longer one. Returns the sleeps in
    // the given step, summed over the workers.
    std::uint32_t check_spin(effect const& e, std::size_t const step = 0)
    {
        std::uint32_t sleeps_in_step = 0;
        for (std::size_t w = 0; w != e.spins.size(); ++w)
        {
            std::uint32_t const spin_steps =
                policies::adaptive_spin_tuner::steps_of_spin_time(e.spins[w]);
            // a worker without a spin sleeps at once (rule 7 of
            // scheduling_policy), its steps counted from its time asleep
            std::cout << "worker " << w << ", spin time " << e.spins[w]
                      << " us, sleeps by step:";
            for (std::uint32_t const n : e.sleeps[w])
                std::cout << " " << n;
            std::cout << ", spins that found work by step:";
            for (std::uint32_t const n : e.spins_found_work[w])
                std::cout << " " << n;
            std::cout << std::endl;
            if (spin_steps == 0)
                continue;
            for (std::size_t i = 0; i != e.sleeps[w].size(); ++i)
            {
                if (i < spin_steps)
                {
                    HPX_TEST_MSG(e.sleeps[w][i] == 0,
                        "worker " + std::to_string(w) + " slept in step " +
                            std::to_string(i) + ", spin time " +
                            std::to_string(e.spins[w]));
                }
                else
                {
                    HPX_TEST_MSG(e.spins_found_work[w][i] == 0,
                        "worker " + std::to_string(w) + " spun in step " +
                            std::to_string(i) + ", spin time " +
                            std::to_string(e.spins[w]));
                }
            }
            sleeps_in_step += e.sleeps[w][step];
        }
        return sleeps_in_step;
    }

    // One thread creating small tasks, 10000 at a time, and waiting for each
    // in turn (as future_overhead's async WaitEach does), for 2 s after 0.2 s
    // of warm-up: the tasks per second. The workers run the tasks as they
    // come, and between them each waits for the next one, an idle period on
    // the path of the program.
    double rate()
    {
        using clock = std::chrono::steady_clock;
        auto const run_for = [](clock::duration const time) {
            constexpr std::size_t count = 10000;
            std::uint64_t tasks = 0;
            auto const end = clock::now() + time;
            while (clock::now() < end)
            {
                std::vector<hpx::future<void>> futures;
                futures.reserve(count);
                for (std::size_t i = 0; i != count; ++i)
                    futures.push_back(hpx::async([] {}));
                for (auto& f : futures)
                    f.get();
                tasks += count;
            }
            return tasks;
        };

        run_for(std::chrono::milliseconds(200));
        auto const start = clock::now();
        // about 20 updates of the tuner (every 100 ms by default)
        std::uint64_t const tasks = run_for(std::chrono::seconds(2));
        return static_cast<double>(tasks) /
            std::chrono::duration<double>(clock::now() - start).count();
    }

    // The workers of the default pool without a spin (a spin time of 1 us or
    // less: they sleep at once, rule 7 of scheduling_policy).
    std::size_t workers_without_spin()
    {
        auto const* const scheduler =
            dynamic_cast<policies::local_priority_tuned_scheduler<> const*>(
                hpx::resource::get_thread_pool("default").get_scheduler());
        HPX_TEST(scheduler != nullptr);
        if (scheduler == nullptr)
            return 0;
        auto const& parameters = scheduler->get_tuning_parameters();
        std::size_t const spin_id =
            parameters.find("hpx.min_idle_backoff_time");
        HPX_TEST(spin_id != policies::scheduler_tuning_parameters::npos);
        std::size_t without = 0;
        for (std::size_t w = 0; w != parameters.num_workers() &&
            spin_id != policies::scheduler_tuning_parameters::npos;
            ++w)
        {
            if (parameters.get<float>(w, spin_id) <= 1.0f)
                ++without;
        }
        return without;
    }

    // The adaptive tuner in fast idle mode, from the given configuration, on
    // the tasks of rate(), where each idle period is on the path of the
    // program: the rate, after printing it with the workers left without a
    // spin.
    double tuner_rate(std::vector<std::string> cfg, char const* what)
    {
        cfg.push_back("--hpx:ini=hpx.scheduler_tuner=adaptive-spin");
        cfg.push_back(mode_option(fast_idle_mode));
        double r = 0.0;
        std::size_t without = 0;
        run(cfg, cores(), [&] {
            r = rate();
            without = workers_without_spin();
        });
        std::cout << what << ", " << cores() << " workers: " << r
                  << " tasks/s, " << without << " workers without a spin"
                  << std::endl;
        return r;
    }
}    // namespace

int main(int, char* argv[])
{
    program = argv[0];

    // the tool's file: rows of the tuned scheduler with both tuners
    std::string const file = directory + "/idle_effect_e2e.ini";
    HPX_TEST_EQ(run_command('"' + std::string(HPX_TUNE_EXECUTABLE) +
                    "\" --idle --repeats 3 --idle-runs 2 --configuration " +
                    tuned + ":static --configuration " + tuned +
                    ":adaptive-spin --output \"" + file + '"'),
        0);
    std::string const config = "--hpx:config=" + file;
    std::size_t const workers = (std::min) (cores(), std::size_t(4));

    // 1: the default mode, with the tool's file: no fast idle rounds. Its
    // spin isn't checked: in normal mode a worker runs
    // hpx.max_idle_loop_count empty rounds (200000 by default, milliseconds)
    // before each step of its backoff, so in the silences of the bursts it
    // seldom gets to the steps
    std::cout << "1: the default mode, the tool's file" << std::endl;
    run({"--hpx:queuing=" + std::string(tuned),
            "--hpx:ini=hpx.scheduler_tuner=static", config},
        workers, [] {
            effect const e = observe();
            check_mode(e, default_mode);
        });

    // 2: fast idle mode from hpx.default_scheduler_mode (once read before
    // the configuration was known, so that every default pool ran in the
    // default mode): the mode of every worker, the fast idle rounds run
    std::cout << "2: fast idle mode, the tool's file" << std::endl;
    run({"--hpx:queuing=" + std::string(tuned),
            "--hpx:ini=hpx.scheduler_tuner=static", config,
            mode_option(fast_idle_mode)},
        workers, [] {
            effect const e = observe();
            check_mode(e, fast_idle_mode);
            check_spin(e);
        });

    // 3: a spin of 9 us from a file written by hand, 4 steps (1 to 8 us), in
    // fast idle mode: the workers sleep in step 4, which the default spin of
    // 50 us (6 steps) would spin through
    std::cout << "3: a spin of 9 us" << std::endl;
    std::string const short_spin = directory + "/idle_effect_e2e_spin.ini";
    write_file(short_spin,
        "[hpx.idle_tuning.local-priority-tuned-fifo.static]\n"
        "min_idle_backoff_time = 9\n");
    run({"--hpx:queuing=" + std::string(tuned),
            "--hpx:ini=hpx.scheduler_tuner=static",
            "--hpx:config=" + short_spin, mode_option(fast_idle_mode)},
        workers, [] {
            effect const e = observe();
            for (float const spin : e.spins)
                HPX_TEST_EQ(spin, 9.0f);
            HPX_TEST_LT(std::uint32_t(0), check_spin(e, 4));
        });

    // 4: the adaptive tuner where each idle period is on the path of the
    // program, from its defaults against the tool's file. A worker that stops
    // spinning there makes the program wait for its wake ups; with the
    // tool's file the tuner keeps every spin. On xeonw7 (32 workers) the
    // defaults reached 0.44 to 0.9 of the rate from the tool's file, the
    // earlier default spin_weight of 1 at most 0.08, with 31 of 32 workers
    // left without a spin. Below 8 workers it isn't checked: there a worker
    // without a spin hardly costs the rate.
    std::cout << "4: the adaptive tuner, idle periods on the path" << std::endl;
    double const from_file = tuner_rate(
        {"--hpx:queuing=" + std::string(tuned), config}, "4: the tool's file");
    double const from_defaults =
        tuner_rate({"--hpx:queuing=" + std::string(tuned)}, "4: the defaults");
    if (cores() < 8)
    {
        std::cout << "4: fewer than 8 workers, not checked" << std::endl;
    }
    else
    {
        HPX_TEST_MSG(5 * from_defaults >= from_file,
            "4: the defaults reached less than a fifth of the rate from the "
            "tool's file");
    }

    return hpx::util::report_errors();
}
