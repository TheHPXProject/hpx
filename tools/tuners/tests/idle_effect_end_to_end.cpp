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
#include <hpx/modules/format.hpp>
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

    // the text in double quotes, an argument of a command line
    std::string quote_text(std::string const& text)
    {
        return '"' + text + '"';
    }

    int run_command(std::string command)
    {
#if defined(_WIN32)
        // cmd.exe drops the first and the last quote of a command that
        // starts with one
        command = quote_text(command);
#endif
        hpx::util::format_to(std::cout, "running: {}\n", command) << std::flush;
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
    void run(
        std::vector<std::string> options, std::string const& workers, F&& f)
    {
        options.insert(options.begin(), program);
        options.push_back("--hpx:threads=" + workers);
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

    template <typename F>
    void run(std::vector<std::string> options, std::size_t const workers, F&& f)
    {
        run(HPX_MOVE(options), std::to_string(workers), HPX_FORWARD(F, f));
    }

    std::string mode_option(std::uint32_t const mode)
    {
        return hpx::util::format(
            "--hpx:ini=hpx.default_scheduler_mode={}", mode);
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
        hpx::util::format_to(std::cout,
            "{} runs of fast idle rounds, mode {}\n", e.fast_idle_runs, mode)
            << std::flush;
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
            hpx::util::format_to(std::cout,
                "worker {}, spin time {:g} us, sleeps by step: {}, spins that "
                "found work by step: {}\n",
                w, static_cast<double>(e.spins[w]),
                hpx::util::format_join(e.sleeps[w], " "),
                hpx::util::format_join(e.spins_found_work[w], " "))
                << std::flush;
            if (spin_steps == 0)
                continue;
            for (std::size_t i = 0; i != e.sleeps[w].size(); ++i)
            {
                if (i < spin_steps)
                {
                    HPX_TEST_MSG(e.sleeps[w][i] == 0,
                        hpx::util::format("worker {} slept in step {}, spin "
                                          "time {:g}",
                            w, i, static_cast<double>(e.spins[w])));
                }
                else
                {
                    HPX_TEST_MSG(e.spins_found_work[w][i] == 0,
                        hpx::util::format("worker {} spun in step {}, spin "
                                          "time {:g}",
                            w, i, static_cast<double>(e.spins[w])));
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

    // Which workers of the default pool have no spin (a spin time of 1 us or
    // less: they sleep at once, rule 7 of scheduling_policy). The settings
    // are atomics, so any thread may read them while the pool runs.
    std::vector<bool> without_spin(
        policies::scheduler_tuning_parameters const& parameters,
        std::size_t const spin_id)
    {
        std::vector<bool> without(parameters.num_workers());
        for (std::size_t w = 0; w != without.size(); ++w)
            without[w] = parameters.get<float>(w, spin_id) <= 1.0f;
        return without;
    }

    // what the adaptive tuner did on the tasks of rate()
    struct tuner_state
    {
        std::size_t workers = 0;
        double rate = 0.0;
        // without a spin at the end, and at every one of the samples of the
        // run's second second (every 100 ms, about one update of the tuner
        // each): those stayed asleep at once
        std::size_t without_at_end = 0;
        std::size_t without_throughout = 0;
    };

    // The adaptive tuner in fast idle mode, from the given configuration, on
    // the tasks of rate(), where each idle period is on the path of the
    // program, on all cores (one worker per core): a worker that stops
    // spinning there makes the program wait for its wake ups, which shows
    // the more the more workers there are. Printed with what.
    tuner_state observe_tuner(std::vector<std::string> cfg, char const* what)
    {
        cfg.push_back("--hpx:ini=hpx.scheduler_tuner=adaptive-spin");
        cfg.push_back(mode_option(fast_idle_mode));
        tuner_state state;
        run(cfg, "cores", [&] {
            auto const* const scheduler =
                dynamic_cast<policies::local_priority_tuned_scheduler<> const*>(
                    hpx::resource::get_thread_pool("default").get_scheduler());
            HPX_TEST(scheduler != nullptr);
            if (scheduler == nullptr)
                return;
            auto const& parameters = scheduler->get_tuning_parameters();
            std::size_t const spin_id =
                parameters.find("hpx.min_idle_backoff_time");
            HPX_TEST(spin_id != policies::scheduler_tuning_parameters::npos);
            if (spin_id == policies::scheduler_tuning_parameters::npos)
                return;
            state.workers = parameters.num_workers();

            // rate() warms up for 0.2 s and runs for 2 s: sample its second
            // second from a thread of its own
            std::vector<bool> throughout(state.workers, true);
            std::thread sampler([&] {
                std::this_thread::sleep_for(std::chrono::milliseconds(1250));
                for (int i = 0; i != 10; ++i)
                {
                    std::vector<bool> const now =
                        without_spin(parameters, spin_id);
                    for (std::size_t w = 0; w != state.workers; ++w)
                        throughout[w] = throughout[w] && now[w];
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
            });
            state.rate = rate();
            sampler.join();
            std::vector<bool> const end = without_spin(parameters, spin_id);
            state.without_at_end = std::count(end.begin(), end.end(), true);
            state.without_throughout =
                std::count(throughout.begin(), throughout.end(), true);
        });
        hpx::util::format_to(std::cout,
            "{}, {} workers: {:g} tasks/s, {} workers without a spin at the "
            "end, {} throughout the last second\n",
            what, state.workers, state.rate, state.without_at_end,
            state.without_throughout)
            << std::flush;
        return state;
    }

    // At most half of the workers may stay without a spin through the last
    // second; below 8 workers it isn't checked, since there a worker without a
    // spin hardly costs the rate.
    void check_tuner(tuner_state const& state, char const* what)
    {
        if (state.workers < 8)
        {
            hpx::util::format_to(
                std::cout, "{}: fewer than 8 workers, not checked\n", what)
                << std::flush;
            return;
        }
        HPX_TEST_MSG(2 * state.without_throughout <= state.workers,
            hpx::util::format("{}: more than half of the workers stayed "
                              "without a spin through the last second",
                what));
    }
}    // namespace

int main(int, char* argv[])
{
    program = argv[0];

    // the tool's file: rows of the tuned scheduler with both tuners
    std::string const file = directory + "/idle_effect_e2e.ini";
    HPX_TEST_EQ(
        run_command(hpx::util::format(
            "{} --idle --repeats 3 --idle-runs 2 --configuration "
            "{}:static --configuration {}:adaptive-spin --output {}",
            quote_text(HPX_TUNE_EXECUTABLE), tuned, tuned, quote_text(file))),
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
    // program, from the tool's file and from its defaults, on all cores. In
    // its trap most workers stop spinning and stay so: their idle periods
    // look long because they sleep, and the program waits for their wake
    // ups. Out of it a worker that stops spinning comes back. So the check
    // is the workers that stay without a spin through the last second, not
    // the rate, which varies several times between runs and machines (the
    // trap cost a factor of 12 at 32 workers on one machine and 1.1 on
    // another). The rate is printed for information.
    std::cout << "4: the adaptive tuner, idle periods on the path" << std::endl;
    check_tuner(observe_tuner({"--hpx:queuing=" + std::string(tuned), config},
                    "4: the tool's file"),
        "4: the tool's file");
    check_tuner(observe_tuner(
                    {"--hpx:queuing=" + std::string(tuned)}, "4: the defaults"),
        "4: the defaults");

    return hpx::util::report_errors();
}
