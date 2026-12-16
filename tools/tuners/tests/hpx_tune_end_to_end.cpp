//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An end-to-end test of hpx_tune's chunk and memory areas: one run of the
// tool writes a file with both kinds of values (the minimal chunk time per
// executor and pool size and its costs of a core and of starting the cores,
// the copy and in-place rates of the shared last cache level and of memory),
// the runtime is started with it, and library loops on doubles (hpx::copy,
// hpx::transform with std::plus, hpx::transform with std::negate into its
// input) whose whole footprint fits the shared level or doesn't are
// observed through a parameters object that forwards to
// task_size_chunk_size and records its decisions: the bytes of an element
// and the ones it touches, the time of an iteration, the cores and the chunk
// size. They have to be
// the ones the file's values give. A second process of this test, started without the
// file, checks that the same loops decide with HPX's compiled-in defaults.
// The test checks that HPX applies the values, not whether they are good for
// the machine.
//
// HPX_TUNE_EXECUTABLE and HPX_TUNE_TEST_DIRECTORY are set by CMake.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/topology.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace ex = hpx::execution::experimental;

namespace {

    std::string const areas_file =
        std::string(HPX_TUNE_TEST_DIRECTORY) + "/hpx_tune_end_to_end.ini";

    // the pool size of the test, as for the chunk area's smoke test
    constexpr std::size_t pool_size = 2;

    // HPX's compiled-in defaults (task_size_chunk_size_defaults.cpp)
    constexpr std::int64_t default_min_chunk_time_ps = 2'500'000;
    constexpr std::size_t default_chunks_per_core = 8;
    constexpr std::size_t default_copy_bytes_per_ns = 16;

    // the option that makes this test the process started without the file
    char const* const defaults_option = "--end-to-end-defaults";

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

    ///////////////////////////////////////////////////////////////////////////
    // What a loop decided, as task_size_chunk_size returned it to the
    // algorithm.
    struct decision
    {
        std::size_t bytes = 0;
        std::size_t footprint = 0;
        std::int64_t iteration_ps = 0;
        std::size_t cores = 0;
        std::size_t chunk_size = 0;
    };

    // A parameters object that forwards to task_size_chunk_size and records
    // its decisions. It is copied with the policy, so the record is shared.
    struct recording_chunk_size
    {
        using uses_task_size = std::true_type;

        template <typename Executor, typename F>
        hpx::chrono::steady_duration measure_iteration(
            Executor&& exec, F&& f, std::size_t const count) const
        {
            record->bytes =
                hpx::traits::get_task_bytes<std::decay_t<F>>::call(f);
            record->footprint =
                hpx::traits::get_task_footprint<std::decay_t<F>>::call(f);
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
        std::shared_ptr<decision> record = std::make_shared<decision>();
    };
}    // namespace

template <>
struct hpx::execution::experimental::is_executor_parameters<
    recording_chunk_size> : std::true_type
{
};

namespace {

    ///////////////////////////////////////////////////////////////////////////
    // The values the decision is computed from: the rates by the loop's
    // footprint, the minimal chunk time, the chunks per core and the costs of
    // the fork-join executor.
    struct values
    {
        // the size of the shared last level (0 if there is none) and its
        // rates, the memory rates (copies and changes in place); without
        // rates copy_bytes_per_ns for every footprint
        bool rates = false;
        std::size_t shared_size = 0;
        std::size_t shared_rate = default_copy_bytes_per_ns;
        std::size_t memory_rate = default_copy_bytes_per_ns;
        std::size_t shared_in_place = default_copy_bytes_per_ns;
        std::size_t memory_in_place = default_copy_bytes_per_ns;
        std::size_t copy_bytes_per_ns = default_copy_bytes_per_ns;
        std::int64_t min_chunk_time_ps = default_min_chunk_time_ps;
        std::size_t chunks_per_core = default_chunks_per_core;
        std::int64_t core_cost_ns = 0;
        std::int64_t start_cost_ns = 0;
        std::int64_t continuation_cost_ns = 0;

