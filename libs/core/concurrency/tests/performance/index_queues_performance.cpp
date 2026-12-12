//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Compares the index queues of the concurrency module: the time per item of
// popping (and, for the extensible queue, pushing) without any work per item,
// for several patterns of use and numbers of threads. Each thread runs on its
// own worker thread (a fork_join_executor with a static schedule).

#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/timing.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using hpx::concurrency::detail::contiguous_index_queue;
using hpx::concurrency::detail::extensible_index_queue;
using hpx::concurrency::detail::non_contiguous_index_queue;

///////////////////////////////////////////////////////////////////////////////
// The queues behind one interface: fill with the items 0, ..., n - 1.
struct contiguous
{
    static constexpr char const* name = "contiguous";
    contiguous_index_queue<> q;

    void fill(std::uint32_t n)
    {
        q.reset(0, n);
    }
    hpx::optional<std::uint32_t> pop_left()
    {
        return q.pop_left();
    }
    hpx::optional<std::uint32_t> pop_right()
    {
        return q.pop_right();
    }
};

struct non_contiguous
{
    static constexpr char const* name = "non_contiguous";
    non_contiguous_index_queue<> q;

    void fill(std::uint32_t n)
    {
        q.reset(0, n, 1);
    }
    hpx::optional<std::uint32_t> pop_left()
    {
        return q.pop_left();
    }
    hpx::optional<std::uint32_t> pop_right()
    {
        return q.pop_right();
    }
};

struct extensible
{
    static constexpr char const* name = "extensible";
    std::vector<std::uint32_t> buffer;
    extensible_index_queue<> q;

    // (pushed by the calling thread, which owns the queue until then)
    void fill(std::uint32_t n)
    {
        buffer.resize(n);
        q.reset(buffer.data(), n);
        for (std::uint32_t i = 0; i != n; ++i)
        {
            q.push_right(i);
        }
    }
    hpx::optional<std::uint32_t> pop_left()
    {
        return q.pop_left();
    }
    hpx::optional<std::uint32_t> pop_right()
    {
        return q.pop_right();
    }
};

///////////////////////////////////////////////////////////////////////////////
// What the threads popped: every item must come out once.
struct tally
{
    std::atomic<std::uint64_t> count{0};
    std::atomic<std::uint64_t> sum{0};

    void add(std::uint64_t c, std::uint64_t s)
    {
        count += c;
        sum += s;
    }

    bool took_all_once(std::uint32_t n) const
    {
        return count == n && sum == static_cast<std::uint64_t>(n) * (n - 1) / 2;
    }
};

using clock_type = std::chrono::steady_clock;

// Runs body(index) on threads worker threads at the same time and returns
// the time from the moment all of them have started to the moment the last
// one has finished.
template <typename Body>
double run_threads(hpx::execution::experimental::fork_join_executor& exec,
    std::size_t threads, Body&& body)
{
    std::atomic<std::size_t> started{0};
    std::atomic<bool> go{false};
    std::vector<clock_type::time_point> ends(threads);
    clock_type::time_point start;

    hpx::parallel::execution::bulk_sync_execute(
        exec,
        [&](std::size_t i) {
            // wait for the others (once, outside the timed part); the first
            // one takes the start time before any of them begins
            ++started;
            if (i == 0)
            {
                while (started.load(std::memory_order_acquire) != threads)
                {
                    HPX_SMT_PAUSE;
                }
                start = clock_type::now();
                go.store(true, std::memory_order_release);
            }
            else
            {
                while (!go.load(std::memory_order_acquire))
                {
                    HPX_SMT_PAUSE;
                }
            }
            body(i);
            ends[i] = clock_type::now();
        },
        hpx::util::counting_shape(std::size_t(0), threads));

    clock_type::time_point const end =
        *std::max_element(ends.begin(), ends.end());
    return std::chrono::duration<double, std::nano>(end - start).count();
}

///////////////////////////////////////////////////////////////////////////////
struct options
{
    std::uint32_t items;
    std::size_t repetitions;
    std::vector<std::size_t> thread_counts;
};

bool all_correct = true;

