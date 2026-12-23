//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// How well task_size_chunk_size sizes a single loop over builtin elements: for
// each algorithm, number of elements and placement of the data, the run time
// with the cores and chunk size task_size_chunk_size chooses (with the
// configuration the application is given, for instance the file of hpx_tune)
// against the best of a sweep over the number of cores (1, 2, 4, ... and all)
// and the chunks per core (1, 2, 4, 8).
//
// The placements of the data before each timed run:
//   warm     the same loop ran right before with the same cores and chunks,
//            so each core finds its share in its own caches (where the rates
//            of a core's private cache levels are meant to apply)
//   foreign  all workers wrote the inputs right before, in blocks in the
//            reverse order of the workers, so the data is in other cores'
//            caches and the shared ones (a loop after one that ran on other
//            cores)
//   cold     all workers wrote a buffer of --evict_mb right before, so the
//            data is in memory
//
// The loops: copy, transform with std::plus, reduce with std::plus, equal,
// find (of a value that isn't there), min_element, max_element,
// minmax_element, count, replace, remove and unique (of a value that isn't
// there, or of neighbours that are never equal) on random doubles, equal on
// chars, merge of two sorted halves of random doubles, and count, replace,
// remove, unique and partition_copy on random 0s and 1s (the loops named
// ..._coin, whose comparisons are a coin flip). The loops that change their
// input (replace, remove, unique on 0s and 1s) get it back from the calling
// thread before each run. They run on a fork_join_executor, with
// --executor=suspending_fork_join on a suspending_fork_join_executor (both
// with the static schedule, so that the same shape puts the same chunks on
// the same workers), or with --executor=parallel on the parallel executor.
//
// Prints one CSV line per case and shape (the median time, the shortest time
// and the fraction of repetitions that took more than twice that), then per
// case the shape chosen, the best one and the time of the chosen over the
// best, and the geometric mean of that ratio per placement and per loop. The
// shapes of a case are timed in turns, one repetition of each after the
// other.
//
// With --per_element, prints instead the time per element of each loop on
// one core (the calling thread, the data warm in its caches where it fits)
// next to the run time per iteration task_size_chunk_size measures for it,
// to compare the run time of the elements' bytes with that of a nano task.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/numeric.hpp>
#include <hpx/program_options.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <iostream>
#include <map>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace ex = hpx::execution::experimental;

namespace {

    // the shape of a loop as the executor parameters decided it
    struct decision
    {
        std::size_t cores = 0;
        std::size_t chunk_size = 0;
        std::int64_t iteration_ps = 0;
    };

    // task_size_chunk_size, recording what it decides in the given decision
    // (a plain pointer: an algorithm may copy the parameters into each of its
    // chunks). Used in a run of its own, outside the timed ones, which use
    // task_size_chunk_size itself.
    struct recording_chunk_size
    {
        using uses_task_size = std::true_type;

        template <typename Executor, typename F>
        hpx::chrono::steady_duration measure_iteration(
            Executor&& exec, F&& f, std::size_t const count) const
        {
            auto const time = tscs.measure_iteration(exec, f, count);
            record->iteration_ps = time.as_picoseconds().count();
            return time;
        }

        template <typename Executor>
        std::size_t processing_units_count(Executor&& exec,
            hpx::chrono::steady_duration const& iteration_duration,
            std::size_t const count) const
        {
            record->cores =
                tscs.processing_units_count(exec, iteration_duration, count);
            return record->cores;
        }

        template <typename Executor>
        std::size_t get_chunk_size(Executor&& exec,
            hpx::chrono::steady_duration const& iteration_duration,
            std::size_t const cores, std::size_t const count) const
        {
            record->chunk_size =
                tscs.get_chunk_size(exec, iteration_duration, cores, count);
            return record->chunk_size;
        }

        ex::task_size_chunk_size tscs;
        decision* record = nullptr;
    };

    // a given shape: the cores and the chunk size, whatever the loop body
    struct fixed_shape
    {
        using uses_task_size = std::true_type;