        std::size_t rate(
            std::size_t const footprint, bool const in_place = false) const
        {
            if (!rates)
                return copy_bytes_per_ns;
            if (shared_size != 0 && footprint <= shared_size)
                return in_place ? shared_in_place : shared_rate;
            return in_place ? memory_in_place : memory_rate;
        }

        // 1 for a footprint that fits the shared level, 2 for memory, 0
        // without rates
        int level(std::size_t const footprint) const
        {
            if (!rates)
                return 0;
            return shared_size != 0 && footprint <= shared_size ? 1 : 2;
        }
    };

    std::size_t config_size(std::string const& key, std::size_t const value)
    {
        std::string const entry = hpx::get_config_entry(key, "");
        if (entry.empty())
            return value;
        return std::stoul(entry);
    }

    // a rate of the file, 0 if it has none or one the runtime ignores
    std::size_t config_rate(std::string const& key)
    {
        std::size_t const rate = config_size(key, 0);
        return rate > 4096 ? 0 : rate;
    }

    // The shared last level as the runtime finds it: the last level up to
    // L3 above the first processing unit, if the cores of the workers share
    // it; its level and size, {0, 0} if there is none.
    std::pair<int, std::size_t> shared_cache()
    {
        auto const& topo = hpx::threads::get_topology();
        for (int level = 3; level >= 1; --level)
        {
            hpx::threads::cache_info const info = topo.get_cache_info(0, level);
            if (info.size != 0 && info.cores != 0)
            {
                bool const shared = hpx::execution::experimental::detail::
                    is_cache_shared_by_pool(info.cores,
                        hpx::resource::get_partitioner()
                            .get_num_worker_cores());
                return shared ? std::make_pair(level, info.size) :
                                std::make_pair(0, std::size_t(0));
            }
        }
        return {0, 0};
    }

    // the largest cache up to L3 above the first processing unit, 0 if none
    std::size_t largest_cache()
    {
        auto const& topo = hpx::threads::get_topology();
        std::size_t largest = 0;
        for (int level = 1; level <= 3; ++level)
        {
            largest = (std::max) (largest, topo.get_cache_info(0, level).size);
        }
        return largest;
    }

    // A cost of an executor (the fork-join executor by default) in
    // nanoseconds as the runtime reads it from the file: its pool size's
    // section, else the executor's, else the global entry, else 0.
    std::int64_t config_cost(
        std::string const& key, std::string const& executor = "fork_join")
    {
        std::string const prefix = "hpx.task_size_chunk_size.";
        for (std::string const& entry :
            {hpx::util::format("{}{}.{}.{}", prefix, executor, pool_size, key),
                hpx::util::format("{}{}.{}", prefix, executor, key)})
        {
            std::string const value = hpx::get_config_entry(entry, "");
            if (!value.empty())
            {
                double const ns = std::stod(value);
                if (ns >= 0.0 && ns <= 1e6)
                {
                    return std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::duration<double, std::nano>(ns))
                        .count();
                }
            }
        }
        std::string const value = hpx::get_config_entry(prefix + key, "");
        double const ns = value.empty() ? 0.0 : std::stod(value);
        return ns > 0.0 && ns <= 1e6 ? static_cast<std::int64_t>(ns) : 0;
    }