// Prints the median and the minimum of the times, in ns per item.
void report(std::string const& test, char const* queue, std::size_t threads,
    std::vector<double> times, std::uint32_t items)
{
    std::sort(times.begin(), times.end());
    double const median = times[times.size() / 2] / items;
    double const minimum = times.front() / items;
    std::cout << std::left << std::setw(28) << test << std::setw(16) << queue
              << std::right << std::setw(4) << threads << std::fixed
              << std::setprecision(2) << std::setw(10) << median
              << std::setw(10) << minimum << std::endl;
}

// A, B, C, D: drain a filled queue.
//   left:  all threads pop from the left
//   right: one thread pops from the right (as an owner)
//   mixed: thread 0 pops from the right, the others from the left
enum class drain
{
    left,
    right,
    mixed
};

template <typename Queue>
void test_drain(hpx::execution::experimental::fork_join_executor& exec,
    options const& opt, drain how, std::size_t threads, std::string const& test)
{
    std::vector<double> times;
    for (std::size_t r = 0; r != opt.repetitions; ++r)
    {
        auto queue = std::make_unique<Queue>();
        queue->fill(opt.items);
        tally popped;

        times.push_back(run_threads(exec, threads, [&](std::size_t i) {
            bool const from_right =
                how == drain::right || (how == drain::mixed && i == 0);
            std::uint64_t count = 0;
            std::uint64_t sum = 0;
            while (
                auto item = from_right ? queue->pop_right() : queue->pop_left())
            {
                ++count;
                sum += *item;
            }
            popped.add(count, sum);
        }));

        all_correct = popped.took_all_once(opt.items) && all_correct;
    }
    report(test, Queue::name, threads, times, opt.items);
}

// G: drain in chunks from the left, as the fork-join executors do
void test_chunked(hpx::execution::experimental::fork_join_executor& exec,
    options const& opt, std::size_t threads)
{
    std::vector<double> times;
    for (std::size_t r = 0; r != opt.repetitions; ++r)
    {
        auto queue = std::make_unique<contiguous>();
        queue->fill(opt.items);
        tally popped;
        auto const divisor = static_cast<std::uint32_t>(threads);

        times.push_back(run_threads(exec, threads, [&](std::size_t) {
            std::uint64_t count = 0;
            std::uint64_t sum = 0;
            while (auto chunk = queue->q.pop_left_chunk(divisor))
            {
                for (std::uint32_t item = chunk->first; item != chunk->second;
                    ++item)
                {
                    ++count;
                    sum += item;
                }
            }
            popped.add(count, sum);
        }));

        all_correct = popped.took_all_once(opt.items) && all_correct;
    }
    report("G drain chunks left", contiguous::name, threads, times, opt.items);
}

