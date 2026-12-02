//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The thread pool watchdog, enabled through the configuration: its snapshot
// has one sample per pool and one entry per worker, with sane values, while
// tasks run and while other threads read it.

#include <hpx/config.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threadmanager.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#if defined(__linux__) && defined(HPX_WITH_PTHREAD_SETNAME_NP)
#include <cerrno>
#include <filesystem>

#include <sched.h>
#include <sys/types.h>
#include <unistd.h>
#endif

using namespace std::chrono_literals;

///////////////////////////////////////////////////////////////////////////////
// Waits until pred() holds, bounded so that a broken watchdog fails the test
// instead of hanging it.
template <typename Pred>
bool wait_for(Pred&& pred, std::chrono::seconds timeout = 10s)
{
    auto const start = std::chrono::steady_clock::now();
    while (!pred())
    {
        if (std::chrono::steady_clock::now() - start > timeout)
            return false;
        hpx::this_thread::sleep_for(1ms);
    }
    return true;
}

void spin_for(std::chrono::microseconds d)
{
    auto const end = std::chrono::steady_clock::now() + d;
    while (std::chrono::steady_clock::now() < end)
    {
    }
}

// The values every sample must have, whatever the load.
void check_sample(hpx::threads::thread_pool_watchdog_sample const& s)
{
    HPX_TEST_EQ(s.workers.size(), hpx::resource::get_num_threads(s.pool_name));
    HPX_TEST_LT(std::uint64_t(0), s.sequence);
    HPX_TEST(s.timestamp != std::chrono::steady_clock::time_point());

    std::int64_t queue_length = 0;
    std::int64_t max_queue_length = 0;
    [[maybe_unused]] std::int64_t executed = 0;
    [[maybe_unused]] std::int64_t stolen = 0;
    std::size_t idle_rate_workers = 0;
    for (auto const& w : s.workers)
    {
        HPX_TEST_LTE(std::int64_t(0), w.queue_length);
        queue_length += w.queue_length;
        max_queue_length = (std::max) (max_queue_length, w.queue_length);

#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
        HPX_TEST_LTE(std::int64_t(0), w.executed_threads);
        executed += w.executed_threads;
#else
        HPX_TEST_EQ(w.executed_threads, std::int64_t(-1));
#endif
#if defined(HPX_HAVE_THREAD_STEALING_COUNTS)
        HPX_TEST_LTE(std::int64_t(0), w.stolen_from);
        HPX_TEST_LTE(std::int64_t(0), w.stolen_to);
        stolen += w.stolen_to;
#else
        HPX_TEST_EQ(w.stolen_from, std::int64_t(-1));
        HPX_TEST_EQ(w.stolen_to, std::int64_t(-1));
#endif
        if (w.idle_rate != -1.0)
        {
            HPX_TEST(w.idle_rate >= 0.0 && w.idle_rate <= 1.0);
            ++idle_rate_workers;
        }
    }
#if !defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS) ||                             \
    !defined(HPX_HAVE_THREAD_IDLE_RATES)
    HPX_TEST_EQ(idle_rate_workers, std::size_t(0));
#endif

    HPX_TEST_EQ(s.queue_length, queue_length);
    HPX_TEST_EQ(s.max_queue_length, max_queue_length);
#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
    HPX_TEST_EQ(s.executed_threads, executed);
#else
    HPX_TEST_EQ(s.executed_threads, std::int64_t(-1));
#endif
#if defined(HPX_HAVE_THREAD_STEALING_COUNTS)
    HPX_TEST_EQ(s.stolen, stolen);
#else
    HPX_TEST_EQ(s.stolen, std::int64_t(-1));
#endif
    HPX_TEST_EQ(s.idle_rate_workers, idle_rate_workers);
    if (idle_rate_workers == 0)
        HPX_TEST_EQ(s.idle_rate, -1.0);
    else
        HPX_TEST(s.idle_rate >= 0.0 && s.idle_rate <= 1.0);
}

#if defined(__linux__) && defined(HPX_WITH_PTHREAD_SETNAME_NP)
// Whether an operating system thread of this process has the given name.
bool has_thread_named(std::string const& name)
{
    for (auto const& task :
        std::filesystem::directory_iterator("/proc/self/task"))
    {
        std::ifstream comm(task.path() / "comm");
        std::string n;
        if (std::getline(comm, n) && n == name)
            return true;
    }
    return false;
}