        template <typename Executor, typename F>
        hpx::chrono::steady_duration measure_iteration(
            Executor&&, F&&, std::size_t) const
        {
            return std::chrono::nanoseconds(1);
        }

        template <typename Executor>
        std::size_t processing_units_count(
            Executor&&, hpx::chrono::steady_duration const&, std::size_t) const
        {
            return cores;
        }

        template <typename Executor>
        std::size_t get_chunk_size(Executor&&,
            hpx::chrono::steady_duration const&, std::size_t, std::size_t) const
        {
            return chunk_size;
        }

        std::size_t cores;
        std::size_t chunk_size;
    };
}    // namespace

template <>
struct hpx::execution::experimental::is_executor_parameters<
    recording_chunk_size> : std::true_type
{
};

template <>
struct hpx::execution::experimental::is_executor_parameters<fixed_shape>
  : std::true_type
{
};

namespace {

    struct config
    {
        std::chrono::milliseconds time_per_case;
        std::size_t min_reps;
        std::size_t max_reps;
        std::size_t evict_bytes;
        std::chrono::milliseconds warmup;
        std::chrono::microseconds pause;
    };

    enum class placement
    {
        warm,
        foreign,
        cold
    };

    char const* placement_name(placement const p)
    {
        switch (p)
        {
        case placement::warm:
            return "warm";
        case placement::foreign:
            return "foreign";
        default:
            return "cold";
        }
    }

    // the data of a loop: inputs a and b (and their values, to write them
    // back), the outputs c and rest, chars for equal on chars
    struct data
    {
        explicit data(std::size_t const n)
          : a(n)
          , b(n)
          , c(n)
          , rest(n)
          , chars_a(n, 'a')
          , chars_b(n, 'a')
          , coin(n)
        {
            std::mt19937_64 gen(42);
            std::uniform_real_distribution<double> dist(0.0, 1.0);
            for (auto& x : a)
                x = dist(gen);
            b = a;
            // merge: two sorted halves of random values
            auto const half = static_cast<std::ptrdiff_t>(n / 2);
            std::sort(b.begin(), b.begin() + half);
            std::sort(b.begin() + half, b.end());
            sorted_b = b;
            values_a = a;
            std::bernoulli_distribution flip(0.5);
            for (auto& x : coin)
                x = flip(gen) ? 1.0 : 0.0;
            values_coin = coin;
        }

        std::vector<double> a, b, c;
        std::vector<double> rest;
        std::vector<double> values_a, sorted_b;
        std::vector<char> chars_a, chars_b;
        std::vector<double> coin, values_coin;
    };

    // the loops that change their input
    bool changes_input(std::string const& name)
    {
        return name == "replace_coin" || name == "remove_coin" ||
            name == "unique_coin";
    }

    // gives a loop that changes its input its values back
    void restore(std::string const& name, data& d)
    {
        if (changes_input(name))
            std::copy(
                d.values_coin.begin(), d.values_coin.end(), d.coin.begin());
    }

    // writes the given ranges with all workers, worker i the block that
    // worker workers - 1 - i reads in a loop of all of them; gives the coin
    // its values back as well (see restore)
    template <typename Exec>
    void write_foreign(Exec& exec, std::size_t const workers, data& d)
    {
        std::size_t const n = d.a.size();
        hpx::experimental::for_loop(
            hpx::execution::par.on(exec).with(ex::static_chunk_size(1)),
            std::size_t(0), workers, [&](std::size_t const i) {
                std::size_t const block = workers - 1 - i;
                auto const first =
                    static_cast<std::ptrdiff_t>(n * block / workers);
                auto const last =
                    static_cast<std::ptrdiff_t>(n * (block + 1) / workers);
                std::copy(d.values_a.begin() + first, d.values_a.begin() + last,
                    d.a.begin() + first);
                std::copy(d.sorted_b.begin() + first, d.sorted_b.begin() + last,
                    d.b.begin() + first);
                std::fill(
                    d.chars_a.begin() + first, d.chars_a.begin() + last, 'a');
                std::fill(
                    d.chars_b.begin() + first, d.chars_b.begin() + last, 'a');
                std::copy(d.values_coin.begin() + first,
                    d.values_coin.begin() + last, d.coin.begin() + first);
            });
    }

