//  Copyright (c) 2026 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/io_service.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>

#include <asio/io_context.hpp>
#include <asio/post.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <exception>
#include <memory>
#include <ratio>
#include <semaphore>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace hpx::util::detail {
    struct io_service_pool_test_access
    {
        static bool is_waiting(hpx::util::io_service_pool const& pool)
        {
            return pool.pool_->is_waiting();
        }

        static bool is_waiting_for_active_workers(
            hpx::util::io_service_pool const& pool)
        {
            return pool.pool_->is_waiting_for_active_workers();
        }
    };
}    // namespace hpx::util::detail

namespace ex = hpx::execution::experimental;

namespace {
    struct completion_state
    {
        bool value = false;
        bool error = false;
        bool stopped = false;
    };

    struct timer_receiver
    {
        using receiver_concept = ex::receiver_t;

        completion_state& state;
        ex::inplace_stop_token token;

        void set_value() && noexcept
        {
            state.value = true;
        }

        void set_error(std::exception_ptr) && noexcept
        {
            state.error = true;
        }

        void set_stopped() && noexcept
        {
            state.stopped = true;
        }

        auto get_env() const noexcept
        {
            return ex::prop{ex::get_stop_token_t{}, token};
        }
    };

    struct plain_timer_receiver
    {
        using receiver_concept = ex::receiver_t;

        completion_state& state;

        void set_value() && noexcept
        {
            state.value = true;
        }

        void set_error(std::exception_ptr) && noexcept
        {
            state.error = true;
        }

        void set_stopped() && noexcept
        {
            state.stopped = true;
        }
    };

    struct throwing_stop_token
    {
        template <typename Callback>
        struct callback_type
        {
            callback_type(throwing_stop_token, Callback)
            {
                throw std::runtime_error("stop callback construction failed");
            }
        };

        bool stop_requested() const noexcept
        {
            return false;
        }

        bool stop_possible() const noexcept
        {
            return true;
        }

        bool operator==(throwing_stop_token const&) const noexcept = default;
    };

    template <typename StopToken>
    struct custom_stop_timer_receiver
    {
        using receiver_concept = ex::receiver_t;

        completion_state& state;
        StopToken token;

        void set_value() && noexcept
        {
            state.value = true;
        }

        void set_error(std::exception_ptr) && noexcept
        {
            state.error = true;
        }

        void set_stopped() && noexcept
        {
            state.stopped = true;
        }

        auto get_env() const noexcept
        {
            return ex::prop{ex::get_stop_token_t{}, token};
        }
    };

    struct synchronous_stop_token
    {
        template <typename Callback>
        struct callback_type
        {
            callback_type(synchronous_stop_token token, Callback callback)
            {
                token.stop_requested_->store(true);
                callback();
            }
        };

        bool stop_requested() const noexcept
        {
            return stop_requested_->load();
        }

        bool stop_possible() const noexcept
        {
            return true;
        }

        bool operator==(synchronous_stop_token const&) const noexcept = default;

        std::shared_ptr<std::atomic<bool>> stop_requested_;
    };

    enum class completion_kind
    {
        none,
        value,
        error,
        stopped,
        duplicate
    };

    struct concurrent_completion_state
    {
        void complete(completion_kind const kind) noexcept
        {
            completion_kind expected = completion_kind::none;
            if (!result.compare_exchange_strong(expected, kind))
            {
                result.store(completion_kind::duplicate);
                return;
            }
            done.release();
        }

        std::atomic<completion_kind> result{completion_kind::none};
        std::binary_semaphore done{0};
    };

    struct concurrent_timer_receiver
    {
        using receiver_concept = ex::receiver_t;

        concurrent_completion_state& state;
        ex::inplace_stop_token token;

        void set_value() && noexcept
        {
            state.complete(completion_kind::value);
        }

        void set_error(std::exception_ptr) && noexcept
        {
            state.complete(completion_kind::error);
        }

        void set_stopped() && noexcept
        {
            state.complete(completion_kind::stopped);
        }

        auto get_env() const noexcept
        {
            return ex::prop{ex::get_stop_token_t{}, token};
        }
    };

    void test_schedule_timer_after()
    {
        ::asio::io_context context;
        completion_state state;
        ex::inplace_stop_source stop_source;

        auto sender = hpx::io::experimental::schedule_timer_after(
            context, std::chrono::milliseconds(1));

        static_assert(ex::sender_in<decltype(sender)>);
        static_assert(ex::sender_of<decltype(sender), ex::set_value_t()>);

        auto operation = ex::connect(
            std::move(sender), timer_receiver{state, stop_source.get_token()});
        ex::start(operation);

        HPX_TEST(context.run() != 0);
        HPX_TEST(state.value);
        HPX_TEST(!state.error);
        HPX_TEST(!state.stopped);
    }

