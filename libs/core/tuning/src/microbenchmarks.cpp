//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/tuning/microbenchmarks.hpp>
#include <hpx/tuning/statistics.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

#if defined(HPX_WINDOWS)
#include <windows.h>
#elif defined(__linux__)
#include <sys/prctl.h>
#endif

// These measurements describe the machine and the operating system, not
// HPX's runtime, so they use the threads and the condition variable of the
// standard library on purpose: the scheduler's timed waits are those of
// std::condition_variable, and a woken worker is a thread of the operating
// system.

namespace hpx::tuning {

    namespace {

        using clock = std::chrono::steady_clock;

        double microseconds(clock::duration const d)
        {
            return std::chrono::duration<double, std::micro>(d).count();
        }
    }    // namespace

    summary measure_clock_read(microbenchmark_options const& options)
    {
        constexpr int reads = 1000;
        std::vector<double> ns;
        ns.reserve(options.repeats);
        for (std::size_t r = 0; r != options.repeats; ++r)
        {
            auto const start = clock::now();
            clock::time_point last = start;
            for (int i = 0; i != reads; ++i)
            {
                last = clock::now();
            }
            ns.push_back(1000.0 * microseconds(last - start) / reads);
        }
        return summarize(HPX_MOVE(ns));
    }

    summary measure_spin_rate(microbenchmark_options const& options)
    {
        // the calibration of the scheduler's spin (scheduler_base), repeated
        constexpr int rounds = 1000;
        std::atomic<std::size_t> queue_length{0};
        std::vector<double> rates;
        rates.reserve(options.repeats);
        for (std::size_t r = 0; r != options.repeats; ++r)
        {
            auto const start = clock::now();
            for (int i = 0; i != rounds; ++i)
            {
                for (std::uint32_t p = 0; p !=
                    threads::policies::scheduling_policy::
                        calibration_pauses_per_round;
                    ++p)
                {
                    HPX_SMT_PAUSE;
                }
                if (queue_length.load(std::memory_order_relaxed) != 0)
                    break;
            }
            // HPX_SMT_PAUSE may be empty, keep the rate finite
            double const us = microseconds(clock::now() - start);
            rates.push_back(rounds / (us > 0.001 ? us : 0.001));
        }
        return summarize(HPX_MOVE(rates));
    }

    std::vector<timed_wait> measure_timed_waits(
        double const max_us, microbenchmark_options const& options)
    {
        std::mutex mtx;
        std::condition_variable cond;
        std::vector<timed_wait> waits;
        for (double requested = 1.0; requested <= max_us; requested *= 2.0)
        {
            auto const period = std::chrono::duration_cast<clock::duration>(
                std::chrono::duration<double, std::micro>(requested));
            std::vector<double> actual;
            actual.reserve(options.repeats);
            for (std::size_t r = 0; r != options.repeats; ++r)
            {
                std::unique_lock<std::mutex> l(mtx);
                auto const start = clock::now();
                // nobody notifies: the wait ends when its period runs out (or
                // spuriously, which shows up as a short outlier)
                cond.wait_for(l, period);
                actual.push_back(microseconds(clock::now() - start));
            }
            waits.push_back(timed_wait{requested, summarize(HPX_MOVE(actual))});
        }
        return waits;
    }