    // writes the eviction buffer with all workers
    template <typename Exec>
    void evict(Exec& exec, std::size_t const workers, std::vector<char>& buffer,
        char const value)
    {
        std::size_t const n = buffer.size();
        hpx::experimental::for_loop(
            hpx::execution::par.on(exec).with(ex::static_chunk_size(1)),
            std::size_t(0), workers, [&](std::size_t const i) {
                auto const first = static_cast<std::ptrdiff_t>(n * i / workers);
                auto const last =
                    static_cast<std::ptrdiff_t>(n * (i + 1) / workers);
                std::fill(buffer.begin() + first, buffer.begin() + last, value);
            });
    }

    // runs the loop of the given name with the given policy
    template <typename Policy>
    void run_loop(std::string const& name, Policy const& policy, data& d)
    {
        auto const half = static_cast<std::ptrdiff_t>(d.a.size() / 2);
        if (name == "copy")
        {
            hpx::copy(policy, d.a.begin(), d.a.end(), d.c.begin());
        }
        else if (name == "transform_plus")
        {
            hpx::transform(policy, d.a.begin(), d.a.end(), d.b.begin(),
                d.c.begin(), std::plus<>());
        }
        else if (name == "reduce_plus")
        {
            double const volatile sum =
                hpx::reduce(policy, d.a.begin(), d.a.end(), 0.0, std::plus<>());
            (void) sum;
        }
        else if (name == "equal")
        {
            bool const volatile same =
                hpx::equal(policy, d.a.begin(), d.a.end(), d.a.begin());
            (void) same;
        }
        else if (name == "equal_char")
        {
            bool const volatile same = hpx::equal(
                policy, d.chars_a.begin(), d.chars_a.end(), d.chars_b.begin());
            (void) same;
        }
        else if (name == "find")
        {
            bool const volatile found =
                hpx::find(policy, d.a.begin(), d.a.end(), -1.0) != d.a.end();
            (void) found;
        }
        else if (name == "minmax_element")
        {
            auto const r = hpx::minmax_element(policy, d.a.begin(), d.a.end());
            double const volatile m = *r.min;
            (void) m;
        }
        else if (name == "merge")
        {
            hpx::merge(policy, d.b.begin(), d.b.begin() + half,
                d.b.begin() + half, d.b.end(), d.c.begin());
        }
        else if (name == "min_element")
        {
            double const volatile m =
                *hpx::min_element(policy, d.a.begin(), d.a.end());
            (void) m;
        }
        else if (name == "max_element")
        {
            double const volatile m =
                *hpx::max_element(policy, d.a.begin(), d.a.end());
            (void) m;
        }
        else if (name == "count")
        {
            auto const volatile k =
                hpx::count(policy, d.a.begin(), d.a.end(), -1.0);
            (void) k;
        }
        else if (name == "count_coin")
        {
            auto const volatile k =
                hpx::count(policy, d.coin.begin(), d.coin.end(), 1.0);
            (void) k;
        }
        else if (name == "replace")
        {
            hpx::replace(policy, d.a.begin(), d.a.end(), -1.0, -2.0);
        }
        else if (name == "replace_coin")
        {
            hpx::replace(policy, d.coin.begin(), d.coin.end(), 1.0, 2.0);
        }
        else if (name == "remove")
        {
            bool const volatile end =
                hpx::remove(policy, d.a.begin(), d.a.end(), -1.0) == d.a.end();
            (void) end;
        }
        else if (name == "remove_coin")
        {
            bool const volatile end = hpx::remove(policy, d.coin.begin(),
                                          d.coin.end(), 1.0) == d.coin.end();
            (void) end;
        }
        else if (name == "partition_copy_coin")
        {
            auto const ends = hpx::partition_copy(policy, d.coin.begin(),
                d.coin.end(), d.c.begin(), d.rest.begin(),
                hpx::bind_back(std::equal_to<>(), 1.0));
            bool const volatile all = ends.first == d.c.end();
            (void) all;
        }
        else if (name == "unique")
        {
            bool const volatile end =
                hpx::unique(policy, d.a.begin(), d.a.end()) == d.a.end();
            (void) end;
        }
        else if (name == "unique_coin")
        {
            bool const volatile end = hpx::unique(policy, d.coin.begin(),
                                          d.coin.end()) == d.coin.end();
            (void) end;
        }
        else
        {
            throw std::invalid_argument("unknown loop: " + name);
        }
    }