    void test_schedule_timer_after_max_duration()
    {
        auto test_duration = [](auto duration) {
            ::asio::io_context context;
            completion_state state;
            ex::inplace_stop_source stop_source;

            auto operation = ex::connect(
                hpx::io::experimental::schedule_timer_after(context, duration),
                timer_receiver{state, stop_source.get_token()});
            ex::start(operation);

            context.run_for(std::chrono::milliseconds(10));
            HPX_TEST(!state.value);
            HPX_TEST(!state.error);
            HPX_TEST(!state.stopped);

            stop_source.request_stop();
            context.restart();
            HPX_TEST(context.run() != 0);
            HPX_TEST(!state.value);
            HPX_TEST(!state.error);
            HPX_TEST(state.stopped);
        };

        test_duration((std::chrono::steady_clock::duration::max) ());

        using scaled_duration = std::chrono::duration<long long, std::ratio<2>>;
        test_duration((scaled_duration::max) ());
    }

    void test_stop_callback_failure()
    {
        ::asio::io_context context;
        completion_state state;

        auto operation =
            ex::connect(hpx::io::experimental::schedule_timer_after(
                            context, std::chrono::hours(1)),
                custom_stop_timer_receiver<throwing_stop_token>{
                    state, throwing_stop_token{}});
        ex::start(operation);

        HPX_TEST(!state.value);
        HPX_TEST(state.error);
        HPX_TEST(!state.stopped);
        HPX_TEST(context.run_for(std::chrono::milliseconds(10)) != 0);
        HPX_TEST(context.stopped());
    }

    void test_schedule_timer_at()
    {
        ::asio::io_context context;
        completion_state state;
        ex::inplace_stop_source stop_source;

        auto operation =
            ex::connect(hpx::io::experimental::schedule_timer_at(
                            context, std::chrono::steady_clock::now()),
                timer_receiver{state, stop_source.get_token()});
        ex::start(operation);

        HPX_TEST(context.run() != 0);
        HPX_TEST(state.value);
        HPX_TEST(!state.error);
        HPX_TEST(!state.stopped);
    }

    void test_default_environment()
    {
        ::asio::io_context context;
        completion_state state;

        auto operation =
            ex::connect(hpx::io::experimental::schedule_timer_after(
                            context, std::chrono::milliseconds(1)),
                plain_timer_receiver{state});
        ex::start(operation);

        HPX_TEST(context.run() != 0);
        HPX_TEST(state.value);
        HPX_TEST(!state.error);
        HPX_TEST(!state.stopped);
    }

    void test_composition()
    {
        ::asio::io_context context;
        completion_state state;
        bool continuation_called = false;

        auto sender = hpx::io::experimental::schedule_timer_after(
                          context, std::chrono::milliseconds(1)) |
            ex::then([&continuation_called]() noexcept {
                continuation_called = true;
            });
        auto operation =
            ex::connect(std::move(sender), plain_timer_receiver{state});
        ex::start(operation);

        HPX_TEST(context.run() != 0);
        HPX_TEST(continuation_called);
        HPX_TEST(state.value);
        HPX_TEST(!state.error);
        HPX_TEST(!state.stopped);
    }

    void test_stop_before_start()
    {
        ::asio::io_context context;
        completion_state state;
        ex::inplace_stop_source stop_source;
        stop_source.request_stop();

        auto operation =
            ex::connect(hpx::io::experimental::schedule_timer_after(
                            context, std::chrono::hours(1)),
                timer_receiver{state, stop_source.get_token()});
        ex::start(operation);

        HPX_TEST(!state.value);
        HPX_TEST(!state.error);
        HPX_TEST(state.stopped);
        HPX_TEST_EQ(context.poll(), std::size_t(0));
    }

    void test_stop_during_start()
    {
        ::asio::io_context context;
        completion_state state;
        synchronous_stop_token token{
            std::make_shared<std::atomic<bool>>(false)};

        auto operation =
            ex::connect(hpx::io::experimental::schedule_timer_after(
                            context, std::chrono::hours(1)),
                custom_stop_timer_receiver<synchronous_stop_token>{
                    state, HPX_MOVE(token)});
        ex::start(operation);

        HPX_TEST(context.run() != 0);
        HPX_TEST(!state.value);
        HPX_TEST(!state.error);
        HPX_TEST(state.stopped);
    }

    void test_stop_after_start()
    {
        ::asio::io_context context;
        completion_state state;
        ex::inplace_stop_source stop_source;

        auto operation =
            ex::connect(hpx::io::experimental::schedule_timer_after(
                            context, std::chrono::hours(1)),
                timer_receiver{state, stop_source.get_token()});
        ex::start(operation);
        stop_source.request_stop();

        HPX_TEST(context.run() != 0);
        HPX_TEST(!state.value);
        HPX_TEST(!state.error);
        HPX_TEST(state.stopped);
    }

