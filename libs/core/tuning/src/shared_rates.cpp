//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/tuning/shared_rates.hpp>
#include <hpx/tuning/statistics.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace hpx::tuning {

    namespace {

        namespace ex = hpx::execution::experimental;
        using clock_type = std::chrono::steady_clock;

        // what each sample of a worker moves at least
        constexpr std::size_t sample_bytes = std::size_t(64) << 20;

        // a worker of the default pool as it is bound
        struct worker
        {
            std::size_t pu = 0;
            std::size_t cache_domain = 0;
            std::size_t numa_domain = 0;
        };

        struct machine
        {
            std::vector<worker> workers;    // by worker thread number
            std::size_t cache_size = 0;     // one cache of the shared level
            std::size_t below_size = 0;     // one cache of the level below
            std::size_t cache_total = 0;    // all caches of the shared level
        };

        // The workers of the default pool and the caches they use, from
        // their bindings and the topology: one region of a
        // suspending_fork_join_executor on all of them, each index asking
        // for its own worker number and binding. A worker's cache of the
        // shared level is its core's number over the cores that share one
        // (the cores of one cache are next to each other in the topology's
        // numbering).
        machine discover()
        {
            auto const& topo = hpx::threads::create_topology();
            std::size_t const n =
                ex::processing_units_count(hpx::execution::parallel_executor());

            std::vector<std::size_t> pus(n, std::size_t(-1));
            {
                ex::suspending_fork_join_executor const exec(
                    hpx::threads::thread_priority::default_,
                    hpx::threads::thread_stacksize::small_,
                    ex::suspending_fork_join_executor::loop_schedule::static_);
                hpx::parallel::execution::bulk_sync_execute(
                    exec,
                    [&](std::size_t) {
                        std::size_t const w = hpx::get_worker_thread_num();
                        if (w < n)
                        {
                            pus[w] = hpx::threads::find_first(
                                topo.get_cpubind_mask());
                        }
                    },
                    n);
            }

            machine m;
            for (std::size_t w = 0; w != n; ++w)
            {
                if (pus[w] == std::size_t(-1))
                {
                    throw std::runtime_error("measure_shared_rates: worker " +
                        std::to_string(w) + " ran no index of the region");
                }
            }
            hpx::threads::cache_info const shared =
                topo.get_cache_info(pus[0], 3);
            m.cache_size = shared.size;
            m.below_size = topo.get_cache_info(pus[0], 2).size;
            std::size_t const cores_per_cache =
                shared.cores == 0 ? 1 : shared.cores;
            std::size_t const cores = topo.get_number_of_cores();
            m.cache_total =
                shared.size * ((cores + cores_per_cache - 1) / cores_per_cache);
            for (std::size_t const pu : pus)
            {
                m.workers.push_back(
                    {pu, topo.get_core_number(pu) / cores_per_cache,
                        topo.get_numa_node_number(pu)});
            }
            return m;
        }

        // the memory area's footprint of the shared level in one of its
        // caches: half of it, at most four times the level below
        std::size_t level_footprint(machine const& m)
        {
            std::size_t bytes = m.cache_size / 2;
            if (m.below_size != 0)
                bytes = (std::min) (bytes, 4 * m.below_size);
            return bytes;
        }

        std::size_t memory_footprint(machine const& m)
        {
            return 4 *
                (m.cache_total == 0 ? (std::size_t(512) << 20) : m.cache_total);
        }

        // a suspending_fork_join_executor on the first c workers
        ex::suspending_fork_join_executor executor_on(machine const& m,
            std::size_t const c,
            ex::suspending_fork_join_executor::loop_schedule const schedule)
        {
            hpx::threads::mask_type mask;
            hpx::threads::resize(mask, hpx::threads::hardware_concurrency());
            for (std::size_t w = 0; w != c; ++w)
                hpx::threads::set(mask, m.workers[w].pu);
            return ex::suspending_fork_join_executor(mask,
                hpx::threads::thread_priority::default_,
                hpx::threads::thread_stacksize::small_, schedule);
        }

        // the kernels, as the memory area times them: a memcpy, and an
        // increment of each 8-byte element over one range (which the
        // compiler vectorizes)
        void copy_once(char* const dst, char* const src, std::size_t bytes)
        {
            std::memcpy(dst, src, bytes);
        }

        void change_once(std::uint64_t* const first, std::size_t const words)
        {
            std::for_each(
                first, first + words, [](std::uint64_t& v) { v += 1; });
        }

        // a barrier that spins: the indices of a region start together
        class spin_barrier
        {
        public:
            explicit spin_barrier(std::size_t const n) noexcept
              : n_(n)
            {
            }

            void wait() noexcept
            {
                std::size_t const gen = gen_.load(std::memory_order_acquire);
                if (count_.fetch_add(1, std::memory_order_acq_rel) + 1 == n_)
                {
                    count_.store(0, std::memory_order_relaxed);
                    gen_.fetch_add(1, std::memory_order_release);
                    return;
                }
                while (gen_.load(std::memory_order_acquire) == gen)
                    ;
            }

        private:
            std::size_t const n_;
            std::atomic<std::size_t> count_{0};
            std::atomic<std::size_t> gen_{0};
        };

        // own: each of the first c workers runs the kernel on buffers of
        // its own that it touched first, all of them at once
        summary measure_own(machine const& m, std::size_t const c,
            bool const in_place, bool const memory, std::size_t const repeats,
            std::size_t& bytes_per_worker)
        {
            auto const exec = executor_on(m, c,
                ex::suspending_fork_join_executor::loop_schedule::static_);

            std::vector<std::size_t> in_cache(m.workers.size(), 0);
            for (std::size_t w = 0; w != c; ++w)
                ++in_cache[m.workers[w].cache_domain];

            struct slot
            {
                std::size_t worker = 0;
                std::vector<char> src, dst;
                std::vector<std::uint64_t> data;
                std::size_t passes = 0;
                double bytes = 0.0;
                clock_type::time_point start, end;
            };
            std::vector<slot> slots(c);
            auto const run = [&](auto&& f) {
                hpx::parallel::execution::bulk_sync_execute(
                    exec, [&](std::size_t const i) { f(slots[i]); }, c);
            };
            auto const kernel = [in_place](slot& s, std::size_t const n) {
                for (std::size_t p = 0; p != n; ++p)
                {
                    if (in_place)
                    {
                        change_once(s.data.data(), s.data.size());
                        // keep the passes from being merged
                        s.data[p % s.data.size()] =
                            s.data[(p + 1) % s.data.size()] + 1;
                    }
                    else
                    {
                        copy_once(s.dst.data(), s.src.data(), s.src.size());
                        s.src[p % s.src.size()] = static_cast<char>(
                            s.dst[(p + 1) % s.dst.size()] + 1);
                    }
                }
            };

            // each index takes its buffers on its worker (first touch)
            std::size_t const level = level_footprint(m);
            std::size_t const total = memory_footprint(m);
            run([&](slot& s) {
                s.worker = hpx::get_worker_thread_num();
                std::size_t footprint = memory ? total / c :
                                                 level /
                        in_cache[m.workers[s.worker % m.workers.size()]
                                .cache_domain];
                footprint = (std::max) (footprint / 64 * 64, std::size_t(128));
                std::size_t unit = 0;
                if (in_place)
                {
                    s.data.assign(footprint / sizeof(std::uint64_t), 1);
                    unit = s.data.size() * sizeof(std::uint64_t);
                }
                else
                {
                    s.src.assign(footprint / 2, 1);
                    s.dst.assign(footprint / 2, 0);
                    unit = s.src.size();
                }
                s.passes = (std::max) (std::size_t(1), sample_bytes / unit);
                s.bytes =
                    static_cast<double>(unit) * static_cast<double>(s.passes);
            });

            std::set<std::size_t> used;
            for (slot const& s : slots)
                used.insert(s.worker);
            if (used.size() != c || *used.rbegin() >= c)
            {
                throw std::runtime_error("measure_shared_rates: the indices "
                                         "didn't run on the first " +
                    std::to_string(c) + " workers");
            }
            bytes_per_worker = in_place ?
                slots[0].data.size() * sizeof(std::uint64_t) :
                2 * slots[0].src.size();

            // warm-up: 100 ms of the kernel on all of them at once
            run([&](slot& s) {
                auto const until =
                    clock_type::now() + std::chrono::milliseconds(100);
                while (clock_type::now() < until)
                    kernel(s, 1);
            });

            std::vector<double> rates;
            rates.reserve(repeats);
            for (std::size_t r = 0; r != repeats; ++r)
            {
                spin_barrier barrier(c);
                run([&](slot& s) {
                    barrier.wait();
                    s.start = clock_type::now();
                    kernel(s, s.passes);
                    s.end = clock_type::now();
                });
                auto first = slots[0].start;
                auto last = slots[0].end;
                double bytes = 0.0;
                for (slot const& s : slots)
                {
                    first = (std::min) (first, s.start);
                    last = (std::max) (last, s.end);
                    bytes += s.bytes;
                }
                double const ns =
                    std::chrono::duration<double, std::nano>(last - first)
                        .count();
                rates.push_back(bytes / (std::max) (ns, 1.0));
            }
            return summarize(HPX_MOVE(rates));
        }

        // region: loops of the kernel as dynamic regions of the first c
        // workers, the footprint in chunks_per_core chunks per worker
        summary measure_region(machine const& m, std::size_t const c,
            bool const in_place, bool const memory, std::size_t const repeats,
            std::size_t const chunks_per_core, std::size_t& bytes_per_worker)
        {
            auto const exec = executor_on(m, c,
                ex::suspending_fork_join_executor::loop_schedule::dynamic);

            std::set<std::size_t> caches;
            for (std::size_t w = 0; w != c; ++w)
                caches.insert(m.workers[w].cache_domain);
            std::size_t const total = memory ?
                memory_footprint(m) :
                level_footprint(m) * caches.size();

            std::size_t const chunks =
                (std::max) (chunks_per_core, std::size_t(1)) * c;
            // the bytes a chunk copies or changes, whole cache lines
            std::size_t const chunk_bytes =
                (std::max) ((in_place ? total : total / 2) / chunks / 64 * 64,
                    std::size_t(64));
            std::size_t const unit = chunk_bytes * chunks;
            bytes_per_worker = (in_place ? unit : 2 * unit) / c;

            // not initialized here: the first loop touches each chunk first
            std::unique_ptr<std::uint64_t[]> const src(
                new std::uint64_t[unit / sizeof(std::uint64_t)]);
            std::unique_ptr<std::uint64_t[]> const dst(in_place ?
                    nullptr :
                    new std::uint64_t[unit / sizeof(std::uint64_t)]);
            std::size_t const chunk_words = chunk_bytes / sizeof(std::uint64_t);

            auto const loop = [&](auto&& f) {
                hpx::parallel::execution::bulk_sync_execute(exec, f, chunks);
            };
            auto const body = [&, in_place, chunk_words, chunk_bytes](
                                  std::size_t const i) {
                if (in_place)
                {
                    change_once(src.get() + i * chunk_words, chunk_words);
                }
                else
                {
                    copy_once(
                        reinterpret_cast<char*>(dst.get() + i * chunk_words),
                        reinterpret_cast<char*>(src.get() + i * chunk_words),
                        chunk_bytes);
                }
            };
            loop([&](std::size_t const i) {
                std::memset(src.get() + i * chunk_words, 1, chunk_bytes);
                if (!in_place)
                    std::memset(dst.get() + i * chunk_words, 0, chunk_bytes);
            });

            std::size_t const loops =
                (std::max) (std::size_t(1), sample_bytes * c / unit);

            // warm-up: 100 ms of loops
            auto const until =
                clock_type::now() + std::chrono::milliseconds(100);
            while (clock_type::now() < until)
                loop(body);

            std::size_t const words = unit / sizeof(std::uint64_t);
            std::vector<double> rates;
            rates.reserve(repeats);
            for (std::size_t r = 0; r != repeats; ++r)
            {
                auto const start = clock_type::now();
                for (std::size_t l = 0; l != loops; ++l)
                {
                    loop(body);
                    // keep the loops from being merged
                    src[l % words] = src[(l + 1) % words] + 1;
                }
                double const ns = std::chrono::duration<double, std::nano>(
                    clock_type::now() - start)
                                      .count();
                rates.push_back(static_cast<double>(unit) *
                    static_cast<double>(loops) / (std::max) (ns, 1.0));
            }
            return summarize(HPX_MOVE(rates));
        }

        std::vector<std::size_t> worker_counts(machine const& m)
        {
            std::set<std::size_t> counts;
            std::size_t const n = m.workers.size();
            std::size_t per_cache = 0;
            std::size_t per_numa = 0;
            for (worker const& w : m.workers)
            {
                per_cache += w.cache_domain == m.workers[0].cache_domain;
                per_numa += w.numa_domain == m.workers[0].numa_domain;
            }
            for (std::size_t c = 1; c < per_cache; c *= 2)
                counts.insert(c);
            if (per_cache > 4)
                counts.insert(per_cache / 2 + per_cache / 4);
            for (std::size_t c = per_cache; c <= n; c += per_cache)
            {
                if (c <= 4 * per_cache || c % per_numa == 0)
                    counts.insert(c);
            }
            for (std::size_t c = per_numa; c <= n; c += per_numa)
                counts.insert(c);
            counts.insert(n);
            return {counts.begin(), counts.end()};
        }
    }    // namespace

    std::vector<std::size_t> shared_rate_worker_counts()
    {
        return worker_counts(discover());
    }

    std::vector<shared_rate> measure_shared_rates(
        shared_rate_options const& options)
    {
        machine const m = discover();
        std::vector<std::size_t> const counts =
            options.workers.empty() ? worker_counts(m) : options.workers;

        std::vector<shared_rate> rates;
        for (int const level : options.levels)
        {
            if (level != 0 && m.cache_size == 0)
                continue;    // no shared cache level
            for (std::string const& placement : options.placements)
            {
                for (std::string const& kernel : options.kernels)
                {
                    for (std::size_t const c : counts)
                    {
                        if (c == 0 || c > m.workers.size())
                            continue;
                        std::set<std::size_t> caches, numas;
                        for (std::size_t w = 0; w != c; ++w)
                        {
                            caches.insert(m.workers[w].cache_domain);
                            numas.insert(m.workers[w].numa_domain);
                        }
                        shared_rate rate{kernel, level, placement, c,
                            caches.size(), numas.size(), 0, {}};
                        bool const in_place = kernel == "in_place";
                        bool const memory = level == 0;
                        if (placement == "region")
                        {
                            rate.rate = measure_region(m, c, in_place, memory,
                                options.repeats, options.chunks_per_core,
                                rate.bytes_per_worker);
                        }
                        else if (placement == "own")
                        {
                            rate.rate = measure_own(m, c, in_place, memory,
                                options.repeats, rate.bytes_per_worker);
                        }
                        else
                        {
                            throw std::invalid_argument(
                                "measure_shared_rates: unknown placement '" +
                                placement + "'");
                        }
                        rates.push_back(HPX_MOVE(rate));
                    }
                }
            }
        }
        return rates;
    }

    std::string to_line(shared_rate const& rate)
    {
        std::ostringstream os;
        os << std::setprecision(17) << "shared_rate " << rate.kernel << ' '
           << rate.level << ' ' << rate.placement << ' ' << rate.workers << ' '
           << rate.cache_domains << ' ' << rate.numa_domains << ' '
           << rate.bytes_per_worker << ' ' << rate.rate.count << ' '
           << rate.rate.min << ' ' << rate.rate.q1 << ' ' << rate.rate.median
           << ' ' << rate.rate.q3 << ' ' << rate.rate.p90 << ' '
           << rate.rate.max;
        return os.str();
    }

    std::optional<shared_rate> shared_rate_from_line(std::string const& line)
    {
        std::istringstream is(line);
        std::string tag;
        shared_rate rate;
        if (!(is >> tag) || tag != "shared_rate" ||
            !(is >> rate.kernel >> rate.level >> rate.placement >>
                rate.workers >> rate.cache_domains >> rate.numa_domains >>
                rate.bytes_per_worker >> rate.rate.count >> rate.rate.min >>
                rate.rate.q1 >> rate.rate.median >> rate.rate.q3 >>
                rate.rate.p90 >> rate.rate.max))
        {
            return std::nullopt;
        }
        return rate;
    }
}    // namespace hpx::tuning