// The processing units the thread with the given id may run on, or nothing if
// they can't be read; error then says why. The CPU set holds operating system
// numbers; a helper thread takes it over so that the topology translates it to
// the numbers of the masks.
std::optional<hpx::threads::mask_type> allowed_pus_of(
    pid_t tid, std::string& error)
{
    // cpu_set_t has room for CPU_SETSIZE CPUs only, too few for some machines
    std::size_t const cpus = (std::max) (static_cast<std::size_t>(CPU_SETSIZE),
        hpx::threads::get_topology().get_number_of_pus());
    std::size_t const size = CPU_ALLOC_SIZE(cpus);
    std::unique_ptr<cpu_set_t, void (*)(cpu_set_t*)> const set(
        CPU_ALLOC(cpus), [](cpu_set_t* s) { CPU_FREE(s); });
    if (!set || sched_getaffinity(tid, size, set.get()) != 0)
    {
        error = "sched_getaffinity: " + std::system_category().message(errno);
        return std::nullopt;
    }

    std::optional<hpx::threads::mask_type> mask;
    std::thread([&] {
        hpx::error_code ec(hpx::throwmode::lightweight);
        if (sched_setaffinity(0, size, set.get()) != 0)
        {
            error =
                "sched_setaffinity: " + std::system_category().message(errno);
            return;
        }
        hpx::threads::mask_type m =
            hpx::threads::get_topology().get_cpubind_mask(ec);
        if (ec)
            error = "get_cpubind_mask: " + ec.get_message();
        else
            mask = std::move(m);
    }).join();
    return mask;
}

// The processing units the thread with the given name may run on, or nothing
// if there is no such thread or they can't be read.
std::optional<hpx::threads::mask_type> allowed_pus_of_thread_named(
    std::string const& name, std::string& error)
{
    for (auto const& task :
        std::filesystem::directory_iterator("/proc/self/task"))
    {
        std::ifstream comm(task.path() / "comm");
        std::string n;
        if (std::getline(comm, n) && n == name)
        {
            return allowed_pus_of(
                static_cast<pid_t>(std::stol(task.path().filename().string())),
                error);
        }
    }
    error = "no thread named " + name;
    return std::nullopt;
}

bool same_pus(
    hpx::threads::mask_cref_type lhs, hpx::threads::mask_cref_type rhs)
{
    using hpx::threads::mask_size;
    using hpx::threads::test;

    std::size_t const size = (std::max) (mask_size(lhs), mask_size(rhs));
    for (std::size_t i = 0; i != size; ++i)
    {
        if ((i < mask_size(lhs) && test(lhs, i)) !=
            (i < mask_size(rhs) && test(rhs, i)))
        {
            return false;
        }
    }
    return true;
}

// A joined thread can still be listed in /proc for a moment.
bool no_thread_named(std::string const& name)
{
    auto const start = std::chrono::steady_clock::now();
    while (has_thread_named(name))
    {
        if (std::chrono::steady_clock::now() - start > 10s)
            return false;
        std::this_thread::sleep_for(1ms);
    }
    return true;
}
#endif

///////////////////////////////////////////////////////////////////////////////
void test_running()
{
    HPX_TEST(hpx::threads::is_thread_pool_watchdog_running());
    HPX_TEST(wait_for([] {
        return hpx::threads::get_thread_pool_watchdog_statistics().samples >= 3;
    }));
#if defined(__linux__) && defined(HPX_WITH_PTHREAD_SETNAME_NP)
    HPX_TEST(has_thread_named("pool-watchdog"));

    // It was started from a worker, which is usually bound to one processing
    // unit, and must be bound like the service threads instead: to the
    // processing units of the first NUMA domain that no worker uses, or to
    // that whole domain. With no used processing units it inherits its mask.
    {
        hpx::threads::mask_type const used =
            hpx::get_runtime().get_thread_manager().get_used_processing_units();
        std::string error;
        std::optional<hpx::threads::mask_type> const expected =
            hpx::threads::any(used) ?
            std::optional<hpx::threads::mask_type>(
                hpx::threads::get_topology().get_service_affinity_mask(used)) :
            allowed_pus_of(getpid(), error);
        std::optional<hpx::threads::mask_type> const allowed =
            allowed_pus_of_thread_named("pool-watchdog", error);

        // Not being able to read a mask fails the check rather than skipping
        // it, so that the binding can't go untested without notice.
        HPX_TEST_MSG(expected && allowed,
            "the processing units couldn't be read: " + error);
        if (expected && allowed)
        {
            HPX_TEST_MSG(same_pus(*expected, *allowed),
                "expected " + hpx::threads::to_string(*expected) +
                    ", allowed " + hpx::threads::to_string(*allowed));
        }
    }
#endif

    // one sample for each pool, in the order of the pools
    auto const snapshot = hpx::threads::get_thread_pool_watchdog_snapshot();
    HPX_TEST_EQ(snapshot.size(), hpx::resource::get_num_thread_pools());
    for (std::size_t p = 0; p != snapshot.size(); ++p)
    {
        HPX_TEST_EQ(snapshot[p].pool_name, hpx::resource::get_pool_name(p));
        check_sample(snapshot[p]);
    }
}