    wake_cost measure_wake_cost(microbenchmark_options const& options)
    {
        wake_cost result;

        // a thread asleep on a condition variable, woken by a notification
        {
            std::mutex mtx;
            std::condition_variable cond;
            bool ready = false;
            bool done = false;
            clock::time_point notified;
            std::vector<double> latency;
            latency.reserve(options.repeats);

            std::thread waiter([&] {
                std::unique_lock<std::mutex> l(mtx);
                for (std::size_t r = 0; r != options.repeats; ++r)
                {
                    cond.wait(l, [&] { return ready || done; });
                    if (done)
                        return;
                    latency.push_back(microseconds(clock::now() - notified));
                    ready = false;
                    cond.notify_all();
                }
            });
            for (std::size_t r = 0; r != options.repeats; ++r)
            {
                // give the waiter time to go to sleep
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                {
                    std::lock_guard<std::mutex> l(mtx);
                    ready = true;
                    notified = clock::now();
                }
                cond.notify_all();
                std::unique_lock<std::mutex> l(mtx);
                cond.wait(l, [&] { return !ready; });
            }
            {
                std::lock_guard<std::mutex> l(mtx);
                done = true;
            }
            cond.notify_all();
            waiter.join();
            result.asleep_us = summarize(HPX_MOVE(latency));
        }

        // a thread spinning on a flag
        {
            std::atomic<std::int64_t> signal{0};    // nanoseconds since epoch
            std::atomic<bool> seen{false};
            std::atomic<bool> done{false};
            std::vector<double> latency;
            latency.reserve(options.repeats);

            std::thread spinner([&] {
                while (!done.load(std::memory_order_acquire))
                {
                    std::int64_t const s =
                        signal.load(std::memory_order_acquire);
                    if (s != 0)
                    {
                        auto const now = std::chrono::duration_cast<
                            std::chrono::nanoseconds>(
                            clock::now().time_since_epoch())
                                             .count();
                        latency.push_back(
                            static_cast<double>(now - s) / 1000.0);
                        signal.store(0, std::memory_order_relaxed);
                        seen.store(true, std::memory_order_release);
                    }
                    HPX_SMT_PAUSE;
                }
            });
            for (std::size_t r = 0; r != options.repeats; ++r)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                seen.store(false, std::memory_order_relaxed);
                signal.store(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(
                        clock::now().time_since_epoch())
                        .count(),
                    std::memory_order_release);
                // yield, not spin: where both threads have only one CPU,
                // a spinning wait would keep the spinner from running
                // until the scheduler preempts it, and the time measured
                // would be that; on more CPUs the spinner measures its own
                // latency, which the yield doesn't change
                while (!seen.load(std::memory_order_acquire))
                    std::this_thread::yield();
            }
            done.store(true, std::memory_order_release);
            spinner.join();
            result.spinning_us = summarize(HPX_MOVE(latency));
        }
        return result;
    }

    namespace {

        // The kernel of measure_spin_cost: integer arithmetic over a buffer
        // that stays in the core's own caches (32 KiB), so that it measures
        // what spinning neighbours take from a busy core (its clock, shared
        // resources), not the memory system. Returns a value that depends on
        // all of the work, so that none of it is left out.
        std::uint64_t spin_cost_kernel(
            std::vector<std::uint64_t>& buffer, std::size_t const passes)
        {
            std::uint64_t x = 0x9e3779b97f4a7c15ull;
            for (std::size_t p = 0; p != passes; ++p)
            {
                for (auto& v : buffer)
                {
                    x = x * 6364136223846793005ull + v + 1442695040888963407ull;
                    v = x ^ (x >> 29);
                }
            }
            return x;
        }

        // threads spinning as an idle worker spins, each bound to one of the
        // given masks, until stopped (destroyed); bound() says whether every
        // one of them was bound
        class spinners
        {
        public:
            spinners(threads::topology const& topo,
                std::vector<threads::mask_type> const& masks)
            {
                threads_.reserve(masks.size());
                try
                {
                    for (threads::mask_type const& mask : masks)
                    {
                        threads_.emplace_back([this, &topo, mask] {
                            error_code ec(throwmode::lightweight);
                            topo.set_thread_affinity_mask(mask, ec);
                            if (ec)
                                unbound_.store(true, std::memory_order_relaxed);
                            running_.fetch_add(1, std::memory_order_release);
                            while (!stop_.load(std::memory_order_relaxed))
                            {
                                for (std::uint32_t i = 0; i !=
                                    threads::policies::scheduling_policy::
                                        calibration_pauses_per_round;
                                    ++i)
                                {
                                    HPX_SMT_PAUSE;
                                }
                            }
                        });
                    }
                }
                catch (...)
                {
                    // a thread that couldn't be started: stop and join those
                    // that were, then report the failure
                    stop();
                    throw;
                }
                // every spinner bound and spinning before the kernel starts
                while (
                    running_.load(std::memory_order_acquire) != threads_.size())
                {
                    std::this_thread::yield();
                }
            }

            spinners(spinners const&) = delete;
            spinners& operator=(spinners const&) = delete;

            ~spinners()
            {
                stop();
            }

            [[nodiscard]] bool bound() const noexcept
            {
                return !unbound_.load(std::memory_order_relaxed);
            }

        private:
            void stop() noexcept
            {
                stop_.store(true, std::memory_order_relaxed);
                for (auto& t : threads_)
                    t.join();
                threads_.clear();
            }

            std::atomic<bool> stop_{false};
            std::atomic<bool> unbound_{false};
            std::atomic<std::size_t> running_{0};
            std::vector<std::thread> threads_;
        };

        double slowdown(summary const& with, summary const& alone) noexcept
        {
            if (with.count == 0 || alone.median <= 0.0)
                return -1.0;
            return (std::max) (with.median / alone.median - 1.0, 0.0);
        }
    }    // namespace

    spin_cost measure_spin_cost(
        threads::topology const& topo, microbenchmark_options const& options)
    {
        spin_cost result;
        std::size_t const cores = topo.get_number_of_cores();

        // the placements: none, one neighbouring core, all other cores, the
        // sibling of the kernel's processing unit
        std::vector<threads::mask_type> const none;
        std::vector<threads::mask_type> neighbour;
        std::vector<threads::mask_type> all_others;
        std::vector<threads::mask_type> sibling;
        for (std::size_t core = 1; core < cores; ++core)
        {
            all_others.push_back(topo.init_thread_affinity_mask(core, 0));
        }
        if (!all_others.empty())
            neighbour.push_back(all_others.front());
        if (cores != 0 && topo.get_number_of_core_pus(0) > 1)
            sibling.push_back(topo.init_thread_affinity_mask(0, 1));
        result.spinning_cores = all_others.size();

        // A placement counts only where every thread was bound as it says:
        // the kernel's thread, else nothing is measured, and the spinners,
        // else that placement isn't (a placement that wasn't measured stays
        // -1, apart from one that was and costs nothing). An exception in
        // the kernel's thread is reported here, after it was joined.
        std::vector<std::vector<double>> ms(4);
        bool unbound[4] = {false, false, false, false};
        std::exception_ptr failure;
        std::atomic<std::uint64_t> kernel_result{0};
        auto const measure = [&] {
            error_code ec(throwmode::lightweight);
            topo.set_thread_affinity_mask(
                topo.init_thread_affinity_mask(0, 0), ec);
            if (ec)
            {
                unbound[0] = true;
                return;
            }

            // passes for about 5 ms alone, counted on a core that has run
            // the kernel for 20 ms first (at the clock it then keeps)
            std::vector<std::uint64_t> buffer(4096, 1);
            std::size_t passes = 16;
            std::uint64_t sink = 0;
            for (auto const warm = clock::now();
                microseconds(clock::now() - warm) < 20000.0;)
            {
                sink += spin_cost_kernel(buffer, passes);
            }
            for (;;)
            {
                auto const start = clock::now();
                sink += spin_cost_kernel(buffer, passes);
                if (microseconds(clock::now() - start) >= 5000.0 ||
                    passes >= (std::size_t(1) << 24))
                {
                    break;
                }
                passes *= 2;
            }

            // A quarter of the kernel untimed first: the core runs at the
            // clock it has under the placement when the timing starts (a
            // pause, a sleep or a yield before the timing would let it slow
            // down and ramp up again within the timed kernel).
            auto const time_kernel = [&] {
                sink += spin_cost_kernel(
                    buffer, (std::max) (passes / 4, std::size_t(1)));
                auto const start = clock::now();
                sink += spin_cost_kernel(buffer, passes);
                return microseconds(clock::now() - start) / 1000.0;
            };
            std::vector<threads::mask_type> const* const placements[] = {
                &none, &neighbour, &all_others, &sibling};
            for (std::size_t r = 0; r != options.repeats; ++r)
            {
                // the order of the placements rotates with the repeat
                for (std::size_t k = 0; k != 4; ++k)
                {
                    std::size_t const i = (k + r) % 4;
                    if (unbound[i] || (i != 0 && placements[i]->empty()))
                        continue;
                    spinners const spin(topo, *placements[i]);
                    if (!spin.bound())
                    {
                        unbound[i] = true;
                        continue;
                    }
                    ms[i].push_back(time_kernel());
                }
            }
            // keep the kernel's result, so that none of its work is left
            // out
            kernel_result.store(sink, std::memory_order_relaxed);
        };
        std::thread kernel_thread([&] {
            try
            {
                measure();
            }
            catch (...)
            {
                failure = std::current_exception();
            }
        });
        kernel_thread.join();
        if (failure)
            std::rethrow_exception(failure);

        // nothing measured without the kernel's own core
        if (unbound[0])
            return result;
        for (std::size_t i = 1; i != 4; ++i)
        {
            if (unbound[i])
                ms[i].clear();
        }

        result.alone_ms = summarize(ms[0]);
        if (!ms[1].empty())
        {
            result.neighbour_p = rank_test_larger_p(ms[0], ms[1]);
            result.neighbour_ms = summarize(HPX_MOVE(ms[1]));
            result.neighbour = slowdown(result.neighbour_ms, result.alone_ms);
        }
        if (!ms[2].empty())
        {
            result.all_others_p = rank_test_larger_p(ms[0], ms[2]);
            result.all_others_ms = summarize(HPX_MOVE(ms[2]));
            result.all_others = slowdown(result.all_others_ms, result.alone_ms);
        }
        if (!ms[3].empty())
        {
            result.sibling_p = rank_test_larger_p(ms[0], ms[3]);
            result.sibling_ms = summarize(HPX_MOVE(ms[3]));
            result.sibling = slowdown(result.sibling_ms, result.alone_ms);
        }
        return result;
    }

    double timer_resolution_us() noexcept
    {
#if defined(HPX_WINDOWS)
        // NtQueryTimerResolution(&coarsest, &finest, &current), in units of
        // 100 ns; ntdll has no import library in the SDK by default
        using query_function = LONG(NTAPI*)(PULONG, PULONG, PULONG);
        HMODULE const ntdll = ::GetModuleHandleW(L"ntdll.dll");
        if (ntdll == nullptr)
            return 0.0;
        auto const query =
            reinterpret_cast<query_function>(reinterpret_cast<void*>(
                ::GetProcAddress(ntdll, "NtQueryTimerResolution")));
        if (query == nullptr)
            return 0.0;
        ULONG coarsest = 0, finest = 0, current = 0;
        if (query(&coarsest, &finest, &current) != 0)
            return 0.0;
        return static_cast<double>(current) / 10.0;
#elif defined(__linux__)
        // the slack in nanoseconds is the return value
        int const slack = ::prctl(PR_GET_TIMERSLACK, 0, 0, 0, 0);
        if (slack < 0)
            return 0.0;
        return static_cast<double>(slack) / 1000.0;
#else
        return 0.0;
#endif
    }
}    // namespace hpx::tuning
