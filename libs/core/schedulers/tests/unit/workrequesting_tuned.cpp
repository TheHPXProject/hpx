//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The local-workrequesting-tuned-fifo scheduler counts what becomes of its
// steal requests, wakes up single workers for new threads of every size, for
// unsized ones and for threads made pending again, and runs the updates of its
// tuner.

#include <hpx/config.hpp>
#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/latch.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace policies = hpx::threads::policies;
using counter = policies::scheduler_counter;

constexpr std::size_t num_tasks = 500;
constexpr std::chrono::seconds timeout(10);
constexpr std::chrono::milliseconds period(5);

std::atomic<std::size_t> updates{0};
std::atomic<bool> checked{false};

// the given counter of all workers and of the threads from outside the pool
std::uint64_t total(
    policies::scheduler_tuning_counters const& counters, counter const c)
{
    std::uint64_t sum =
        counters.get(policies::scheduler_tuning_counters::external, c);
    for (std::size_t w = 0; w != counters.num_workers(); ++w)
    {
        sum += counters.get(w, c);
    }
    return sum;
}

// what has to hold once the workers have exited
void check_requests(policies::scheduler_tuning_counters const& counters)
{
    for (std::size_t w = 0; w != counters.num_workers(); ++w)
    {
        std::uint64_t const sent = counters.get(w, counter::steal_request_sent);
        std::uint64_t const ended =
            std::uint64_t(counters.get(w, counter::steal_answers_received)) +
            counters.get(w, counter::steal_request_failed) +
            counters.get(w, counter::steal_request_withdrawn);

        // a worker has at most one request under way
        HPX_TEST_LTE(ended, sent);
        HPX_TEST_LTE(sent, ended + 1);
    }

    // tasks were stolen if there was another worker to steal them
    std::uint64_t const received =
        total(counters, counter::steal_tasks_received);
    if (counters.num_workers() > 1)
    {
        HPX_TEST_LT(std::uint64_t(0), received);
    }
    HPX_TEST_EQ(total(counters, counter::steal_tasks_sent), received);
    HPX_TEST_EQ(total(counters, counter::steal_request_answered),
        total(counters, counter::steal_answers_received));

    // each request sent or passed on woke up at most one sleeping worker
    HPX_TEST_LTE(total(counters, counter::steal_request_woke_sleeper),
        total(counters, counter::steal_request_sent) +
            total(counters, counter::steal_request_forwarded));
    HPX_TEST_LTE(total(counters, counter::steal_answers_received), received);

    // each task received is a thread stolen of some size
    HPX_TEST_EQ(total(counters, counter::stolen_unknown) +
            total(counters, counter::stolen_nano) +
            total(counters, counter::stolen_small) +
            total(counters, counter::stolen_medium) +
            total(counters, counter::stolen_large),
        received);

    checked = true;
}

// a tuner part that decides no setting and checks the counters at the end
struct checking_tuner final : policies::scheduler_tuner_part
{
    // the workers have exited, the counters are still there
    ~checking_tuner() override
    {
        if (counters_ != nullptr)
            check_requests(*counters_);
    }

    [[nodiscard]] std::string_view name() const noexcept override
    {
        return "checking";
    }

    [[nodiscard]] std::span<std::string_view const> settings()
        const noexcept override
    {
        return {};
    }

    // the update period of the test (the part's period hides its name)
    [[nodiscard]] std::chrono::milliseconds period() const override
    {
        return ::period;
    }

    void update(policies::scheduler_tuning_counters const& counters,
        policies::scheduler_tuning_parameters&) override
    {
        counters_ = &counters;
        ++updates;
    }

    policies::scheduler_tuning_counters const* counters_ = nullptr;
};

template <typename F>
void post_to(std::size_t const worker, F&& f)
{
    hpx::execution::parallel_executor exec(
        hpx::threads::thread_schedule_hint(static_cast<std::int16_t>(worker)));
    hpx::post(exec, std::forward<F>(f));
}

void busy(std::chrono::microseconds const time)
{
    auto const end = std::chrono::steady_clock::now() + time;
    while (std::chrono::steady_clock::now() < end)
    {
    }
}

// try a few times until the given condition holds
template <typename Round, typename Done>
void repeat_until(Round&& round, Done&& done)
{
    auto const deadline = std::chrono::steady_clock::now() + timeout;
    do
    {
        round();
    } while (!done() && std::chrono::steady_clock::now() < deadline);
    HPX_TEST(done());
}

