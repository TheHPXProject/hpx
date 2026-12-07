//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The sender adaptor affine_on of P3552R3: affine_on(sndr, sch) completes
// sndr's value, error, and stopped completions on sch, and leaves out the
// transition where it is known to be unnecessary (sch is inline_scheduler,
// or sndr completes inline).

#include <hpx/init.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/testing.hpp>

#include "algorithm_test_utils.hpp"

#include <condition_variable>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <type_traits>
#include <utility>

namespace ex = hpx::execution::experimental;
namespace tt = hpx::this_thread::experimental;

///////////////////////////////////////////////////////////////////////////////
// A scheduler that runs its work on one dedicated std::thread, so that the
// thread a completion runs on can be checked exactly
class dedicated_thread_context
{
public:
    struct work_item
    {
        void (*execute)(work_item*) noexcept = nullptr;
        work_item* next = nullptr;
    };

    class scheduler;

    dedicated_thread_context()
      : thread_([this] { run(); })
    {
    }

    dedicated_thread_context(dedicated_thread_context const&) = delete;
    dedicated_thread_context& operator=(
        dedicated_thread_context const&) = delete;

    ~dedicated_thread_context()
    {
        {
            std::lock_guard<std::mutex> l(mtx_);
            done_ = true;
        }
        cv_.notify_one();
        thread_.join();
    }

    std::thread::id get_id() const noexcept
    {
        return thread_.get_id();
    }

    scheduler get_scheduler() noexcept;

    void enqueue(work_item* item) noexcept
    {
        {
            std::lock_guard<std::mutex> l(mtx_);
            if (tail_ == nullptr)
            {
                head_ = item;
            }
            else
            {
                tail_->next = item;
            }
            tail_ = item;
        }
        cv_.notify_one();
    }

private:
    void run()
    {
        std::unique_lock<std::mutex> l(mtx_);
        for (;;)
        {
            cv_.wait(l, [&] { return done_ || head_ != nullptr; });
            if (head_ == nullptr)
            {
                return;
            }
            work_item* item = head_;
            head_ = item->next;
            if (head_ == nullptr)
            {
                tail_ = nullptr;
            }
            l.unlock();
            item->execute(item);
            l.lock();
        }
    }

    std::mutex mtx_;
    std::condition_variable cv_;
    work_item* head_ = nullptr;
    work_item* tail_ = nullptr;
    bool done_ = false;
    std::thread thread_;    // last: starts after the other members
};

class dedicated_thread_context::scheduler
{
public:
    explicit scheduler(dedicated_thread_context* ctx) noexcept
      : ctx_(ctx)
    {
    }

    template <typename Receiver>
    struct operation_state : work_item
    {
        dedicated_thread_context* ctx;
        Receiver receiver;

        operation_state(dedicated_thread_context* ctx, Receiver&& r)
          : work_item{&execute_impl}
          , ctx(ctx)
          , receiver(std::move(r))
        {
        }

        static void execute_impl(work_item* item) noexcept
        {
            auto* self = static_cast<operation_state*>(item);
            ex::set_value(std::move(self->receiver));
        }

        void start() & noexcept
        {
            ctx->enqueue(this);
        }
    };

    struct env
    {
        dedicated_thread_context* ctx;

        template <typename CPO>
        scheduler query(ex::get_completion_scheduler_t<CPO>) const noexcept
        {
            return scheduler(ctx);
        }
    };

    struct sender
    {
        using sender_concept = ex::sender_t;

        dedicated_thread_context* ctx;

        template <typename Receiver>
        operation_state<std::decay_t<Receiver>> connect(Receiver&& r) const
        {
            return {ctx, std::forward<Receiver>(r)};
        }

        template <typename Self, typename... Env>
        static consteval auto get_completion_signatures() noexcept
            -> ex::completion_signatures<ex::set_value_t()>
        {
            return {};
        }

        env get_env() const noexcept
        {
            return {ctx};
        }
    };

    sender schedule() const noexcept
    {
        return {ctx_};
    }

    bool operator==(scheduler const&) const noexcept = default;

private:
    dedicated_thread_context* ctx_;
};

dedicated_thread_context::scheduler
dedicated_thread_context::get_scheduler() noexcept
{
    return scheduler(this);
}

///////////////////////////////////////////////////////////////////////////////
struct custom_error
{
    int value;
};