    // the values as the runtime has them from the file, computed from the
    // configuration and the topology, not from get_copy_bytes_per_ns
    values file_values()
    {
        values v;
        std::string const prefix = "hpx.task_size_chunk_size.";
        v.copy_bytes_per_ns =
            config_size(prefix + "copy_bytes_per_ns", v.copy_bytes_per_ns);
        v.chunks_per_core =
            config_size(prefix + "chunks_per_core", v.chunks_per_core);

        // the shared level's rate and that of memory; the other levels'
        // entries are not used
        auto const [level, size] = shared_cache();
        std::size_t const shared_rate = level == 0 ?
            0 :
            config_rate(
                hpx::util::format("{}copy_bytes_per_ns_l{}", prefix, level));
        std::size_t const memory_rate =
            config_rate(prefix + "copy_bytes_per_ns_memory");
        std::size_t const shared_in_place = level == 0 ?
            0 :
            config_rate(hpx::util::format(
                "{}in_place_bytes_per_ns_l{}", prefix, level));
        std::size_t const memory_in_place =
            config_rate(prefix + "in_place_bytes_per_ns_memory");
        if (shared_rate != 0 || memory_rate != 0 || shared_in_place != 0 ||
            memory_in_place != 0)
        {
            v.rates = true;
            v.shared_size = size;
            v.shared_rate =
                shared_rate != 0 ? shared_rate : v.copy_bytes_per_ns;
            v.memory_rate =
                memory_rate != 0 ? memory_rate : v.copy_bytes_per_ns;
            // a level without an in-place rate takes its copy rate
            v.shared_in_place =
                shared_in_place != 0 ? shared_in_place : v.shared_rate;
            v.memory_in_place =
                memory_in_place != 0 ? memory_in_place : v.memory_rate;
        }

        // the fork-join executor's value for this pool size, else the one
        // for the sizes not measured
        std::string value = hpx::get_config_entry(
            hpx::util::format(
                "{}fork_join.{}.min_chunk_time_us", prefix, pool_size),
            "");
        if (value.empty())
        {
            value = hpx::get_config_entry(
                prefix + "fork_join.min_chunk_time_us", "");
        }
        HPX_TEST_MSG(!value.empty(), "fork_join min_chunk_time_us");
        if (!value.empty())
        {
            std::chrono::nanoseconds const ns =
                std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::duration<double, std::micro>(
                        std::stod(value)));
            v.min_chunk_time_ps = ns.count() * 1000;
        }
        v.core_cost_ns = config_cost("core_cost_ns");
        v.start_cost_ns = config_cost("start_cost_ns");
        v.continuation_cost_ns = config_cost("continuation_cost_ns");
        return v;
    }

    ///////////////////////////////////////////////////////////////////////////
    // The decision task_size_chunk_size makes for count elements of the
    // given bytes on pool_size workers. measure_iteration gives the time of
    // the element's bytes at the rate of the loop's whole footprint;
    // processing_units_count keeps a loop shorter than the start cost on one
    // core, with a cost per core takes the square root of the loop's time
    // over it, else as many cores as get chunks_per_core chunks of the
    // minimal chunk time; get_chunk_size balances the chunks, none shorter
    // than the minimal chunk time.
    struct expected_decision
    {
        decision d;
        int level = 0;    // of the footprint the time comes from
    };

    std::int64_t time_for(values const& v, std::size_t const bytes,
        std::size_t const footprint, bool const in_place)
    {
        std::size_t const rate = v.rate(footprint, in_place);
        return static_cast<std::int64_t>((bytes * 1000 + rate) / (2 * rate));
    }

    std::size_t cores_for(values const& v, std::int64_t const iteration_ps,
        std::size_t const count)
    {
        double const work =
            static_cast<double>(iteration_ps) * static_cast<double>(count);
        double const start_cost = static_cast<double>(v.start_cost_ns) * 1000.0;
        if (start_cost > 0.0 && work < start_cost)
            return 1;
        double const core_cost = static_cast<double>(v.core_cost_ns) * 1000.0;
        if (core_cost > 0.0)
        {
            double const cores = std::sqrt(work / core_cost);
            return cores >= static_cast<double>(pool_size) ?
                pool_size :
                (std::max) (static_cast<std::size_t>(cores), std::size_t(1));
        }

        std::int64_t const per_core =
            v.min_chunk_time_ps * static_cast<std::int64_t>(v.chunks_per_core);
        auto const iterations_per_core =
            static_cast<std::size_t>(per_core / iteration_ps);
        std::size_t const cores =
            iterations_per_core == 0 ? count : count / iterations_per_core;
        return std::clamp(cores, std::size_t(1), pool_size);
    }

    // touched: the bytes of an element the loop touches if it changes them
    // in place (fewer than it moves), 0 if it touches what it moves
    expected_decision expect(values const& v, std::size_t const bytes,
        std::size_t const touched, std::size_t const count)
    {
        expected_decision e;
        e.d.bytes = bytes;
        e.d.footprint = touched;
        bool const in_place = touched != 0 && touched < bytes;
        std::size_t const footprint = count * (touched != 0 ? touched : bytes);
        std::int64_t const time = time_for(v, bytes, footprint, in_place);
        e.d.iteration_ps = time;
        e.level = v.level(footprint);

        e.d.cores = cores_for(v, time, count);
        if (e.d.cores <= 1)
        {
            e.d.chunk_size = count;
        }
        else
        {
            std::size_t const num_chunks = v.chunks_per_core * e.d.cores;
            std::size_t const balanced = (count + num_chunks - 1) / num_chunks;
            auto const min_iterations = static_cast<std::size_t>(
                (v.min_chunk_time_ps + time - 1) / time);
            e.d.chunk_size =
                (std::min) (count, (std::max) (balanced, min_iterations));
        }
        return e;
    }

    bool same(decision const& lhs, decision const& rhs)
    {
        return lhs.bytes == rhs.bytes && lhs.footprint == rhs.footprint &&
            lhs.iteration_ps == rhs.iteration_ps && lhs.cores == rhs.cores &&
            lhs.chunk_size == rhs.chunk_size;
    }

    // An element count whose footprint is in the shared level (1, half its
    // size) or in memory (2, twice the shared level's size, or of the
    // largest cache), away from a boundary of the rule: the counts next to
    // it decide the same cores and level. 0 if there is none.
    std::size_t count_for_level(values const& v, std::size_t const bytes,
        std::size_t const touched, int const level)
    {
        std::size_t const element = touched != 0 ? touched : bytes;
        std::size_t const shared = shared_cache().second;
        std::size_t target = 0;
        if (level == 1)
        {
            if (shared == 0)
                return 0;
            target = shared / 2;
        }
        else
        {
            std::size_t const largest = shared != 0 ? shared : largest_cache();
            target = largest == 0 ? std::size_t(64) << 20 : 2 * largest;
        }

        for (std::size_t const percent : {std::size_t(100), std::size_t(90),
                 std::size_t(110), std::size_t(80), std::size_t(120),
                 std::size_t(70), std::size_t(130)})
        {
            std::size_t const count = target / 100 * percent / element;
            if (count < 2)
                continue;
            expected_decision const e = expect(v, bytes, touched, count);
            if (v.rates && e.level != level)
                continue;
            expected_decision const lower =
                expect(v, bytes, touched, count - 1);
            expected_decision const upper =
                expect(v, bytes, touched, count + 1);
            if (lower.d.cores == e.d.cores && upper.d.cores == e.d.cores &&
                lower.level == e.level && upper.level == e.level)
            {
                return count;
            }
        }
        return 0;
    }

    ///////////////////////////////////////////////////////////////////////////
    // Run the loop with the recording parameters on a fork-join executor and
    // return what it decided.
    template <typename Loop>
    decision observe(ex::fork_join_executor const& exec, Loop&& loop)
    {
        recording_chunk_size const recording;
        loop(hpx::execution::par.on(exec).with(recording));
        return *recording.record;
    }

    decision run_copy(ex::fork_join_executor const& exec, std::size_t count)
    {
        std::vector<double> a(count), b(count, 0.0);
        for (std::size_t i = 0; i != count; ++i)
            a[i] = static_cast<double>(i);
        decision const d = observe(exec, [&](auto const& policy) {
            hpx::copy(policy, a.begin(), a.end(), b.begin());
        });
        HPX_TEST_MSG(a == b, "copy");
        return d;
    }

    decision run_transform(
        ex::fork_join_executor const& exec, std::size_t count)
    {
        std::vector<double> a(count), b(count, 1.0), c(count, 0.0);
        for (std::size_t i = 0; i != count; ++i)
            a[i] = static_cast<double>(i);
        decision const d = observe(exec, [&](auto const& policy) {
            hpx::transform(policy, a.begin(), a.end(), b.begin(), c.begin(),
                std::plus<>());
        });
        std::size_t wrong = 0;
        for (std::size_t i = 0; i != count; ++i)
            wrong += c[i] != a[i] + 1.0 ? 1 : 0;
        HPX_TEST_EQ_MSG(wrong, std::size_t(0), "transform");
        return d;
    }

    // a negation in place: 16 bytes moved per element, 8 touched
    decision run_negate_in_place(
        ex::fork_join_executor const& exec, std::size_t count)
    {
        std::vector<double> a(count);
        for (std::size_t i = 0; i != count; ++i)
            a[i] = static_cast<double>(i);
        decision const d = observe(exec, [&](auto const& policy) {
            hpx::transform(
                policy, a.begin(), a.end(), a.begin(), std::negate<>());
        });
        std::size_t wrong = 0;
        for (std::size_t i = 0; i != count; ++i)
            wrong += a[i] != -static_cast<double>(i) ? 1 : 0;
        HPX_TEST_EQ_MSG(wrong, std::size_t(0), "negate in place");
        return d;
    }

    void print(char const* what, decision const& d)
    {
        hpx::util::format_to(std::cout,
            "  {}: {} bytes, {} ps, {} cores, chunk {}\n", what, d.bytes,
            d.iteration_ps, d.cores, d.chunk_size);
    }

    struct loop
    {
        char const* name;
        std::size_t bytes;
        std::size_t touched;    // 0: the loop touches what it moves
        decision (*run)(ex::fork_join_executor const&, std::size_t);
    };

    // Each loop at each level: the recorded decision is the expected one.
    // Returns the iteration times of the copy at the levels checked.
    std::vector<std::int64_t> check_loops(values const& v)
    {
        ex::fork_join_executor const exec;
        loop const loops[] = {{"copy", 16, 0, &run_copy},
            {"transform", 24, 0, &run_transform},
            {"negate in place", 16, 8, &run_negate_in_place}};

        std::vector<std::int64_t> copy_times;
        for (int level = 1; level <= 2; ++level)
        {
            for (loop const& l : loops)
            {
                std::size_t const count =
                    count_for_level(v, l.bytes, l.touched, level);
                std::string const what = hpx::util::format(
                    "{} at level {}, {} elements", l.name, level, count);
                if (count == 0)
                {
                    hpx::util::format_to(std::cout,
                        "{}: no count away from a boundary, skipped\n", what);
                    continue;
                }
                expected_decision const e =
                    expect(v, l.bytes, l.touched, count);
                decision const d = l.run(exec, count);
                hpx::util::format_to(std::cout, "{}\n", what);
                print("expected", e.d);
                print("recorded", d);
                HPX_TEST_MSG(same(d, e.d), what.c_str());
                if (l.bytes == 16 && l.touched == 0)
                    copy_times.push_back(d.iteration_ps);
            }
        }
        return copy_times;
    }

    // the cost of a continuation the executor gives: the file's, else
    // HPX's compiled-in default for the executor's kind
    std::int64_t expected_continuation_cost(std::int64_t const file_value,
        std::string const& executor = "fork_join")
    {
        return file_value > 0 ?
            file_value :
            static_cast<std::int64_t>(
                ex::detail::get_default_continuation_cost(executor).count());
    }

    // the cost of a continuation each executor gives, as the file (if any)
    // says; the shared suspending executor reads the suspending executor's
    // entries
    void check_continuation_costs()
    {
        auto const check_cost = [](auto const& exec,
                                    std::string const& executor) {
            HPX_TEST_EQ_MSG(
                static_cast<std::int64_t>(
                    ex::get_chunking_costs(exec).continuation_cost.count()),
                expected_continuation_cost(
                    config_cost("continuation_cost_ns", executor), executor),
                executor.c_str());
        };
        check_cost(hpx::execution::parallel_executor(), "parallel");
        {
            ex::fork_join_executor const exec;
            check_cost(exec, "fork_join");
        }
        {
            ex::suspending_fork_join_executor const exec;
            check_cost(exec, "suspending_fork_join");
        }
        check_cost(
            ex::shared_suspending_fork_join_executor(), "suspending_fork_join");
    }

    ///////////////////////////////////////////////////////////////////////////
    // the runtime started with the tool's file
    int check_with_file()
    {
        values const v = file_values();
        HPX_TEST_MSG(v.rates, "the file's rates");

        // the cost of a continuation the file gives, as the executors answer
        check_continuation_costs();

        std::vector<std::int64_t> const times = check_loops(v);
        HPX_TEST_LTE(std::size_t(v.shared_size != 0 ? 2 : 1), times.size());

        // the rates take effect: the copy's iteration time differs between
        // the shared level and memory, unless the file gives both the same
        // rate (or there is no shared level)
        bool const equal_rates =
            v.shared_size == 0 || v.shared_rate == v.memory_rate;
        if (equal_rates)
        {
            std::cout << "the file gives the shared level and memory the "
                         "same rate, the difference isn't checked\n";
        }
        else
        {
            HPX_TEST_MSG(std::adjacent_find(times.begin(), times.end(),
                             std::not_equal_to<>()) != times.end(),
                "the iteration times differ between levels");
        }
        return hpx::local::finalize();
    }

    // the runtime started without the file: HPX's compiled-in defaults
    int check_with_defaults()
    {
        values const v;
        auto const costs = ex::get_chunking_costs(ex::fork_join_executor());
        HPX_TEST_EQ(
            static_cast<std::int64_t>(costs.min_chunk_time.count()) * 1000,
            v.min_chunk_time_ps);
        HPX_TEST_EQ(
            static_cast<std::int64_t>(costs.core_cost.count()), v.core_cost_ns);
        HPX_TEST_EQ(static_cast<std::int64_t>(costs.start_cost.count()),
            v.start_cost_ns);
        HPX_TEST_EQ(static_cast<std::int64_t>(costs.continuation_cost.count()),
            expected_continuation_cost(v.continuation_cost_ns));
        check_continuation_costs();
        check_loops(v);
        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    // the process started without the file
    bool const defaults = std::any_of(argv + 1, argv + argc,
        [](char const* arg) { return std::strcmp(arg, defaults_option) == 0; });
    if (defaults)
    {
        std::vector<char*> args;
        for (int i = 0; i != argc; ++i)
        {
            if (std::strcmp(argv[i], defaults_option) != 0)
                args.push_back(argv[i]);
        }
        args.push_back(nullptr);
        HPX_TEST_EQ(hpx::local::init(check_with_defaults,
                        static_cast<int>(args.size() - 1), args.data()),
            0);
        return hpx::util::report_errors();
    }

    // one run of both areas, small enough for a test
    HPX_TEST_EQ(run_command(hpx::util::format(
                    "{} --memory --memory-runs 1 --chunk --chunk-pool-size {} "
                    "--chunk-runs 1 --chunk-regions 50 --chunk-chains 5 "
                    "--repeats 3 --output {}",
                    quote_text(HPX_TUNE_EXECUTABLE), pool_size,
                    quote_text(areas_file))),
        0);

    // the chunk area ran after the memory area, its children with the
    // memory area's values (it stops if they don't have them)
    {
        std::ifstream in(areas_file);
        std::string const text((std::istreambuf_iterator<char>(in)),
            std::istreambuf_iterator<char>());
        HPX_TEST(text.find("chunk: measured with the ") != std::string::npos);
        HPX_TEST(text.find("[hpx.task_size_chunk_size]") != std::string::npos);
    }

    // the runtime started with the file, on pool_size workers unless the
    // command line (CTest's) already says how many: HPX refuses the option
    // twice
    std::string const config = "--hpx:config=" + areas_file;
    std::string const threads =
        hpx::util::format("--hpx:threads={}", pool_size);
    {
        std::vector<char*> args(argv, argv + argc);
        args.push_back(const_cast<char*>(config.c_str()));
        if (std::none_of(argv + 1, argv + argc, [](char const* arg) {
                return std::strncmp(arg, "--hpx:threads", 13) == 0;
            }))
        {
            args.push_back(const_cast<char*>(threads.c_str()));
        }
        args.push_back(nullptr);
        HPX_TEST_EQ(hpx::local::init(check_with_file,
                        static_cast<int>(args.size() - 1), args.data()),
            0);
    }

    // this test once more, without the file
    HPX_TEST_EQ(run_command(hpx::util::format(
                    "{} {} {}", quote_text(argv[0]), defaults_option, threads)),
        0);

    return hpx::util::report_errors();
}