    // the times of a shape: one per repetition
    struct shape_times
    {
        std::string kind;    // chosen or fixed
        std::size_t cores;
        std::size_t chunk;
        std::function<void(data&)> run;
        std::vector<double> times = {};

        double median() const
        {
            std::vector<double> sorted = times;
            std::sort(sorted.begin(), sorted.end());
            std::size_t const middle = sorted.size() / 2;
            return sorted.size() % 2 != 0 ?
                sorted[middle] :
                (sorted[middle - 1] + sorted[middle]) / 2.0;
        }

        double minimum() const
        {
            return *std::min_element(times.begin(), times.end());
        }

        // the repetitions that took more than twice the shortest one
        double slow_fraction() const
        {
            double const limit = 2.0 * minimum();
            return static_cast<double>(std::count_if(times.begin(), times.end(),
                       [&](double t) { return t > limit; })) /
                static_cast<double>(times.size());
        }
    };

    struct case_result
    {
        std::string loop;
        std::size_t elements;
        placement where;
        decision chosen;
        double chosen_us;
        std::size_t best_cores;
        std::size_t best_chunk;
        double best_us;
    };

    // Times the loop with the chosen shape and each fixed shape, in turns:
    // each repetition runs every shape once (placing the data before each),
    // so that a state of the workers that lasts (for instance workers that
    // suspended and have to be woken up) hits all shapes alike.
    template <typename Exec>
    case_result run_case(config const& cfg, Exec& exec,
        std::size_t const workers, std::string const& name,
        std::size_t const elements, placement const where, data& d,
        std::vector<char>& buffer)
    {
        auto const base = hpx::execution::par.on(exec);

        // what task_size_chunk_size decides, in an untimed run
        case_result result{name, elements, where, {}, 0.0, 0, 0, 0.0};
        recording_chunk_size const recording{{}, &result.chosen};
        restore(name, d);
        run_loop(name, base.with(recording), d);

        std::vector<shape_times> shapes;
        shapes.push_back({"chosen", result.chosen.cores,
            result.chosen.chunk_size, [&, base](data& dd) {
                run_loop(name, base.with(ex::task_size_chunk_size()), dd);
            }});

        std::vector<std::size_t> core_counts;
        for (std::size_t cores = 1; cores < workers; cores *= 2)
            core_counts.push_back(cores);
        core_counts.push_back(workers);
        for (std::size_t const cores : core_counts)
        {
            for (std::size_t const cpc :
                std::initializer_list<std::size_t>{1, 2, 4, 8})
            {
                if (cores == 1 && cpc != 1)
                    continue;
                std::size_t const chunks = cores * cpc;
                std::size_t const chunk =
                    cores == 1 ? elements : (elements + chunks - 1) / chunks;
                shapes.push_back(
                    {"fixed", cores, chunk, [&, base, cores, chunk](data& dd) {
                         run_loop(
                             name, base.with(fixed_shape{cores, chunk}), dd);
                     }});
            }
        }

        auto const start = std::chrono::steady_clock::now();
        auto const time_for_all = cfg.time_per_case *
            static_cast<std::chrono::milliseconds::rep>(shapes.size());
        char value = 0;
        for (std::size_t reps = 0; reps < cfg.min_reps ||
            (reps < cfg.max_reps &&
                std::chrono::steady_clock::now() - start < time_for_all);
            ++reps)
        {
            for (shape_times& shape : shapes)
            {
                // a loop that changes its input gets its values back before
                // the data is placed, so that the timed loop reads them where
                // the placement put them
                switch (where)
                {
                case placement::warm:
                    restore(name, d);
                    shape.run(d);
                    restore(name, d);
                    break;
                case placement::foreign:
                    write_foreign(exec, workers, d);
                    break;
                case placement::cold:
                    restore(name, d);
                    evict(exec, workers, buffer, ++value);
                    break;
                }

                // a pause before the loop, for instance longer than the
                // workers of the suspending fork-join executor spin
                if (cfg.pause.count() > 0)
                    hpx::this_thread::sleep_for(cfg.pause);
                auto const t0 = std::chrono::steady_clock::now();
                shape.run(d);
                shape.times.push_back(std::chrono::duration<double, std::micro>(
                    std::chrono::steady_clock::now() - t0)
                        .count());
            }
        }

        result.chosen_us = shapes.front().median();
        result.best_us = result.chosen_us;
        result.best_cores = result.chosen.cores;
        result.best_chunk = result.chosen.chunk_size;
        for (shape_times const& shape : shapes)
        {
            double const us = shape.median();
            std::cout << name << ',' << elements << ',' << placement_name(where)
                      << ',' << shape.kind << ',' << shape.cores << ','
                      << shape.chunk << ',' << us << ',' << shape.minimum()
                      << ',' << shape.slow_fraction() << std::endl;
            if (shape.kind == "fixed" && us < result.best_us)
            {
                result.best_us = us;
                result.best_cores = shape.cores;
                result.best_chunk = shape.chunk;
            }
        }
        return result;
    }