struct move_only
{
    explicit move_only(int v)
      : value(std::make_unique<int>(v))
    {
    }

    std::unique_ptr<int> value;
};

template <typename T, typename Variant>
inline constexpr bool variant_has_v = false;

template <typename T, typename... Ts>
inline constexpr bool variant_has_v<T, hpx::variant<Ts...>> =
    (std::is_same_v<T, Ts> || ...);

// Each completion of a sender started on the thread pool, and adapted with
// affine_on to the dedicated thread, runs on the dedicated thread
void test_completions_run_on_scheduler()
{
    dedicated_thread_context ctx;
    auto const sch = ctx.get_scheduler();
    ex::thread_pool_scheduler const pool{};

    // set_value(int)
    {
        std::thread::id producer, consumer;
        auto s = ex::starts_on(pool, ex::just(42)) | ex::then([&](int v) {
            producer = std::this_thread::get_id();
            return v;
        }) | ex::affine_on(sch) |
            ex::then([&](int v) {
                consumer = std::this_thread::get_id();
                return v + 1;
            });
        auto result = tt::sync_wait(std::move(s));
        HPX_TEST(result.has_value());
        HPX_TEST_EQ(hpx::get<0>(*result), 43);
        HPX_TEST(producer != ctx.get_id());
        HPX_TEST(consumer == ctx.get_id());
    }

    // set_value()
    {
        std::thread::id consumer;
        auto s = ex::affine_on(ex::starts_on(pool, ex::just()), sch) |
            ex::then([&] { consumer = std::this_thread::get_id(); });
        HPX_TEST(tt::sync_wait(std::move(s)).has_value());
        HPX_TEST(consumer == ctx.get_id());
    }

    // set_value(move_only)
    {
        std::thread::id consumer;
        auto s = ex::starts_on(pool, ex::just()) |
            ex::then([] { return move_only(7); }) | ex::affine_on(sch) |
            ex::then([&](move_only m) {
                consumer = std::this_thread::get_id();
                return *m.value;
            });
        auto result = tt::sync_wait(std::move(s));
        HPX_TEST(result.has_value());
        HPX_TEST_EQ(hpx::get<0>(*result), 7);
        HPX_TEST(consumer == ctx.get_id());
    }

    // set_error(custom_error): the error isn't sliced or converted
    {
        std::thread::id consumer;
        auto s =
            ex::affine_on(
                ex::starts_on(pool, ex::just_error(custom_error{13})), sch) |
            ex::upon_error([&](auto&& e) {
                consumer = std::this_thread::get_id();
                if constexpr (std::is_same_v<std::decay_t<decltype(e)>,
                                  custom_error>)
                {
                    return e.value;
                }
                else
                {
                    return -1;
                }
            });
        auto result = tt::sync_wait(std::move(s));
        HPX_TEST(result.has_value());
        HPX_TEST_EQ(hpx::get<0>(*result), 13);
        HPX_TEST(consumer == ctx.get_id());
    }

    // set_stopped()
    {
        std::thread::id consumer;
        auto s = ex::affine_on(ex::starts_on(pool, ex::just_stopped()), sch) |
            ex::upon_stopped([&] {
                consumer = std::this_thread::get_id();
                return 9;
            });
        auto result = tt::sync_wait(std::move(s));
        HPX_TEST(result.has_value());
        HPX_TEST_EQ(hpx::get<0>(*result), 9);
        HPX_TEST(consumer == ctx.get_id());
    }
}

// The completions of the adapted sender are those of the sender, plus what
// the transition to the scheduler may add; the error type stays as it is
void test_completion_signatures()
{
    dedicated_thread_context ctx;
    auto const sch = ctx.get_scheduler();
    ex::thread_pool_scheduler const pool{};

    auto s = ex::affine_on(
        ex::starts_on(pool, ex::just_error(custom_error{1})), sch);
    using error_types =
        ex::error_types_of_t<decltype(s), ex::empty_env, hpx::variant>;
    static_assert(variant_has_v<custom_error, error_types>);

    auto v = ex::affine_on(
        ex::starts_on(pool, ex::just()) | ex::then([] { return move_only(1); }),
        sch);
    check_value_types<hpx::variant<hpx::tuple<move_only>>>(v);
}

