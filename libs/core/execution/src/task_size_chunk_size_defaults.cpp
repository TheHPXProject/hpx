//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/execution/detail/chunking_costs_cache.hpp>
#include <hpx/execution/detail/task_size_chunk_size_defaults.hpp>

#include <hpx/modules/format.hpp>
#include <hpx/modules/topology.hpp>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace hpx::execution::experimental::detail {

    namespace {

        // Chosen with the sweep in
        // libs/core/algorithms/tests/performance/task_size_chunk_size_sweep.cpp
        // 2.5 us and 8 chunks per core
        constexpr std::chrono::nanoseconds default_min_chunk_time(2500);
        constexpr std::size_t default_chunks_per_core = 8;

        // What a continuation costs where hpx.task_size_chunk_size gives no
        // value, per kind of executor: measured with hpx_tune's chunk area
        // on Linux, HPX's main target, on a whole two-socket node of 40
        // cores. The fork-join executors run a continuation on the thread
        // that finished the task before it (about 0.35 us there); a
        // parallel_executor wakes another worker (3.87 us there, rounded
        // down: a cost too small only costs a task start too many, one too
        // large loses the parallel speedup). Executors of other kinds get
        // the fork-join executors' value. Other systems get their own
        // values from hpx_tune.
        constexpr std::chrono::nanoseconds default_continuation_cost(350);
        constexpr std::chrono::nanoseconds default_parallel_continuation_cost(
            3800);

        // The minimal run time of a chunk, the cost of starting the cores and
        // that of a core of the kinds of executor with defaults of their own,
        // where hpx.task_size_chunk_size gives no value (a minimal run time
        // of 0: the global default). They are what a single value for each
        // carries across machines best: fitted to the best core counts of 14
        // loops (4 K to 1 M elements, data in the cores' caches, in other
        // cores' and in memory) on 13 pools of 6 machines and checked on
        // each machine left out (task-size study, chapter 12, "Without a
        // tuner file"). The parallel executor's start cost only sets where
        // a loop gets more than one core (12 us; 10 to 16 us do as well),
        // the suspending fork-join executors' regions cost far less than
        // the global defaults assume, which give such loops too few cores.
        // They apply as a set, only where none of the three is configured
        // for the executor (a file of hpx_tune gives the values it measured,
        // and leaves out a cost it didn't find); a configured global value
        // replaces each of them. Executors of other kinds get the global
        // defaults.
        struct kind_defaults
        {
            std::string_view executor;
            std::chrono::nanoseconds min_chunk_time;
            std::chrono::nanoseconds start_cost;
            std::chrono::nanoseconds core_cost;
        };
        constexpr std::size_t num_kind_defaults = 2;
        constexpr kind_defaults kinds_defaults[num_kind_defaults] = {
            {"parallel", std::chrono::nanoseconds(0),
                std::chrono::nanoseconds(12000), std::chrono::nanoseconds(710)},
            {"suspending_fork_join", std::chrono::nanoseconds(1000),
                std::chrono::nanoseconds(3000), std::chrono::nanoseconds(230)}};

        // whether a minimal run time of a chunk, a cost of a core or a start
        // cost is configured for the executors of each of those kinds, for
        // any number of worker threads or composition
        std::atomic<bool> kind_configured[num_kind_defaults] = {};

        // The defaults of the kinds registered with
        // register_executor_kind_defaults (by modules, for executors outside
        // HPX's core library), each in a slot that doesn't change once
        // registered_kinds counts it: a reader loads the count first and
        // reads the slots below it without a lock. The names are copied, so
        // that the slots are constant-initialized and a module may register
        // its kind before the runtime starts (from a static initializer).
        constexpr std::size_t max_registered_kind_name = 32;
        struct registered_kind
        {
            char name[max_registered_kind_name];
            std::size_t name_size;
            kind_defaults defaults;
            std::chrono::nanoseconds continuation_cost;
            bool device;
        };
        registered_kind registered_kinds_defaults[max_registered_kinds] = {};
        std::atomic<bool> registered_kind_configured[max_registered_kinds] = {};
        std::atomic<std::size_t> registered_kinds(0);

        // held while a kind is registered
        std::atomic<bool> registering(false);

        // the registered kind with the given name, else null
        registered_kind const* find_registered_kind(
            std::string_view const executor,
            std::size_t* index = nullptr) noexcept
        {
            std::size_t const count =
                registered_kinds.load(std::memory_order_acquire);
            auto const* const begin = registered_kinds_defaults;
            auto const* const end = begin + count;
            auto const* const it =
                std::find_if(begin, end, [&](registered_kind const& kind) {
                    return kind.defaults.executor == executor;
                });
            if (it == end)
            {
                return nullptr;
            }
            if (index != nullptr)
            {
                *index = static_cast<std::size_t>(it - begin);
            }
            return it;
        }

        // whether any of the values a kind's defaults stand in for is
        // configured for its executors in times
        bool is_kind_configured(
            std::vector<executor_min_chunk_time> const& times,
            std::string_view const executor) noexcept
        {
            return std::any_of(
                times.begin(), times.end(), [&](auto const& entry) {
                    return entry.executor == executor &&
                        (entry.min_chunk_time.count() >= 0 ||
                            entry.core_cost.count() >= 0 ||
                            entry.start_cost.count() >= 0);
                });
        }

        // What an executor's values come from where none is configured for
        // it: the defaults of its kind if it has some and none of its values
        // is configured (each value that isn't, for a device, see
        // executor_kind_defaults::device), else none, and its registered
        // kind if it has one. Looked up once for all of an executor's
        // values, so that they come from one state of the registered kinds.
        struct kind_of_executor
        {
            kind_defaults const* defaults = nullptr;
            registered_kind const* registered = nullptr;
            bool device = false;
        };

        kind_of_executor kind_of(std::string_view const executor) noexcept
        {
            for (std::size_t i = 0; i != num_kind_defaults; ++i)
            {
                if (kinds_defaults[i].executor == executor)
                {
                    return {kind_configured[i].load(std::memory_order_relaxed) ?
                            nullptr :
                            &kinds_defaults[i]};
                }
            }

            std::size_t index = 0;
            registered_kind const* const kind =
                find_registered_kind(executor, &index);
            if (kind == nullptr)
            {
                return {};
            }
            if (kind->device)
            {
                return {&kind->defaults, kind, true};
            }
            return {registered_kind_configured[index].load(
                        std::memory_order_relaxed) ?
                    nullptr :
                    &kind->defaults,
                kind, false};
        }

        // About the rate at which a core copies data that is not in its
        // caches (cached data is copied faster).
        constexpr std::size_t default_copy_bytes_per_ns = 16;

        // the minimal run time of a chunk in nanoseconds
        std::atomic<std::chrono::nanoseconds::rep> min_chunk_time(
            default_min_chunk_time.count());
        std::atomic<std::size_t> chunks_per_core(default_chunks_per_core);
        std::atomic<std::size_t> copy_bytes_per_ns(default_copy_bytes_per_ns);

        // whether min_chunk_time is configured (else it is the compiled-in
        // default, which the defaults of an executor's kind replace)
        std::atomic<bool> min_chunk_time_configured(false);

        // the minimal time of an iteration in picoseconds, the cost of a
        // core and that of starting the cores in nanoseconds, zero by
        // default (not used), and that of a continuation, zero for the
        // compiled-in default
        std::atomic<std::chrono::nanoseconds::rep> min_iteration_time_ps(0);
        std::atomic<std::chrono::nanoseconds::rep> core_cost_ns(0);
        std::atomic<std::chrono::nanoseconds::rep> start_cost_ns(0);
        std::atomic<std::chrono::nanoseconds::rep> continuation_cost_ns(0);

        // The values of an executor for which none is configured for it: the
        // configured global value, else the default of the executor's kind,
        // else the compiled-in global default (a cost of zero is not
        // configured). A device's defaults come before the global values,
        // which are the host's (a minimal run time of 0 is the compiled-in
        // global default there).
        std::chrono::nanoseconds::rep min_chunk_time_of_kind(
            kind_of_executor const& kind) noexcept
        {
            if (kind.device)
            {
                return kind.defaults->min_chunk_time.count() > 0 ?
                    kind.defaults->min_chunk_time.count() :
                    default_min_chunk_time.count();
            }
            if (kind.defaults != nullptr &&
                kind.defaults->min_chunk_time.count() > 0 &&
                !min_chunk_time_configured.load(std::memory_order_relaxed))
            {
                return kind.defaults->min_chunk_time.count();
            }
            return min_chunk_time.load(std::memory_order_relaxed);
        }

        std::chrono::nanoseconds::rep core_cost_of_kind(
            kind_of_executor const& kind) noexcept
        {
            if (kind.device)
            {
                return kind.defaults->core_cost.count();
            }
            auto const cost = core_cost_ns.load(std::memory_order_relaxed);
            if (cost == 0 && kind.defaults != nullptr)
            {
                return kind.defaults->core_cost.count();
            }
            return cost;
        }

        std::chrono::nanoseconds::rep start_cost_of_kind(
            kind_of_executor const& kind) noexcept
        {
            if (kind.device)
            {
                return kind.defaults->start_cost.count();
            }
            auto const cost = start_cost_ns.load(std::memory_order_relaxed);
            if (cost == 0 && kind.defaults != nullptr)
            {
                return kind.defaults->start_cost.count();
            }
            return cost;
        }

        // the memory rates (set_memory_rates): the rows first, then their
        // number, which a reader loads first
        constexpr std::size_t max_memory_rates = 8;
        std::atomic<std::size_t> memory_rate_limits[max_memory_rates] = {};
        std::atomic<std::size_t> memory_rate_values[max_memory_rates] = {};
        std::atomic<std::size_t> memory_rate_in_place[max_memory_rates] = {};
        std::atomic<std::size_t> memory_rate_count(0);

        // the values configured for single executors, written at startup
        // only
        std::vector<executor_min_chunk_time>& executor_min_chunk_times()
        {
            static std::vector<executor_min_chunk_time> times;
            return times;
        }

        // the kind of core of each processing unit, by its number, and
        // whether any value is for pools of a composition
        std::vector<std::size_t>& core_kinds()
        {
            static std::vector<std::size_t> kinds;
            return kinds;
        }
        std::atomic<bool> any_composition(false);

        // the names under which the values of the executors with configured
        // chunking costs are configured, in the order of
        // get_chunking_cost_bounds
        constexpr std::string_view
            configured_executors[num_chunking_cost_executors] = {
                "parallel", "fork_join", "suspending_fork_join"};

        // the smallest of the costs of each of them (see
        // get_chunking_cost_bounds), in nanoseconds, and the run time of a
        // loop on one core below which it runs on one core with them, in
        // picoseconds (8 chunks of 2.5 us by default)
        struct atomic_chunking_cost_bounds
        {
            std::atomic<std::chrono::nanoseconds::rep> min_chunk_time{
                default_min_chunk_time.count()};
            std::atomic<std::chrono::nanoseconds::rep> core_cost{0};
            std::atomic<std::chrono::nanoseconds::rep> start_cost{0};
            std::atomic<bool> without_core_cost{true};
            std::atomic<double> single_core_work{
                static_cast<double>(default_min_chunk_time.count()) * 1000.0 *
                static_cast<double>(default_chunks_per_core)};
            std::atomic<double> cores_by_work_from{
                (std::numeric_limits<double>::max)()};
        };
        atomic_chunking_cost_bounds cost_bounds[num_chunking_cost_executors];

        // changes whenever a value the costs of an executor come from
        // changes (see chunking_costs_cache); 0 stands for none
        std::atomic<std::uint64_t> costs_generation(1);

        void new_costs_generation() noexcept
        {
            costs_generation.fetch_add(1, std::memory_order_release);
        }

        // the caches of the parallel_executors, by the index of the pool
        chunking_costs_cache pool_caches[num_pool_chunking_costs_caches];

        // Call f with each value of the given member an executor of the
        // given name may get (see get_executor_value): those configured for
        // it, for any number of worker threads or composition, and the
        // default unless one is configured for all numbers of worker
        // threads, which then replaces it.
        template <typename F>
        void for_each_executor_value(std::string_view const executor,
            std::chrono::nanoseconds executor_min_chunk_time::* const member,
            std::chrono::nanoseconds::rep const default_value, F&& f) noexcept
        {
            bool all_sizes = false;
            for (auto const& entry : executor_min_chunk_times())
            {
                // a negative value is not configured
                auto const value = (entry.*member).count();
                if (entry.executor != executor || value < 0)
                {
                    continue;
                }
                f(value);
                if (entry.pool_size == 0 && entry.composition.empty())
                {
                    all_sizes = true;
                }
            }
            if (!all_sizes)
            {
                f(default_value);
            }
        }

        // compute the smallest of the costs of each executor from the
        // defaults and the values configured for it, after either changed
        // (and drop the costs cached for the executors)
        void update_chunking_cost_bounds() noexcept
        {
            new_costs_generation();

            using rep = std::chrono::nanoseconds::rep;
            for (std::size_t i = 0; i != num_chunking_cost_executors; ++i)
            {
                std::string_view const executor = configured_executors[i];
                kind_of_executor const kind = kind_of(executor);

                rep min_chunk_time_ns = (std::numeric_limits<rep>::max)();
                for_each_executor_value(executor,
                    &executor_min_chunk_time::min_chunk_time,
                    min_chunk_time_of_kind(kind), [&](rep const value) {
                        min_chunk_time_ns =
                            (std::min) (min_chunk_time_ns, value);
                    });

                rep start_cost = (std::numeric_limits<rep>::max)();
                for_each_executor_value(executor,
                    &executor_min_chunk_time::start_cost,
                    start_cost_of_kind(kind), [&](rep const value) {
                        start_cost = (std::min) (start_cost, value);
                    });

                rep core_cost = 0;
                bool without_core_cost = false;
                for_each_executor_value(executor,
                    &executor_min_chunk_time::core_cost,
                    core_cost_of_kind(kind), [&](rep const value) {
                        if (value == 0)
                        {
                            without_core_cost = true;
                        }
                        else if (core_cost == 0 || value < core_cost)
                        {
                            core_cost = value;
                        }
                    });

                // too short for a second core with any of the costs (see
                // task_size_chunk_size::single_core_work): below the start
                // cost, and below 4 times a cost of a core if there is one,
                // below chunks_per_core chunks of the minimal run time if
                // there is none
                double const start_ps =
                    static_cast<double>(start_cost) * 1000.0;
                double single_core_work = (std::numeric_limits<double>::max)();
                if (core_cost > 0)
                {
                    single_core_work = (std::max) (start_ps,
                        4.0 * static_cast<double>(core_cost) * 1000.0);
                }
                if (without_core_cost)
                {
                    single_core_work = (std::min) (single_core_work,
                        (std::max) (start_ps,
                            static_cast<double>(min_chunk_time_ns) * 1000.0 *
                                static_cast<double>(chunks_per_core.load(
                                    std::memory_order_relaxed))));
                }

                // the smallest work from which a table of the cores by work
                // gives more than one core
                double cores_by_work_from =
                    (std::numeric_limits<double>::max)();
                for (auto const& entry : executor_min_chunk_times())
                {
                    if (entry.executor != executor)
                    {
                        continue;
                    }
                    for (cores_by_work_entry const& row : entry.cores_by_work)
                    {
                        if (row.cores > 1)
                        {
                            cores_by_work_from =
                                (std::min) (cores_by_work_from, row.work_ps);
                            break;
                        }
                    }
                }

                auto& bounds = cost_bounds[i];
                bounds.cores_by_work_from.store(
                    cores_by_work_from, std::memory_order_relaxed);
                bounds.min_chunk_time.store(
                    min_chunk_time_ns, std::memory_order_relaxed);
                bounds.core_cost.store(core_cost, std::memory_order_relaxed);
                bounds.start_cost.store(start_cost, std::memory_order_relaxed);
                bounds.without_core_cost.store(
                    without_core_cost, std::memory_order_relaxed);
                bounds.single_core_work.store(
                    single_core_work, std::memory_order_relaxed);
            }
        }
    }    // namespace

    task_size_chunk_size_defaults get_task_size_chunk_size_defaults() noexcept
    {
        return {std::chrono::nanoseconds(
                    min_chunk_time.load(std::memory_order_relaxed)),
            chunks_per_core.load(std::memory_order_relaxed),
            copy_bytes_per_ns.load(std::memory_order_relaxed)};
    }

    void set_task_size_chunk_size_defaults(
        task_size_chunk_size_defaults const& defaults) noexcept
    {
        min_chunk_time.store(
            defaults.min_chunk_time.count(), std::memory_order_relaxed);
        chunks_per_core.store(
            defaults.chunks_per_core == 0 ? 1 : defaults.chunks_per_core,
            std::memory_order_relaxed);
        copy_bytes_per_ns.store(
            defaults.copy_bytes_per_ns == 0 ? 1 : defaults.copy_bytes_per_ns,
            std::memory_order_relaxed);
        update_chunking_cost_bounds();
    }

    void set_min_chunk_time_configured(bool const configured) noexcept
    {
        min_chunk_time_configured.store(configured, std::memory_order_relaxed);
        update_chunking_cost_bounds();
    }

    std::chrono::nanoseconds::rep get_min_iteration_time_ps() noexcept
    {
        return min_iteration_time_ps.load(std::memory_order_relaxed);
    }

    void set_min_iteration_time_ps(
        std::chrono::nanoseconds::rep const ps) noexcept
    {
        min_iteration_time_ps.store(ps < 0 ? 0 : ps, std::memory_order_relaxed);
    }

    std::chrono::nanoseconds get_core_cost() noexcept
    {
        return std::chrono::nanoseconds(
            core_cost_ns.load(std::memory_order_relaxed));
    }

    void set_core_cost(std::chrono::nanoseconds const cost) noexcept
    {
        core_cost_ns.store(
            cost.count() < 0 ? 0 : cost.count(), std::memory_order_relaxed);
        update_chunking_cost_bounds();
    }

    std::chrono::nanoseconds get_start_cost() noexcept
    {
        return std::chrono::nanoseconds(
            start_cost_ns.load(std::memory_order_relaxed));
    }

    void set_start_cost(std::chrono::nanoseconds const cost) noexcept
    {
        start_cost_ns.store(
            cost.count() < 0 ? 0 : cost.count(), std::memory_order_relaxed);
        update_chunking_cost_bounds();
    }

    std::chrono::nanoseconds get_continuation_cost() noexcept
    {
        auto const cost = continuation_cost_ns.load(std::memory_order_relaxed);
        return cost > 0 ? std::chrono::nanoseconds(cost) :
                          default_continuation_cost;
    }

    namespace {

        // the cost of a continuation of an executor of the given registered
        // kind (if any) without a value of its own: a device's own default
        // comes first, other kinds' after the configured global value
        std::chrono::nanoseconds continuation_cost_of_kind(
            std::string_view const executor,
            registered_kind const* const kind) noexcept
        {
            bool const own =
                kind != nullptr && kind->continuation_cost.count() > 0;
            if (own && kind->device)
            {
                return kind->continuation_cost;
            }

            auto const cost =
                continuation_cost_ns.load(std::memory_order_relaxed);
            if (cost > 0 && (kind == nullptr || !kind->device))
            {
                return std::chrono::nanoseconds(cost);
            }
            if (own)
            {
                return kind->continuation_cost;
            }
            return executor == "parallel" ? default_parallel_continuation_cost :
                                            default_continuation_cost;
        }
    }    // namespace

    std::chrono::nanoseconds get_default_continuation_cost(
        std::string_view const executor) noexcept
    {
        return continuation_cost_of_kind(
            executor, find_registered_kind(executor));
    }

    void set_continuation_cost(std::chrono::nanoseconds const cost) noexcept
    {
        continuation_cost_ns.store(
            cost.count() < 0 ? 0 : cost.count(), std::memory_order_relaxed);
        new_costs_generation();
    }

    void set_memory_rates(std::vector<memory_rate> const& rates) noexcept
    {
        std::size_t const count = (std::min) (rates.size(), max_memory_rates);
        memory_rate_count.store(0, std::memory_order_release);
        for (std::size_t i = 0; i != count; ++i)
        {
            memory_rate_limits[i].store(
                rates[i].max_footprint, std::memory_order_relaxed);
            std::size_t const copy =
                rates[i].bytes_per_ns == 0 ? 1 : rates[i].bytes_per_ns;
            memory_rate_values[i].store(copy, std::memory_order_relaxed);
            memory_rate_in_place[i].store(rates[i].in_place_bytes_per_ns == 0 ?
                    copy :
                    rates[i].in_place_bytes_per_ns,
                std::memory_order_relaxed);
        }
        memory_rate_count.store(count, std::memory_order_release);
    }

    std::atomic<std::size_t> last_level_cache_size_bytes{0};

    void set_last_level_cache_size(std::size_t const bytes) noexcept
    {
        last_level_cache_size_bytes.store(bytes, std::memory_order_relaxed);
    }

    std::size_t get_last_level_cache_size() noexcept
    {
        return last_level_cache_size_bytes.load(std::memory_order_relaxed);
    }

    std::size_t get_copy_bytes_per_ns(std::size_t const footprint) noexcept
    {
        std::size_t const count =
            memory_rate_count.load(std::memory_order_acquire);
        for (std::size_t i = 0; i != count; ++i)
        {
            if (footprint <=
                memory_rate_limits[i].load(std::memory_order_relaxed))
            {
                return memory_rate_values[i].load(std::memory_order_relaxed);
            }
        }
        return copy_bytes_per_ns.load(std::memory_order_relaxed);
    }

    std::size_t get_in_place_bytes_per_ns(std::size_t const footprint) noexcept
    {
        std::size_t const count =
            memory_rate_count.load(std::memory_order_acquire);
        for (std::size_t i = 0; i != count; ++i)
        {
            if (footprint <=
                memory_rate_limits[i].load(std::memory_order_relaxed))
            {
                return memory_rate_in_place[i].load(std::memory_order_relaxed);
            }
        }
        return copy_bytes_per_ns.load(std::memory_order_relaxed);
    }

    void reset_task_size_chunk_size_defaults() noexcept
    {
        min_chunk_time_configured.store(false, std::memory_order_relaxed);
        set_task_size_chunk_size_defaults({default_min_chunk_time,
            default_chunks_per_core, default_copy_bytes_per_ns});
        set_memory_rates({});
        set_min_iteration_time_ps(0);
        set_core_cost(std::chrono::nanoseconds(0));
        set_start_cost(std::chrono::nanoseconds(0));
        set_continuation_cost(std::chrono::nanoseconds(0));
        executor_min_chunk_times().clear();
        core_kinds().clear();
        any_composition.store(false, std::memory_order_relaxed);
        for (auto& configured : kind_configured)
        {
            configured.store(false, std::memory_order_relaxed);
        }
        for (auto& configured : registered_kind_configured)
        {
            configured.store(false, std::memory_order_relaxed);
        }
        update_chunking_cost_bounds();
    }

    std::string composition_name(std::vector<std::size_t> const& composition)
    {
        std::string name;
        for (std::size_t kind = 0; kind != composition.size(); ++kind)
        {
            if (composition[kind] == 0)
            {
                continue;
            }
            if (!name.empty())
            {
                name += '_';
            }
            name +=
                std::to_string(composition[kind]) + 'k' + std::to_string(kind);
        }
        return name;
    }

    std::vector<std::size_t> parse_composition(std::string_view name)
    {
        std::vector<std::size_t> composition;
        while (!name.empty())
        {
            std::size_t const end = (std::min) (name.find('_'), name.size());
            std::string_view const part = name.substr(0, end);
            std::size_t const k = part.find('k');
            std::size_t count = 0;
            std::size_t kind = 0;
            if (k == std::string_view::npos || k == 0 || k + 1 == part.size())
            {
                return {};
            }
            char const* const first = part.data();
            char const* const middle = first + k;
            char const* const last = first + part.size();
            auto const [count_end, count_error] =
                std::from_chars(first, middle, count);
            auto const [kind_end, kind_error] =
                std::from_chars(middle + 1, last, kind);
            if (count_error != std::errc() || count_end != middle ||
                kind_error != std::errc() || kind_end != last || count == 0 ||
                kind > 255)
            {
                return {};
            }
            if (composition.size() <= kind)
            {
                composition.resize(kind + 1, 0);
            }
            if (composition[kind] != 0)
            {
                return {};
            }
            composition[kind] = count;

            if (end == name.size())
            {
                break;
            }
            name.remove_prefix(end + 1);
            if (name.empty())
            {
                return {};
            }
        }
        return composition;
    }

    std::vector<std::size_t> get_pool_composition(
        hpx::threads::mask_cref_type pus)
    {
        auto const& kinds = core_kinds();
        std::vector<std::size_t> composition;
        std::size_t const size = hpx::threads::mask_size(pus);
        for (std::size_t pu = 0; pu != size; ++pu)
        {
            if (!hpx::threads::test(pus, pu))
            {
                continue;
            }
            std::size_t const kind = pu < kinds.size() ? kinds[pu] : 0;
            if (composition.size() <= kind)
            {
                composition.resize(kind + 1, 0);
            }
            ++composition[kind];
        }
        return composition;
    }

    void set_core_kinds(std::vector<std::size_t> kinds)
    {
        core_kinds() = HPX_MOVE(kinds);
        new_costs_generation();
    }

    std::uint64_t get_chunking_costs_generation() noexcept
    {
        return costs_generation.load(std::memory_order_acquire);
    }

    chunking_costs_cache const& get_pool_chunking_costs_cache(
        std::size_t const pool_index) noexcept
    {
        return pool_caches[pool_index % num_pool_chunking_costs_caches];
    }

    bool has_executor_compositions() noexcept
    {
        return any_composition.load(std::memory_order_relaxed);
    }

    namespace {

        // the value of the given member configured for the executor and the
        // composition of its pool (if given), else for the number of its
        // worker threads, else for all numbers, else the given default
        std::chrono::nanoseconds get_executor_value(
            std::string_view const executor, std::size_t const pool_size,
            std::chrono::nanoseconds executor_min_chunk_time::* const member,
            std::chrono::nanoseconds result,
            std::vector<std::size_t> const* const composition =
                nullptr) noexcept
        {
            bool sized = false;
            for (auto const& entry : executor_min_chunk_times())
            {
                if (entry.executor != executor || (entry.*member).count() < 0)
                {
                    continue;
                }
                if (!entry.composition.empty())
                {
                    if (composition != nullptr &&
                        entry.composition == *composition)
                    {
                        return entry.*member;
                    }
                    continue;
                }
                if (entry.pool_size == pool_size)
                {
                    result = entry.*member;
                    sized = true;
                }
                else if (entry.pool_size == 0 && !sized)
                {
                    result = entry.*member;
                }
            }
            return result;
        }

        // the table of the cores by work configured for the executor and the
        // composition of its pool (if given), else for the number of its
        // worker threads, else for all numbers, else none (as
        // get_executor_value)
        std::vector<cores_by_work_entry> const* get_executor_cores_by_work(
            std::string_view const executor, std::size_t const pool_size,
            std::vector<std::size_t> const* const composition) noexcept
        {
            std::vector<cores_by_work_entry> const* result = nullptr;
            bool sized = false;
            for (auto const& entry : executor_min_chunk_times())
            {
                if (entry.executor != executor || entry.cores_by_work.empty())
                {
                    continue;
                }
                if (!entry.composition.empty())
                {
                    if (composition != nullptr &&
                        entry.composition == *composition)
                    {
                        return &entry.cores_by_work;
                    }
                    continue;
                }
                if (entry.pool_size == pool_size)
                {
                    result = &entry.cores_by_work;
                    sized = true;
                }
                else if (entry.pool_size == 0 && !sized)
                {
                    result = &entry.cores_by_work;
                }
            }
            return result;
        }

        // an executor's cost of a continuation, the default of its kind for
        // one of 0 (see get_default_continuation_cost)
        std::chrono::nanoseconds continuation_cost(
            std::string_view const executor, kind_of_executor const& kind,
            std::size_t const pool_size,
            std::vector<std::size_t> const* const composition) noexcept
        {
            auto const fallback =
                continuation_cost_of_kind(executor, kind.registered);
            auto const cost = get_executor_value(executor, pool_size,
                &executor_min_chunk_time::continuation_cost, fallback,
                composition);
            return cost.count() > 0 ? cost : fallback;
        }

        chunking_costs get_executor_costs(std::string_view const executor,
            std::size_t const pool_size,
            std::vector<std::size_t> const* const composition) noexcept
        {
            kind_of_executor const kind = kind_of(executor);
            return {get_executor_value(executor, pool_size,
                        &executor_min_chunk_time::min_chunk_time,
                        std::chrono::nanoseconds(min_chunk_time_of_kind(kind)),
                        composition),
                get_executor_value(executor, pool_size,
                    &executor_min_chunk_time::core_cost,
                    std::chrono::nanoseconds(core_cost_of_kind(kind)),
                    composition),
                get_executor_value(executor, pool_size,
                    &executor_min_chunk_time::start_cost,
                    std::chrono::nanoseconds(start_cost_of_kind(kind)),
                    composition),
                continuation_cost(executor, kind, pool_size, composition),
                get_executor_cores_by_work(executor, pool_size, composition)};
        }
    }    // namespace

    std::chrono::nanoseconds get_executor_min_chunk_time(
        std::string_view const executor, std::size_t const pool_size) noexcept
    {
        return get_executor_value(executor, pool_size,
            &executor_min_chunk_time::min_chunk_time,
            std::chrono::nanoseconds(
                min_chunk_time_of_kind(kind_of(executor))));
    }

    chunking_costs get_default_chunking_costs() noexcept
    {
        return {std::chrono::nanoseconds(
                    min_chunk_time.load(std::memory_order_relaxed)),
            get_core_cost(), get_start_cost(), get_continuation_cost()};
    }

    chunking_costs get_kind_default_chunking_costs(
        std::string_view const executor) noexcept
    {
        for (kind_defaults const& defaults : kinds_defaults)
        {
            if (defaults.executor == executor)
            {
                return {defaults.min_chunk_time, defaults.core_cost,
                    defaults.start_cost};
            }
        }
        if (registered_kind const* const kind = find_registered_kind(executor))
        {
            return {kind->defaults.min_chunk_time, kind->defaults.core_cost,
                kind->defaults.start_cost, kind->continuation_cost};
        }
        return {std::chrono::nanoseconds(0), std::chrono::nanoseconds(0),
            std::chrono::nanoseconds(0)};
    }

    chunking_cost_bounds get_chunking_cost_bounds(
        chunking_cost_executor const executor) noexcept
    {
        auto const index = static_cast<std::size_t>(executor);
        HPX_ASSERT(index < num_chunking_cost_executors);
        auto const& bounds = cost_bounds[index];
        return {std::chrono::nanoseconds(
                    bounds.min_chunk_time.load(std::memory_order_relaxed)),
            std::chrono::nanoseconds(
                bounds.core_cost.load(std::memory_order_relaxed)),
            std::chrono::nanoseconds(
                bounds.start_cost.load(std::memory_order_relaxed)),
            bounds.without_core_cost.load(std::memory_order_relaxed),
            bounds.single_core_work.load(std::memory_order_relaxed),
            bounds.cores_by_work_from.load(std::memory_order_relaxed)};
    }

    chunking_costs get_executor_chunking_costs(
        std::string_view const executor, std::size_t const pool_size) noexcept
    {
        return get_executor_costs(executor, pool_size, nullptr);
    }

    chunking_costs get_executor_chunking_costs(std::string_view const executor,
        hpx::threads::mask_cref_type pus) noexcept
    {
        return lookup_executor_chunking_costs(executor, pus).costs;
    }

    chunking_costs_lookup lookup_executor_chunking_costs(
        std::string_view const executor,
        hpx::threads::mask_cref_type pus) noexcept
    {
        std::size_t const pool_size = hpx::threads::count(pus);
        if (!has_executor_compositions())
        {
            return {get_executor_costs(executor, pool_size, nullptr), true};
        }

        try
        {
            std::vector<std::size_t> const composition =
                get_pool_composition(pus);
            return {
                get_executor_costs(executor, pool_size, &composition), true};
        }
        catch (...)
        {
            // no memory for the composition: by the number of worker
            // threads, for this lookup only
            return {get_executor_costs(executor, pool_size, nullptr), false};
        }
    }

    std::vector<cores_by_work_entry> parse_cores_by_work(std::string_view text)
    {
        auto const trim = [](std::string_view s) {
            auto const blank = [](char const c) {
                return c == ' ' || c == '\t';
            };
            while (!s.empty() && blank(s.front()))
            {
                s.remove_prefix(1);
            }
            while (!s.empty() && blank(s.back()))
            {
                s.remove_suffix(1);
            }
            return s;
        };

        std::vector<cores_by_work_entry> table;
        if (trim(text).empty())
        {
            return table;
        }
        while (true)
        {
            std::size_t const comma = text.find(',');
            std::string_view const item = text.substr(0, comma);
            std::size_t const colon = item.find(':');
            if (colon == std::string_view::npos)
            {
                return {};
            }

            // the work in microseconds and the number of cores, each the
            // whole of its part
            std::string_view const work_text = trim(item.substr(0, colon));
            std::string_view const cores_text = trim(item.substr(colon + 1));
            // read like the other numbers of the configuration, in the C
            // locale (see the documentation of the section): -1 where it is
            // not a number
            double const work_us = work_text.empty() ?
                -1.0 :
                hpx::util::from_string<double>(std::string(work_text), -1.0);
            std::size_t cores = 0;
            auto const [cores_end, cores_error] =
                std::from_chars(cores_text.data(),
                    cores_text.data() + cores_text.size(), cores);
            if (cores_error != std::errc() ||
                cores_end != cores_text.data() + cores_text.size() ||
                !(work_us >= 0.0 && work_us <= max_cores_by_work_us) ||
                cores == 0)
            {
                return {};
            }
            // in whole picoseconds: a decimal number of microseconds times
            // 1e6 may land just above the picosecond it stands for (2.007 us
            // gives 2007000.0000000002), which a loop of exactly that work
            // would then miss
            double const work_ps = std::round(work_us * 1e6);
            if (!table.empty() && !(work_ps > table.back().work_ps))
            {
                return {};
            }
            table.push_back({work_ps, cores});

            if (comma == std::string_view::npos)
            {
                return table;
            }
            text.remove_prefix(comma + 1);
        }
    }

    void set_executor_min_chunk_times(
        std::vector<executor_min_chunk_time> times)
    {
        bool const compositions = std::any_of(times.begin(), times.end(),
            [](auto const& entry) { return !entry.composition.empty(); });
        for (std::size_t i = 0; i != num_kind_defaults; ++i)
        {
            kind_configured[i].store(
                is_kind_configured(times, kinds_defaults[i].executor),
                std::memory_order_relaxed);
        }
        std::size_t const registered =
            registered_kinds.load(std::memory_order_acquire);
        for (std::size_t i = 0; i != registered; ++i)
        {
            registered_kind_configured[i].store(
                is_kind_configured(
                    times, registered_kinds_defaults[i].defaults.executor),
                std::memory_order_relaxed);
        }
        executor_min_chunk_times() = HPX_MOVE(times);
        any_composition.store(compositions, std::memory_order_relaxed);
        update_chunking_cost_bounds();
    }

    bool register_executor_kind_defaults(
        executor_kind_defaults const& defaults) noexcept
    {
        std::string_view const executor = defaults.executor;
        bool const builtin = std::any_of(std::begin(configured_executors),
            std::end(configured_executors),
            [&](std::string_view const name) { return name == executor; });
        if (executor.empty() || executor.size() > max_registered_kind_name ||
            builtin || defaults.min_chunk_time.count() < 0 ||
            defaults.start_cost.count() < 0 || defaults.core_cost.count() < 0 ||
            defaults.continuation_cost.count() < 0)
        {
            return false;
        }

        bool expected = false;
        while (!registering.compare_exchange_weak(expected, true,
            std::memory_order_acquire, std::memory_order_relaxed))
        {
            expected = false;
        }

        std::size_t const count =
            registered_kinds.load(std::memory_order_relaxed);
        bool const added =
            count != max_registered_kinds && !find_registered_kind(executor);
        if (added)
        {
            registered_kind& kind = registered_kinds_defaults[count];
            std::copy(executor.begin(), executor.end(), kind.name);
            kind.name_size = executor.size();
            kind.defaults = {std::string_view(kind.name, kind.name_size),
                defaults.min_chunk_time, defaults.start_cost,
                defaults.core_cost};
            kind.continuation_cost = defaults.continuation_cost;
            kind.device = defaults.device;
            registered_kind_configured[count].store(
                is_kind_configured(executor_min_chunk_times(), executor),
                std::memory_order_relaxed);
            registered_kinds.store(count + 1, std::memory_order_release);
            new_costs_generation();
        }

        registering.store(false, std::memory_order_release);
        return added;
    }
}    // namespace hpx::execution::experimental::detail