    void print_summary(std::vector<case_result> const& results)
    {
        std::cout << "\nloop,elements,placement,iteration_ps,chosen_cores,"
                     "chosen_chunk,chosen_us,best_cores,best_chunk,best_us,"
                     "chosen_over_best"
                  << std::endl;
        std::map<std::string, std::pair<double, std::size_t>> by_placement,
            by_loop;
        for (case_result const& r : results)
        {
            double const ratio = r.chosen_us / r.best_us;
            std::cout << r.loop << ',' << r.elements << ','
                      << placement_name(r.where) << ',' << r.chosen.iteration_ps
                      << ',' << r.chosen.cores << ',' << r.chosen.chunk_size
                      << ',' << r.chosen_us << ',' << r.best_cores << ','
                      << r.best_chunk << ',' << r.best_us << ',' << ratio
                      << std::endl;
            auto& p = by_placement[placement_name(r.where)];
            p.first += std::log(ratio);
            ++p.second;
            auto& l = by_loop[r.loop];
            l.first += std::log(ratio);
            ++l.second;
        }

        std::cout << "\ngeomean of chosen over best" << std::endl;
        for (auto const& [key, value] : by_placement)
            std::cout << key << ','
                      << std::exp(
                             value.first / static_cast<double>(value.second))
                      << std::endl;
        for (auto const& [key, value] : by_loop)
            std::cout << key << ','
                      << std::exp(
                             value.first / static_cast<double>(value.second))
                      << std::endl;
    }

    std::vector<std::string> split(std::string const& list)
    {
        std::vector<std::string> items;
        std::stringstream in(list);
        std::string item;
        while (std::getline(in, item, ','))
        {
            if (!item.empty())
                items.push_back(item);
        }
        return items;
    }