    void test_concurrent_stop()
    {
        hpx::util::io_service_pool pool(1);
        HPX_TEST(pool.run(false));

        std::vector<std::unique_ptr<concurrent_completion_state>> states;
        states.reserve(100);

        for (int i = 0; i != 100; ++i)
        {
            auto state = std::make_unique<concurrent_completion_state>();
            ex::inplace_stop_source stop_source;

            auto operation =
                ex::connect(hpx::io::experimental::schedule_timer_after(
                                pool.get_io_service(), std::chrono::hours(1)),
                    concurrent_timer_receiver{*state, stop_source.get_token()});
            ex::start(operation);
            stop_source.request_stop();
            state->done.acquire();
            states.push_back(HPX_MOVE(state));
        }

        pool.wait();

        for (auto const& state : states)
        {
            HPX_TEST(state->result.load() == completion_kind::stopped);
        }

        pool.stop();
        pool.join();
    }

    void test_wait_with_caller_owned_worker()
    {
        hpx::util::io_service_pool pool(1);
        std::binary_semaphore handler_started(0);
        std::binary_semaphore finish_handler(0);

        ::asio::post(pool.get_io_service(), [&] {
            handler_started.release();
            finish_handler.acquire();
        });

        std::thread worker([&] { pool.thread_run(0); });
        handler_started.acquire();

        std::atomic<bool> wait_returned{false};
        std::thread waiter([&] {
            pool.wait();
            wait_returned.store(true);
        });

        auto const deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (
            !hpx::util::detail::io_service_pool_test_access::is_waiting(pool) &&
            std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::yield();
        }
        HPX_TEST(
            hpx::util::detail::io_service_pool_test_access::is_waiting(pool));
        HPX_TEST(!wait_returned.load());

        finish_handler.release();
        waiter.join();
        HPX_TEST(wait_returned.load());

        pool.stop();
        worker.join();
    }

    template <typename ShutdownOperation>
    void test_shutdown_waits_for_start_callback(
        ShutdownOperation shutdown_operation)
    {
        hpx::threads::policies::callback_notifier notifier;
        std::atomic<std::size_t> start_callbacks{0};
        std::binary_semaphore callback_started(0);
        std::binary_semaphore finish_callback(0);
        notifier.add_on_start_thread_callback(
            [&](std::size_t, std::size_t, char const*, char const*) {
                if (start_callbacks.fetch_add(1) == 0)
                {
                    callback_started.release();
                    finish_callback.acquire();
                    throw std::runtime_error("startup callback failed");
                }
            });

        hpx::util::io_service_pool pool(1, notifier);
        std::thread worker([&] {
            try
            {
                pool.thread_run(0);
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
            catch (std::runtime_error const&)
            {
            }
        });
        callback_started.acquire();
        pool.stop();

        std::binary_semaphore operation_started(0);
        std::atomic<bool> operation_finished{false};
        std::atomic<bool> restarted{false};
        std::thread shutdown([&] {
            operation_started.release();
            restarted.store(shutdown_operation(pool));
            operation_finished.store(true, std::memory_order_release);
        });
        operation_started.acquire();

        auto const deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!hpx::util::detail::io_service_pool_test_access::
                   is_waiting_for_active_workers(pool) &&
            !operation_finished.load(std::memory_order_acquire) &&
            std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::yield();
        }
        HPX_TEST(hpx::util::detail::io_service_pool_test_access::
                is_waiting_for_active_workers(pool));
        HPX_TEST(!operation_finished.load(std::memory_order_acquire));

        finish_callback.release();
        shutdown.join();
        worker.join();

        if (restarted.load())
        {
            pool.stop();
            pool.join();
        }
    }

    void test_shutdown_waits_for_caller_owned_worker_startup()
    {
        test_shutdown_waits_for_start_callback(
            [](hpx::util::io_service_pool& pool) {
                pool.join();
                return false;
            });
        test_shutdown_waits_for_start_callback(
            [](hpx::util::io_service_pool& pool) {
                pool.clear();
                return false;
            });
        test_shutdown_waits_for_start_callback(
            [](hpx::util::io_service_pool& pool) { return pool.run(false); });
        test_shutdown_waits_for_start_callback(
            [](hpx::util::io_service_pool& pool) {
                return pool.run(std::size_t{1}, false);
            });
    }

    void test_wait_before_run_preserves_work_guard()
    {
        hpx::util::io_service_pool pool(1);
        pool.wait();

        std::binary_semaphore work_completed(0);
        HPX_TEST(pool.run(false));
        ::asio::post(pool.get_io_service(), [&] { work_completed.release(); });
        work_completed.acquire();

        pool.stop();
        pool.join();
    }
}    // namespace

int main()
{
    test_schedule_timer_after();
    test_schedule_timer_after_max_duration();
    test_stop_callback_failure();
    test_schedule_timer_at();
    test_default_environment();
    test_composition();
    test_stop_before_start();
    test_stop_during_start();
    test_stop_after_start();
    test_concurrent_stop();
    test_wait_with_caller_owned_worker();
    test_shutdown_waits_for_caller_owned_worker_startup();
    test_wait_before_run_preserves_work_guard();

    return hpx::util::report_errors();
}