void test_update()
{
    repeat_until([] { hpx::this_thread::sleep_for(period); },
        [] { return updates.load() >= 3; });
}

// threads queued for one worker are sent to the others
void test_steal(policies::scheduler_tuning_counters const& counters)
{
    std::uint64_t const run_small = total(counters, counter::run_small);
    std::uint64_t const run_unknown = total(counters, counter::run_unknown);
    std::uint64_t const created_small = total(counters, counter::created_small);
    std::uint64_t const created_unknown =
        total(counters, counter::created_unknown);

    repeat_until(
        [] {
            hpx::latch done(static_cast<std::ptrdiff_t>(2 * num_tasks + 1));
            std::size_t const self = hpx::get_worker_thread_num();
            auto const task = [&done] {
                busy(std::chrono::microseconds(20));
                done.count_down(1);
            };
            for (std::size_t i = 0; i != num_tasks; ++i)
            {
                post_to(self, hpx::threads::small_task(task));
                post_to(self, task);
            }
            done.arrive_and_wait();
        },
        [&] { return total(counters, counter::steal_tasks_received) != 0; });

    HPX_TEST_LTE(
        created_small + num_tasks, total(counters, counter::created_small));
    HPX_TEST_LTE(
        created_unknown + num_tasks, total(counters, counter::created_unknown));
    HPX_TEST_LTE(run_small + num_tasks, total(counters, counter::run_small));
    HPX_TEST_LTE(
        run_unknown + num_tasks, total(counters, counter::run_unknown));
}

// A steal request sent or passed on to a sleeping worker while the pool has
// work wakes that worker up, which the sender counts. The calling worker
// queues tasks for itself and stays busy, the woken up workers ask the others
// for work: with three workers or more, some of them ask a sleeping one.
void test_steal_request_wakes_sleeper(
    [[maybe_unused]] policies::scheduler_tuning_counters const& counters)
{
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
    HPX_TEST_EQ(std::string(policies::get_scheduler_counter_name(
                    counter::steal_request_woke_sleeper)),
        std::string("steal_request_woke_sleeper"));

    if (hpx::get_os_thread_count() < 3)
    {
        return;
    }

    repeat_until(
        [] {
            // let the idle workers go to sleep
            hpx::this_thread::sleep_for(std::chrono::milliseconds(20));

            hpx::latch done(static_cast<std::ptrdiff_t>(num_tasks + 1));
            std::size_t const self = hpx::get_worker_thread_num();
            for (std::size_t i = 0; i != num_tasks; ++i)
            {
                post_to(self, hpx::threads::small_task([&done] {
                    busy(std::chrono::microseconds(20));
                    done.count_down(1);
                }));
            }
            // keep the tasks queued for a while
            busy(std::chrono::milliseconds(1));
            done.arrive_and_wait();
        },
        [&] {
            return total(counters, counter::steal_request_woke_sleeper) != 0;
        });
#endif
}