// While tasks run, the watchdog sees them executed and, while the workers are
// busy, waiting in the queues. The snapshot is polled from an operating system
// thread: an HPX thread that polls can wait behind all the tasks in a queue.
void test_load()
{
    using hpx::threads::get_thread_pool_watchdog_snapshot;

    std::uint64_t const first = get_thread_pool_watchdog_snapshot()[0].sequence;

    std::atomic<bool> stop(false);
    std::uint64_t last = first;
    std::int64_t executed = 0;
    std::int64_t max_queue_length = 0;
    std::thread poller([&] {
        while (!stop.load())
        {
            auto const snapshot = get_thread_pool_watchdog_snapshot();
            for (auto const& s : snapshot)
                check_sample(s);

            auto const& s = snapshot[0];
            HPX_TEST_LTE(last, s.sequence);
            if (s.sequence > last)
            {
                // count each sample once; some may be missed between reads
                executed += s.executed_threads;
                max_queue_length =
                    (std::max) (max_queue_length, s.queue_length);
                if (s.sequence == last + 1)
                {
                    HPX_TEST_LT(
                        std::int64_t(0), std::int64_t(s.interval.count()));
                }
                last = s.sequence;
            }
            std::this_thread::sleep_for(50us);
        }
    });

    // more tasks than the workers finish in a few samples
    std::size_t const num_tasks = 500 * hpx::get_num_worker_threads();
    std::atomic<std::size_t> done(0);
    for (std::size_t i = 0; i != num_tasks; ++i)
    {
        hpx::post([&done] {
            spin_for(200us);
            ++done;
        });
    }
    HPX_TEST(wait_for([&] { return done.load() == num_tasks; }, 60s));

    // let the poller see the samples that cover the last tasks
    std::uint64_t const end = get_thread_pool_watchdog_snapshot()[0].sequence;
    HPX_TEST(wait_for([&] {
        return get_thread_pool_watchdog_snapshot()[0].sequence > end + 1;
    }));
    hpx::this_thread::sleep_for(1ms);
    stop = true;
    poller.join();

    HPX_TEST_LT(first, last);
    HPX_TEST_LT(std::int64_t(0), max_queue_length);
#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
    HPX_TEST_LT(std::int64_t(0), executed);
#endif
}

// Many readers at once while the watchdog writes the snapshot.
void test_concurrent_readers()
{
    std::vector<hpx::future<void>> readers;
    for (std::size_t i = 0; i != 2 * hpx::get_num_worker_threads(); ++i)
    {
        readers.push_back(hpx::async([] {
            for (int j = 0; j != 1000; ++j)
            {
                auto const snapshot =
                    hpx::threads::get_thread_pool_watchdog_snapshot();
                HPX_TEST_EQ(
                    snapshot.size(), hpx::resource::get_num_thread_pools());
                for (auto const& s : snapshot)
                    check_sample(s);
                (void) hpx::threads::get_thread_pool_watchdog_statistics();
            }
        }));
    }
    hpx::wait_all(readers);
}

void test_statistics()
{
    auto const stats = hpx::threads::get_thread_pool_watchdog_statistics();
    HPX_TEST_LT(std::uint64_t(0), stats.samples);
    std::int64_t const total = stats.total_time.count();
    std::int64_t const max = stats.max_time.count();
    HPX_TEST_LT(std::int64_t(0), total);
    HPX_TEST_LTE(max, total);
    HPX_TEST_LTE(total / std::int64_t(stats.samples), max);
    HPX_TEST_LTE(stats.late_samples, stats.samples);
}

int hpx_main()
{
    test_running();
    test_load();
    test_concurrent_readers();
    test_statistics();

    // the runtime stops the watchdog when it shuts down
    return hpx::local::finalize();
}

///////////////////////////////////////////////////////////////////////////////
// A second pool with one worker, if there are at least two PUs.
void init_resource_partitioner_handler(
    hpx::resource::partitioner& rp, hpx::program_options::variables_map const&)
{
    std::size_t num_pus = 0;
    for (hpx::resource::numa_domain const& d : rp.numa_domains())
        for (hpx::resource::core const& c : d.cores())
            num_pus += c.pus().size();
    if (num_pus < 2)
        return;

    rp.create_thread_pool(
        "watchdog-test", hpx::resource::scheduling_policy::local_priority_fifo);
    rp.add_resource(
        rp.numa_domains().back().cores().back().pus().back(), "watchdog-test");
}

int main(int argc, char* argv[])
{
    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.thread_pool_watchdog.enable=1",
        "hpx.thread_pool_watchdog.interval=200",
        "hpx.thread_pool_watchdog.trace=2"};
    init_args.rp_callback = &init_resource_partitioner_handler;

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);

    // stopped and joined at shutdown
    HPX_TEST(!hpx::threads::is_thread_pool_watchdog_running());
    HPX_TEST(hpx::threads::get_thread_pool_watchdog_snapshot().empty());
#if defined(__linux__) && defined(HPX_WITH_PTHREAD_SETNAME_NP)
    HPX_TEST(no_thread_named("pool-watchdog"));
#endif

    return hpx::util::report_errors();
}