// No transition to inline_scheduler, and none for senders that complete
// inline: affine_on returns the sender itself
void test_elision()
{
    ex::thread_pool_scheduler const pool{};

    {
        auto s = ex::starts_on(pool, ex::just(1));
        auto a = ex::affine_on(s, ex::inline_scheduler{});
        static_assert(std::is_same_v<decltype(a), decltype(s)>);

        std::thread::id producer, consumer;
        auto r =
            tt::sync_wait(ex::then(ex::starts_on(pool, ex::just()),
                              [&] { producer = std::this_thread::get_id(); }) |
                ex::affine_on(ex::inline_scheduler{}) |
                ex::then([&] { consumer = std::this_thread::get_id(); }));
        HPX_TEST(r.has_value());
        HPX_TEST(producer == consumer);
    }

    {
        auto s = ex::just(1, 2);
        static_assert(
            std::is_same_v<decltype(ex::affine_on(s, pool)), decltype(s)>);
        auto e = ex::just_error(custom_error{3});
        static_assert(
            std::is_same_v<decltype(ex::affine_on(e, pool)), decltype(e)>);
        auto st = ex::just_stopped();
        static_assert(
            std::is_same_v<decltype(ex::affine_on(st, pool)), decltype(st)>);
        auto re = ex::read_env(ex::get_scheduler);
        static_assert(
            std::is_same_v<decltype(ex::affine_on(re, pool)), decltype(re)>);
        auto sched = ex::schedule(ex::inline_scheduler{});
        static_assert(std::is_same_v<decltype(ex::affine_on(sched, pool)),
            decltype(sched)>);

        // the elided sender still works, and is a copy (s is unchanged)
        auto r = tt::sync_wait(ex::affine_on(s, pool));
        HPX_TEST(r.has_value());
        HPX_TEST_EQ(hpx::get<0>(*r), 1);
        HPX_TEST_EQ(hpx::get<1>(*r), 2);
        auto r2 = tt::sync_wait(std::move(s));
        HPX_TEST(r2.has_value());
    }

    // a sender that doesn't complete inline is adapted
    {
        auto s = ex::just(1) | ex::then([](int v) { return v; });
        static_assert(
            !std::is_same_v<decltype(ex::affine_on(s, pool)), decltype(s)>);
    }
}

// The adapted sender reports the scheduler as its completion scheduler. The
// query is answered for the environment of a receiver (here the empty one),
// as the completion scheduler may depend on it.
void test_completion_scheduler()
{
    dedicated_thread_context ctx;
    auto const sch = ctx.get_scheduler();
    ex::thread_pool_scheduler const pool{};
    ex::empty_env const env{};

    auto s = ex::affine_on(ex::starts_on(pool, ex::just(1)), sch);
    auto const completes_on =
        ex::get_completion_scheduler<ex::set_value_t>(ex::get_env(s), env);
    static_assert(std::is_same_v<std::decay_t<decltype(completes_on)>,
        dedicated_thread_context::scheduler>);
    HPX_TEST(completes_on == sch);

    auto p =
        ex::affine_on(ex::just(1) | ex::then([](int v) { return v; }), pool);
    HPX_TEST(ex::get_completion_scheduler<ex::set_value_t>(
                 ex::get_env(p), env) == pool);
}

// HPX's schedulers as the target of affine_on
void test_hpx_schedulers()
{
    ex::thread_pool_scheduler const pool{};

    {
        auto r = tt::sync_wait(ex::just(20) |
            ex::then([](int v) { return v + 1; }) | ex::affine_on(pool));
        HPX_TEST(r.has_value());
        HPX_TEST_EQ(hpx::get<0>(*r), 21);
    }

    {
        ex::task_scheduler const sch(pool);
        auto r = tt::sync_wait(ex::just(1) |
            ex::then([](int v) { return v + 1; }) | ex::affine_on(sch));
        HPX_TEST(r.has_value());
        HPX_TEST_EQ(hpx::get<0>(*r), 2);
    }

    {
        auto r = tt::sync_wait(ex::just(3) | ex::then([](int v) {
            return v * 2;
        }) | ex::affine_on(ex::get_parallel_scheduler()));
        HPX_TEST(r.has_value());
        HPX_TEST_EQ(hpx::get<0>(*r), 6);
    }
}

int hpx_main()
{
    test_completions_run_on_scheduler();
    test_completion_signatures();
    test_elision();
    test_completion_scheduler();
    test_hpx_schedulers();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