void test_wake(
    [[maybe_unused]] policies::scheduler_tuning_counters const& counters)
{
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
    std::size_t const workers = hpx::get_os_thread_count();

    auto const posts = [&](std::size_t const offset, auto&& make) {
        // let the idle workers go to sleep
        hpx::this_thread::sleep_for(std::chrono::milliseconds(20));

        hpx::latch done(static_cast<std::ptrdiff_t>(workers + 1));
        std::size_t const self = hpx::get_worker_thread_num();
        for (std::size_t i = 0; i != workers; ++i)
        {
            std::size_t const target =
                offset == 0 ? self : (self + 1 + i % (workers - 1)) % workers;
            post_to(target, make([&done] { done.count_down(1); }));
        }
        done.arrive_and_wait();
    };
    auto const make_nano = [](auto&& f) { return hpx::threads::nano_task(f); };
    auto const make_small = [](auto&& f) {
        return hpx::threads::small_task(f);
    };
    auto const make_medium = [](auto&& f) {
        return hpx::threads::medium_task(f);
    };
    auto const make_unsized = [](auto&& f) { return f; };

    // queued for another worker: that one is woken up if it sleeps
    std::uint64_t const target =
        total(counters, counter::wake_target_if_sleeping);
    std::uint64_t const woken = total(counters, counter::woke_sleeper);
    repeat_until([&] { posts(1, make_nano); },
        [&] { return total(counters, counter::woke_sleeper) > woken; });
    HPX_TEST_LTE(
        target + workers, total(counters, counter::wake_target_if_sleeping));

    // queued for the calling worker: one is woken up, also if others spin
    std::uint64_t const one = total(counters, counter::wake_one);
    posts(0, make_small);
    HPX_TEST_LTE(one + workers, total(counters, counter::wake_one));
    HPX_TEST_EQ(total(counters, counter::wake_none), std::uint64_t(0));

    // unsized threads go through the same rules
    // (hpx.scheduler_policy.wake_one_unsized)
    std::uint64_t const unsized = total(counters, counter::wake_one);
    posts(0, make_unsized);
    HPX_TEST_LTE(unsized + workers, total(counters, counter::wake_one));

    // and so do medium ones (hpx.scheduler_policy.wake_one_max_size): queued
    // for another worker, they wake up that one if it sleeps, else one other
    // sleeping worker (hpx.scheduler_policy.wake_target_only_max_size),
    // counted as the decision for the target
    std::uint64_t const medium =
        total(counters, counter::wake_target_if_sleeping);
    posts(1, make_medium);
    HPX_TEST_LTE(
        medium + workers, total(counters, counter::wake_target_if_sleeping));
    HPX_TEST_EQ(total(counters, counter::wake_none), std::uint64_t(0));

    // threads made pending again go through the rules by their size: the
    // thread that makes them pending decides whom to wake up
    auto const decisions = [&] {
        return total(counters, counter::wake_none) +
            total(counters, counter::wake_target_if_sleeping) +
            total(counters, counter::wake_one) +
            total(counters, counter::wake_all);
    };
    hpx::promise<void> ready;
    hpx::shared_future<void> f = ready.get_future().share();
    std::atomic<std::size_t> waiting{0};
    hpx::latch done(static_cast<std::ptrdiff_t>(workers + 1));
    for (std::size_t i = 0; i != workers; ++i)
    {
        hpx::post(hpx::threads::small_task([&, f] {
            ++waiting;
            f.get();
            done.count_down(1);
        }));
    }
    repeat_until([] { hpx::this_thread::sleep_for(period); },
        [&] { return waiting.load() == workers; });
    hpx::this_thread::sleep_for(std::chrono::milliseconds(20));

    std::uint64_t const before = decisions();
    ready.set_value();
    HPX_TEST_LT(before, decisions());
    done.arrive_and_wait();
#endif
}

int hpx_main()
{
    auto const* scheduler =
        hpx::threads::get_self_id_data()->get_scheduler_base();
    auto const* counters = scheduler->get_tuning_counters();
    auto const* parameters = scheduler->find_tuning_parameters();
    HPX_TEST(counters != nullptr);
    HPX_TEST(parameters != nullptr);

    if (counters != nullptr && parameters != nullptr)
    {
        HPX_TEST_NEQ(parameters->find("hpx.scheduler_policy.wake_target_only"),
            policies::scheduler_tuning_parameters::npos);
        test_update();

        // stealing and waking up take a second worker (the test asks for
        // four, --hpx:threads may give fewer)
        if (hpx::get_os_thread_count() > 1)
        {
            test_steal(*counters);
            test_wake(*counters);
            test_steal_request_wakes_sleeper(*counters);
        }
    }
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    policies::register_scheduler_tuner_part(
        "checking", [](policies::scheduler_tuner_context const& context) {
            HPX_TEST_EQ(context.pool_name, std::string("default"));
            HPX_TEST_EQ(context.get_entry("checking.my_setting", "0"),
                std::string("1"));
            return std::make_unique<checking_tuner>();
        });

    hpx::local::init_params init_args;
    // test_wake needs a worker that sleeps: with the sentinel (rule 9 of
    // scheduling_policy), an idle worker spins instead if no other one does,
    // which with two workers is often the one the test wakes up
    init_args.cfg = {"hpx.os_threads=4", "hpx.max_idle_loop_count=1000",
        "hpx.scheduler_policy.idle_sentinel=0", "hpx.scheduler_tuner=checking",
        "hpx.scheduler_tuner.checking.my_setting!=1"};
    init_args.rp_callback = [](hpx::resource::partitioner& rp,
                                hpx::program_options::variables_map const&) {
        rp.create_thread_pool("default",
            hpx::resource::scheduling_policy::local_workrequesting_tuned_fifo);
    };
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
    HPX_TEST(checked.load());

    return hpx::util::report_errors();
}