    // runs the loops round-robin with task_size_chunk_size for the time
    // given, so that the first case doesn't pay for the start of the
    // executor's workers, the first touch of the data and the clock speed
    // going up
    template <typename Exec>
    void warm_up(config const& cfg, Exec& exec,
        std::vector<std::string> const& loops, std::size_t const elements)
    {
        data d(elements);
        auto const policy =
            hpx::execution::par.on(exec).with(ex::task_size_chunk_size());
        auto const start = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - start < cfg.warmup)
        {
            for (std::string const& name : loops)
            {
                restore(name, d);
                run_loop(name, policy, d);
            }
        }
    }

    // the time per element of each loop on one core, next to the run time
    // per iteration task_size_chunk_size measures for it
    template <typename Exec>
    void run_per_element(config const& cfg, Exec& exec,
        std::vector<std::string> const& loops,
        std::vector<std::size_t> const& sizes)
    {
        if (!sizes.empty())
            warm_up(cfg, exec, loops, sizes.back());
        std::cout << "loop,elements,ns_per_element,measured_iteration_ns"
                  << std::endl;
        for (std::size_t const elements : sizes)
        {
            data d(elements);
            for (std::string const& name : loops)
            {
                auto const base = hpx::execution::par.on(exec);

                decision chosen;
                recording_chunk_size const recording{{}, &chosen};
                restore(name, d);
                run_loop(name, base.with(recording), d);

                auto const one_core = base.with(fixed_shape{1, elements});
                std::vector<double> times;
                auto const start = std::chrono::steady_clock::now();
                while (times.size() < cfg.min_reps ||
                    (times.size() < cfg.max_reps &&
                        std::chrono::steady_clock::now() - start <
                            cfg.time_per_case))
                {
                    restore(name, d);
                    // warm: the same loop on the same core first
                    run_loop(name, one_core, d);
                    restore(name, d);
                    if (cfg.pause.count() > 0)
                        hpx::this_thread::sleep_for(cfg.pause);
                    auto const t0 = std::chrono::steady_clock::now();
                    run_loop(name, one_core, d);
                    times.push_back(std::chrono::duration<double, std::nano>(
                        std::chrono::steady_clock::now() - t0)
                            .count());
                }
                std::sort(times.begin(), times.end());
                std::cout << name << ',' << elements << ','
                          << times[times.size() / 2] /
                        static_cast<double>(elements)
                          << ','
                          << static_cast<double>(chosen.iteration_ps) / 1000.0
                          << std::endl;
            }
        }
    }

    template <typename Exec>
    void run_all(config const& cfg, Exec& exec,
        std::vector<std::string> const& loops,
        std::vector<std::size_t> const& sizes,
        std::vector<placement> const& placements)
    {
        std::size_t const workers = hpx::get_num_worker_threads();
        bool const any_cold = std::find(placements.begin(), placements.end(),
                                  placement::cold) != placements.end();
        std::vector<char> buffer(any_cold ? cfg.evict_bytes : 0);

        if (!sizes.empty())
            warm_up(cfg, exec, loops, sizes.back());
        std::cout << "loop,elements,placement,shape,cores,chunk,median_us,"
                     "min_us,slow_fraction"
                  << std::endl;
        std::vector<case_result> results;
        for (std::size_t const elements : sizes)
        {
            data d(elements);
            for (std::string const& name : loops)
            {
                for (placement const where : placements)
                {
                    results.push_back(run_case(
                        cfg, exec, workers, name, elements, where, d, buffer));
                }
            }
        }
        print_summary(results);
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    // at least one sample per case, for its median
    config const cfg{
        std::chrono::milliseconds(vm["time_per_case_ms"].as<int>()),
        (std::max) (vm["min_reps"].as<std::size_t>(), std::size_t(1)),
        vm["max_reps"].as<std::size_t>(),
        vm["evict_mb"].as<std::size_t>() << 20,
        std::chrono::milliseconds(vm["warmup_ms"].as<int>()),
        std::chrono::microseconds(vm["pause_us"].as<int>())};

    std::vector<std::string> const loops = split(vm["loops"].as<std::string>());
    std::vector<std::size_t> sizes;
    for (std::string const& s : split(vm["elements"].as<std::string>()))
    {
        // min_element and its kind dereference their result
        auto const elements = static_cast<std::size_t>(std::stoull(s));
        if (elements == 0)
        {
            std::cerr << "the numbers of elements must be positive"
                      << std::endl;
            return hpx::local::finalize();
        }
        sizes.push_back(elements);
    }
    std::vector<placement> placements;
    for (std::string const& s : split(vm["placements"].as<std::string>()))
    {
        placements.push_back(s == "warm" ? placement::warm :
                s == "foreign"           ? placement::foreign :
                                           placement::cold);
    }

    // the fork-join executors with the static schedule, so that the same
    // shape puts the same chunks on the same workers
    std::string const executor = vm["executor"].as<std::string>();
    bool const per_element = vm.count("per_element") != 0;
    auto const run = [&](auto& exec) {
        if (per_element)
            run_per_element(cfg, exec, loops, sizes);
        else
            run_all(cfg, exec, loops, sizes, placements);
    };
    if (executor == "parallel")
    {
        hpx::execution::parallel_executor exec;
        run(exec);
    }
    else if (executor == "suspending_fork_join")
    {
        int const spin_us = vm["spin_us"].as<int>();
        ex::suspending_fork_join_executor exec(
            hpx::threads::thread_priority::default_,
            hpx::threads::thread_stacksize::small_,
            ex::suspending_fork_join_executor::loop_schedule::static_,
            spin_us < 0 ?
                ex::suspending_fork_join_executor::default_spin_duration :
                std::chrono::nanoseconds(std::chrono::microseconds(spin_us)));
        run(exec);
    }
    else if (executor == "fork_join")
    {
        ex::fork_join_executor exec(hpx::threads::thread_priority::bound,
            hpx::threads::thread_stacksize::small_,
            ex::fork_join_executor::loop_schedule::static_);
        run(exec);
    }
    else
    {
        std::cerr << "unknown executor: " << executor << std::endl;
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;

    options_description desc_commandline(
        "usage: " HPX_APPLICATION_STRING " [options]");

    // clang-format off
    desc_commandline.add_options()
        ("loops", value<std::string>()->default_value(
            "copy,transform_plus,reduce_plus,equal,equal_char,find,"
            "min_element,max_element,minmax_element,merge,count,replace,"
            "remove,unique,count_coin,replace_coin,remove_coin,unique_coin,"
            "partition_copy_coin"),
            "the loops to run, separated by commas")
        ("elements", value<std::string>()->default_value(
            "16384,65536,262144,1048576,4194304"),
            "the numbers of elements, separated by commas")
        ("placements", value<std::string>()->default_value("warm,foreign,cold"),
            "the placements of the data, separated by commas")
        ("executor", value<std::string>()->default_value("fork_join"),
            "fork_join, suspending_fork_join or parallel (default: fork_join)")
        ("time_per_case_ms", value<int>()->default_value(100),
            "time to repeat each loop and shape for, in milliseconds "
            "(default: 100)")
        ("min_reps", value<std::size_t>()->default_value(5),
            "minimal number of repetitions, at least 1 (default: 5)")
        ("max_reps", value<std::size_t>()->default_value(200),
            "maximal number of repetitions (default: 200)")
        ("spin_us", value<int>()->default_value(-1),
            "the time the workers of the suspending fork-join executor spin "
            "before they suspend, in microseconds (default: the executor's)")
        ("pause_us", value<int>()->default_value(0),
            "a pause before each timed loop, in microseconds (default: none)")
        ("warmup_ms", value<int>()->default_value(500),
            "time to run the loops for before the first case, in "
            "milliseconds (default: 500)")
        ("per_element",
            "print the time per element of each loop on one core instead")
        ("evict_mb", value<std::size_t>()->default_value(256),
            "the buffer written to evict the caches for the cold placement, "
            "in megabytes (default: 256)")
        ;
    // clang-format on

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;

    return hpx::local::init(hpx_main, argc, argv, init_args);
}