// E, F: thread 0 owns the queue: it pushes bursts of items and pops one item
// from the right after each burst (as a worker that releases burst jobs and
// runs one of them), then pops what is left. The other threads steal from the
// left until the owner is done and the queue is empty. With burst 1 and one
// thread this is push, pop, push, pop, ...
void test_extend(hpx::execution::experimental::fork_join_executor& exec,
    options const& opt, std::uint32_t burst, std::size_t threads,
    std::string const& test)
{
    std::vector<double> times;
    std::vector<std::uint32_t> buffer(opt.items);
    for (std::size_t r = 0; r != opt.repetitions; ++r)
    {
        auto queue = std::make_unique<extensible_index_queue<>>(
            buffer.data(), opt.items);
        std::atomic<bool> owner_done{false};
        tally popped;

        times.push_back(run_threads(exec, threads, [&](std::size_t i) {
            std::uint64_t count = 0;
            std::uint64_t sum = 0;
            if (i == 0)
            {
                std::uint32_t next = 0;
                while (next != opt.items)
                {
                    for (std::uint32_t b = 0; b != burst && next != opt.items;
                        ++b)
                    {
                        queue->push_right(next++);
                    }
                    if (auto item = queue->pop_right())
                    {
                        ++count;
                        sum += *item;
                    }
                }
                while (auto item = queue->pop_right())
                {
                    ++count;
                    sum += *item;
                }
                owner_done.store(true, std::memory_order_release);
            }
            else
            {
                while (true)
                {
                    bool const done =
                        owner_done.load(std::memory_order_acquire);
                    if (auto item = queue->pop_left())
                    {
                        ++count;
                        sum += *item;
                    }
                    else if (done)
                    {
                        // (the owner pushes nothing after it is done)
                        break;
                    }
                    else
                    {
                        HPX_SMT_PAUSE;
                    }
                }
            }
            popped.add(count, sum);
        }));

        all_correct = popped.took_all_once(opt.items) && all_correct;
    }
    report(test, extensible::name, threads, times, opt.items);
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    options opt;
    opt.items = vm["items"].as<std::uint32_t>();
    opt.repetitions = vm["repetitions"].as<std::size_t>();
    if (opt.items == 0 || opt.repetitions == 0)
    {
        std::cerr << "items and repetitions must be larger than zero\n";
        hpx::local::finalize();
        return EXIT_FAILURE;
    }

    std::size_t const cores = hpx::get_num_worker_threads();
    for (std::size_t t = 1; t < cores; t *= 2)
    {
        opt.thread_counts.push_back(t);
    }
    opt.thread_counts.push_back(cores);

    hpx::execution::experimental::fork_join_executor exec(
        hpx::threads::thread_priority::bound,
        hpx::threads::thread_stacksize::small_,
        hpx::execution::experimental::fork_join_executor::loop_schedule::
            static_);

    std::cout << "items " << opt.items << ", repetitions " << opt.repetitions
              << ", ns per item: median, minimum\n";
    std::cout << std::left << std::setw(28) << "test" << std::setw(16)
              << "queue" << std::right << std::setw(4) << "thr" << std::setw(10)
              << "median" << std::setw(10) << "min" << std::endl;

    // A, B: one thread drains from one end
    test_drain<contiguous>(exec, opt, drain::left, 1, "A drain left");
    test_drain<non_contiguous>(exec, opt, drain::left, 1, "A drain left");
    test_drain<extensible>(exec, opt, drain::left, 1, "A drain left");
    test_drain<contiguous>(exec, opt, drain::right, 1, "B drain right");
    test_drain<non_contiguous>(exec, opt, drain::right, 1, "B drain right");
    test_drain<extensible>(exec, opt, drain::right, 1, "B drain right");

    for (std::size_t const t : opt.thread_counts)
    {
        if (t == 1)
        {
            continue;
        }
        // C: all threads drain from the left
        test_drain<contiguous>(exec, opt, drain::left, t, "C all left");
        test_drain<non_contiguous>(exec, opt, drain::left, t, "C all left");
        test_drain<extensible>(exec, opt, drain::left, t, "C all left");

        // D: an owner from the right, thieves from the left
        test_drain<contiguous>(exec, opt, drain::mixed, t, "D owner right");
        test_drain<non_contiguous>(exec, opt, drain::mixed, t, "D owner right");
        test_drain<extensible>(exec, opt, drain::mixed, t, "D owner right");
    }

    // E: push and pop by the owner alone
    test_extend(exec, opt, 1, 1, "E push+pop");
    test_extend(exec, opt, 4, 1, "E push 4 pop 1");

    // F: the owner pushes bursts, the others steal
    for (std::size_t const t : opt.thread_counts)
    {
        if (t != 1)
        {
            test_extend(exec, opt, 4, t, "F push 4 pop 1 + thieves");
        }
    }

    // G: chunked pops, for reference
    for (std::size_t const t : opt.thread_counts)
    {
        test_chunked(exec, opt, t);
    }

    hpx::local::finalize();
    if (!all_correct)
    {
        std::cout << "ERROR: an item was lost or popped twice\n";
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

int main(int argc, char* argv[])
{
    hpx::program_options::options_description desc(
        "usage: " HPX_APPLICATION_STRING " [options]");
    // clang-format off
    desc.add_options()
        ("items", hpx::program_options::value<std::uint32_t>()
            ->default_value(1 << 20), "the number of items per run")
        ("repetitions", hpx::program_options::value<std::size_t>()
            ->default_value(7), "the number of runs per case");
    // clang-format on

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc;
    return hpx::local::init(hpx_main, argc, argv, init_args);
}
