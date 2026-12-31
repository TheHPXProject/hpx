//  Copyright (c) 2021 ETH Zurich
//  Copyright (c) 2022-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

// Clang up to V22 fails compiling this test
#if !defined(HPX_CLANG_VERSION) || ((HPX_CLANG_VERSION / 10000) > 22)

#include <hpx/modules/execution.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/testing.hpp>

#include "algorithm_test_utils.hpp"

#include <atomic>
#include <cstddef>
#include <exception>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(HPX_CLANG_VERSION)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif

namespace ex = hpx::execution::experimental;

template <typename F>
struct lifecycle_receiver
{
    using receiver_concept = ex::receiver_t;

    std::decay_t<F> f;
    std::atomic<bool>& set_value_called;
    hpx::stop_source const& stop_source;

    auto get_env() const noexcept
    {
        return ex::prop(ex::get_stop_token, stop_source.get_token());
    }

    template <typename E>
    void set_error(E&&) && noexcept
    {
        HPX_TEST(false);
    }

    void set_stopped() && noexcept
    {
        HPX_TEST(false);
    }

    template <typename... Ts>
    void set_value(Ts&&... ts) && noexcept
    {
        auto callback = std::move(f);
        auto& called = set_value_called;
        std::invoke(callback, std::forward<Ts>(ts)...);
        called = true;
    }
};

template <typename F>
lifecycle_receiver(F, std::atomic<bool>&, hpx::stop_source const&)
    -> lifecycle_receiver<F>;

void test_when_all_vector_lifecycle()
{
    // 1. Basic lifecycle test: stop token registered, stop requested inside
    // set_value, and stop requested after completion and destruction of
    // operation state.
    {
        hpx::stop_source stop_source;
        std::atomic<bool> set_value_called{false};

        auto s = ex::when_all_vector(
            std::vector{ex::just(1), ex::just(2), ex::just(3)});

        auto f = [&stop_source](std::vector<int> const& v) {
            HPX_TEST_EQ(v.size(), std::size_t(3));
            HPX_TEST_EQ(v[0], 1);
            HPX_TEST_EQ(v[1], 2);
            HPX_TEST_EQ(v[2], 3);
            stop_source.request_stop();
        };

        {
            auto r = lifecycle_receiver{f, set_value_called, stop_source};
            auto os = ex::connect(std::move(s), std::move(r));
            ex::start(os);
            HPX_TEST(set_value_called);
        }
        stop_source.request_stop();
    }

    // 2. Heap-allocated operation state deallocated directly upon completion
    // inside set_value.
    {
        hpx::stop_source stop_source;
        std::atomic<bool> set_value_called{false};

        auto s = ex::when_all_vector(
            std::vector{ex::just(10), ex::just(20), ex::just(30)});

        std::function<void()> destroy_op;
        auto f = [&](std::vector<int> const& v) {
            HPX_TEST_EQ(v.size(), std::size_t(3));
            HPX_TEST_EQ(v[0], 10);
            HPX_TEST_EQ(v[1], 20);
            HPX_TEST_EQ(v[2], 30);
            stop_source.request_stop();
            if (destroy_op)
            {
                destroy_op();
            }
        };

        auto r = lifecycle_receiver{f, set_value_called, stop_source};
        auto* op_ptr = new auto(ex::connect(std::move(s), std::move(r)));
        std::unique_ptr<std::decay_t<decltype(*op_ptr)>> op_holder(op_ptr);

        destroy_op = [&op_holder]() { op_holder.reset(); };

        ex::start(*op_ptr);

        HPX_TEST(set_value_called);
        HPX_TEST(!op_holder);

        stop_source.request_stop();
    }

    // 3. Multiple immediate senders verifying synchronous completion does not
    // race
    {
        hpx::stop_source stop_source;
        std::atomic<bool> set_value_called{false};
        std::vector<decltype(ex::just(0))> senders;
        constexpr int count = 50;
        senders.reserve(count);
        for (int i = 0; i < count; ++i)
        {
            senders.push_back(ex::just(i));
        }

        auto s = ex::when_all_vector(std::move(senders));
        auto f = [&](std::vector<int> const& v) {
            HPX_TEST_EQ(v.size(), static_cast<std::size_t>(count));
            for (int i = 0; i < count; ++i)
            {
                HPX_TEST_EQ(v[i], i);
            }
            stop_source.request_stop();
        };

        {
            auto r = lifecycle_receiver{f, set_value_called, stop_source};
            auto os = ex::connect(std::move(s), std::move(r));
            ex::start(os);
            HPX_TEST(set_value_called);
        }
        stop_source.request_stop();
    }

    // 4. Void immediate senders
    {
        hpx::stop_source stop_source;
        std::atomic<bool> set_value_called{false};
        std::vector<decltype(ex::just())> senders;
        constexpr int count = 20;
        senders.reserve(count);
        for (int i = 0; i < count; ++i)
        {
            senders.push_back(ex::just());
        }

        auto s = ex::when_all_vector(std::move(senders));
        auto f = [&stop_source]() { stop_source.request_stop(); };

        {
            auto r = lifecycle_receiver{f, set_value_called, stop_source};
            auto os = ex::connect(std::move(s), std::move(r));
            ex::start(os);
            HPX_TEST(set_value_called);
        }
        stop_source.request_stop();
    }

    // 5. Zero predecessor senders with stop token
    {
        hpx::stop_source stop_source;
        std::atomic<bool> set_value_called{false};
        auto s = ex::when_all_vector(std::vector<decltype(ex::just(0))>{});
        auto f = [&stop_source](std::vector<int> const& v) {
            HPX_TEST_EQ(v.size(), std::size_t(0));
            stop_source.request_stop();
        };

        {
            auto r = lifecycle_receiver{f, set_value_called, stop_source};
            auto os = ex::connect(std::move(s), std::move(r));
            ex::start(os);
            HPX_TEST(set_value_called);
        }
        stop_source.request_stop();
    }
}

struct move_only_receiver
{
    using receiver_concept = ex::receiver_t;

    std::unique_ptr<int> token = std::make_unique<int>(123);
    std::atomic<bool>& called;

    explicit move_only_receiver(std::atomic<bool>& called) noexcept
      : called(called)
    {
    }

    move_only_receiver(move_only_receiver&&) = default;
    move_only_receiver& operator=(move_only_receiver&&) = default;
    move_only_receiver(move_only_receiver const&) = delete;
    move_only_receiver& operator=(move_only_receiver const&) = delete;

    void set_value(std::vector<int> const& v) && noexcept
    {
        HPX_TEST_EQ(*token, 123);
        HPX_TEST_EQ(v.size(), std::size_t(1));
        HPX_TEST_EQ(v[0], 100);
        called = true;
    }

    template <typename E>
    void set_error(E&&) && noexcept
    {
        HPX_TEST(false);
    }

    void set_stopped() && noexcept
    {
        HPX_TEST(false);
    }

    ex::empty_env get_env() const noexcept
    {
        return {};
    }
};

struct stopped_receiver
{
    using receiver_concept = ex::receiver_t;

    hpx::stop_source const& stop_source;
    std::atomic<bool>& set_stopped_called;

    auto get_env() const noexcept
    {
        return ex::prop(ex::get_stop_token, stop_source.get_token());
    }

    template <typename... Ts>
    void set_value(Ts&&...) && noexcept
    {
        HPX_TEST(false);
    }

    template <typename E>
    void set_error(E&&) && noexcept
    {
        HPX_TEST(false);
    }

    void set_stopped() && noexcept
    {
        set_stopped_called = true;
    }
};

void test_when_all_vector_lvalue_connect()
{
    // Normal receiver connecting an lvalue when_all_vector sender
    {
        std::atomic<bool> set_value_called{false};
        auto s = ex::when_all_vector(std::vector{ex::just(42), ex::just(43)});

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s)&, ex::empty_env>);

        auto f = [](std::vector<int> const& v) {
            HPX_TEST_EQ(v.size(), std::size_t(2));
            HPX_TEST_EQ(v[0], 42);
            HPX_TEST_EQ(v[1], 43);
        };
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(s, std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);

        // Verify the lvalue sender was not consumed and can be connected again
        set_value_called = false;
        auto r2 = callback_receiver<decltype(f)>{f, set_value_called};
        auto os2 = ex::connect(s, std::move(r2));
        ex::start(os2);
        HPX_TEST(set_value_called);
    }

    // Move-only receiver connecting an lvalue when_all_vector sender
    {
        std::atomic<bool> set_value_called{false};
        auto s = ex::when_all_vector(std::vector{ex::just(100)});

        auto os = ex::connect(s, move_only_receiver{set_value_called});
        ex::start(os);
        HPX_TEST(set_value_called);
    }
}

void test_when_all_vector_stopped_propagation()
{
    auto s = ex::when_all_vector(std::vector{ex::just(42)});

    // P2300: when_all must always advertise set_stopped_t()
    static_assert(ex::sends_stopped<decltype(s)>);
    static_assert(ex::sends_stopped<decltype(s), ex::empty_env>);

    // Connecting and starting with an already-stopped stop token triggers
    // set_stopped
    {
        hpx::stop_source stop_source;
        stop_source.request_stop();    // Pre-request stop

        std::atomic<bool> set_stopped_called{false};

        auto os = ex::connect(
            std::move(s), stopped_receiver{stop_source, set_stopped_called});
        ex::start(os);
        HPX_TEST(set_stopped_called);
    }

    // Connecting a named lvalue receiver with a pre-stopped stop token
    {
        hpx::stop_source stop_source;
        stop_source.request_stop();

        std::atomic<bool> set_stopped_called{false};
        auto s2 = ex::when_all_vector(std::vector{ex::just(42)});

        stopped_receiver r{stop_source, set_stopped_called};
        auto os = ex::connect(std::move(s2), r);
        ex::start(os);
        HPX_TEST(set_stopped_called);
    }
}

// Regression tests for:
// 1. Unregistering on_stop_ before invoking receiver completion CPOs
// 2. Delivering set_error (instead of std::terminate) if moving results into
//    the output vector throws inside finish()
// 3. Requesting stop on sibling senders if storing a value in set_value throws
namespace {

    struct tracking_stop_token
    {
        int* active_callbacks = nullptr;
        bool pre_stopped = false;

        template <typename Callback>
        struct callback_type
        {
            int* active_callbacks;

            callback_type(tracking_stop_token token, Callback cb) noexcept
              : active_callbacks(token.active_callbacks)
            {
                ++(*active_callbacks);
                if (token.pre_stopped)
                {
                    cb();
                }
            }

            ~callback_type() noexcept
            {
                --(*active_callbacks);
            }

            callback_type(callback_type const&) = delete;
            callback_type(callback_type&&) = delete;
            callback_type& operator=(callback_type const&) = delete;
            callback_type& operator=(callback_type&&) = delete;
        };

        bool stop_requested() const noexcept
        {
            return pre_stopped;
        }

        bool stop_possible() const noexcept
        {
            return true;
        }

        friend bool operator==(tracking_stop_token const&,
            tracking_stop_token const&) noexcept = default;
    };

    struct stop_tracking_receiver
    {
        using receiver_concept = ex::receiver_t;

        tracking_stop_token token;
        bool& completed;
        bool& stopped;
        int& callbacks_at_completion;

        auto get_env() const noexcept
        {
            return ex::prop(ex::get_stop_token, token);
        }

        template <typename... Ts>
        void set_value(Ts&&...) && noexcept
        {
            callbacks_at_completion = *token.active_callbacks;
            completed = true;
        }

        template <typename E>
        void set_error(E&&) && noexcept
        {
            callbacks_at_completion = *token.active_callbacks;
            HPX_TEST(false);
        }

        void set_stopped() && noexcept
        {
            callbacks_at_completion = *token.active_callbacks;
            stopped = true;
        }
    };

    struct throw_on_move
    {
        int moves_before_throw = 0;

        explicit throw_on_move(int n) noexcept
          : moves_before_throw(n)
        {
        }

        throw_on_move(throw_on_move&& other)
          : moves_before_throw(other.moves_before_throw)
        {
            if (moves_before_throw == 0)
            {
                throw std::runtime_error("error");
            }
            --moves_before_throw;
        }

        throw_on_move(throw_on_move const& other)
          : moves_before_throw(other.moves_before_throw)
        {
            if (moves_before_throw == 0)
            {
                throw std::runtime_error("error");
            }
            --moves_before_throw;
        }

        throw_on_move& operator=(throw_on_move&&) = default;
        throw_on_move& operator=(throw_on_move const&) = default;
    };

    struct throw_move_sender
    {
        using sender_concept = ex::sender_t;
        using completion_signatures =
            ex::completion_signatures<ex::set_value_t(throw_on_move),
                ex::set_error_t(std::exception_ptr), ex::set_stopped_t()>;

        int moves_before_throw = 0;
        bool check_stop = false;
        bool* saw_stop = nullptr;

        template <typename Receiver>
        struct op_state
        {
            using operation_state_concept = ex::operation_state_t;

            std::decay_t<Receiver> receiver;
            int moves_before_throw;
            bool check_stop;
            bool* saw_stop;

            void start() & noexcept
            {
                if (check_stop)
                {
                    auto st = ex::get_stop_token(ex::get_env(receiver));
                    if (saw_stop != nullptr)
                    {
                        *saw_stop = st.stop_requested();
                    }
                    ex::set_stopped(std::move(receiver));
                }
                else
                {
                    ex::set_value(
                        std::move(receiver), throw_on_move{moves_before_throw});
                }
            }
        };

        template <typename Receiver>
        op_state<Receiver> connect(Receiver&& r) &&
        {
            return {std::forward<Receiver>(r), moves_before_throw, check_stop,
                saw_stop};
        }

        template <typename Receiver>
        op_state<Receiver> connect(Receiver&& r) const&
        {
            return {std::forward<Receiver>(r), moves_before_throw, check_stop,
                saw_stop};
        }
    };

    void test_when_all_vector_regressions()
    {
        // 1a. Normal completion: on_stop_ must be unregistered before set_value
        {
            int active_callbacks = 0;
            int callbacks_at_completion = -1;
            bool completed = false;
            bool stopped = false;

            std::vector<decltype(ex::just(1))> senders;
            senders.emplace_back(ex::just(1));
            senders.emplace_back(ex::just(2));

            auto os = ex::connect(ex::when_all_vector(std::move(senders)),
                stop_tracking_receiver{
                    tracking_stop_token{&active_callbacks, false}, completed,
                    stopped, callbacks_at_completion});
            ex::start(os);

            HPX_TEST(completed);
            HPX_TEST(!stopped);
            HPX_TEST_EQ(callbacks_at_completion, 0);
            HPX_TEST_EQ(active_callbacks, 0);
        }

        // 1b. Empty vector: on_stop_ must be unregistered before set_value
        {
            int active_callbacks = 0;
            int callbacks_at_completion = -1;
            bool completed = false;
            bool stopped = false;

            std::vector<decltype(ex::just(1))> senders;
            auto os = ex::connect(ex::when_all_vector(std::move(senders)),
                stop_tracking_receiver{
                    tracking_stop_token{&active_callbacks, false}, completed,
                    stopped, callbacks_at_completion});
            ex::start(os);

            HPX_TEST(completed);
            HPX_TEST(!stopped);
            HPX_TEST_EQ(callbacks_at_completion, 0);
            HPX_TEST_EQ(active_callbacks, 0);
        }

        // 1c. Pre-stopped start(): on_stop_ must be unregistered before
        //     set_stopped
        {
            int active_callbacks = 0;
            int callbacks_at_completion = -1;
            bool completed = false;
            bool stopped = false;

            std::vector<decltype(ex::just(1))> senders;
            senders.emplace_back(ex::just(1));

            auto os = ex::connect(ex::when_all_vector(std::move(senders)),
                stop_tracking_receiver{
                    tracking_stop_token{&active_callbacks, true}, completed,
                    stopped, callbacks_at_completion});
            ex::start(os);

            HPX_TEST(!completed);
            HPX_TEST(stopped);
            HPX_TEST_EQ(callbacks_at_completion, 0);
            HPX_TEST_EQ(active_callbacks, 0);
        }

        // 2. Throwing move inside finish() must deliver set_error instead of
        //    calling std::terminate()
        {
            std::atomic<bool> set_error_called{false};
            std::vector<throw_move_sender> senders;
            // 1 move succeeds (into ts[0]), 2nd move (into values in finish())
            // throws
            senders.push_back(throw_move_sender{1, false, nullptr});

            auto r = error_callback_receiver<check_exception_ptr>{
                check_exception_ptr{}, set_error_called};
            auto os = ex::connect(
                ex::when_all_vector(std::move(senders)), std::move(r));
            ex::start(os);

            HPX_TEST(set_error_called);
        }

        // 3. Throwing while storing a value in set_value() must request stop
        //    on sibling predecessors
        {
            std::atomic<bool> set_error_called{false};
            bool sibling_saw_stop = false;

            std::vector<throw_move_sender> senders;
            // 0 moves allowed -> throws immediately in ts[0].emplace(...)
            senders.push_back(throw_move_sender{0, false, nullptr});
            // Sibling observes stop_requested() when started next
            senders.push_back(throw_move_sender{1, true, &sibling_saw_stop});

            auto r = error_callback_receiver<check_exception_ptr>{
                check_exception_ptr{}, set_error_called};
            auto os = ex::connect(
                ex::when_all_vector(std::move(senders)), std::move(r));
            ex::start(os);

            HPX_TEST(sibling_saw_stop);
            HPX_TEST(set_error_called);
        }
    }
}    // namespace

int main()
{
    // Success path
    {
        std::atomic<bool> set_value_called{false};
        auto s = ex::when_all_vector(std::vector<decltype(ex::just())>{});

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        // In P2300 when_all always advertises set_stopped
        check_sends_stopped<true>(s);

        auto f = [] {};
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
    }

    {
        std::atomic<bool> set_value_called{false};
        auto s = ex::when_all_vector(std::vector<decltype(ex::just(42))>{});

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<std::vector<int>>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto f = [](std::vector<int> v) {
            HPX_TEST_EQ(v.size(), std::size_t(0));
        };
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
    }

    {
        std::atomic<bool> set_value_called{false};
        auto s = ex::when_all_vector(std::vector{ex::just(42)});

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<std::vector<int>>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto f = [](std::vector<int> v) {
            HPX_TEST_EQ(v.size(), std::size_t(1));
            HPX_TEST_EQ(v[0], 42);
        };
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
    }

    {
        std::atomic<bool> set_value_called{false};
        int x = 42;
        auto s =
            ex::when_all_vector(std::vector{const_reference_sender<int>{x}});

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<std::vector<int>>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto f = [](std::vector<int> v) {
            HPX_TEST_EQ(v.size(), std::size_t(1));
            HPX_TEST_EQ(v[0], 42);
        };
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
    }

    {
        std::atomic<bool> set_value_called{false};
        auto s = ex::when_all_vector(
            std::vector{ex::just(42), ex::just(43), ex::just(44)});

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<std::vector<int>>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto f = [](std::vector<int> v) {
            HPX_TEST_EQ(v.size(), std::size_t(3));
            HPX_TEST_EQ(v[0], 42);
            HPX_TEST_EQ(v[1], 43);
            HPX_TEST_EQ(v[2], 44);
        };
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
    }

    {
        std::atomic<bool> set_value_called{false};
        std::vector<ex::unique_any_sender<int>> senders;
        senders.emplace_back(ex::just(42));
        senders.emplace_back(ex::just(43));
        senders.emplace_back(ex::just(44));
        auto s = ex::when_all_vector(std::move(senders));

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<std::vector<int>>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto f = [](std::vector<int> v) {
            HPX_TEST_EQ(v.size(), std::size_t(3));
            HPX_TEST_EQ(v[0], 42);
            HPX_TEST_EQ(v[1], 43);
            HPX_TEST_EQ(v[2], 44);
        };
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
    }

    {
        std::atomic<bool> set_value_called{false};
        std::vector<ex::any_sender<double>> senders;
        senders.emplace_back(ex::just(42.0));
        senders.emplace_back(ex::just(43.0));
        senders.emplace_back(ex::just(44.0));
        auto s = ex::when_all_vector(std::move(senders));

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<std::vector<double>>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto f = [](std::vector<double> v) {
            HPX_TEST_EQ(v.size(), std::size_t(3));
            HPX_TEST_EQ(v[0], 42.0);
            HPX_TEST_EQ(v[1], 43.0);
            HPX_TEST_EQ(v[2], 44.0);
        };
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
    }

    {
        std::atomic<bool> set_value_called{false};
        auto s = ex::when_all_vector(std::vector{ex::just()});

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto f = []() {};
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
    }

    {
        std::atomic<bool> set_value_called{false};
        auto s = ex::when_all_vector(
            std::vector{ex::just(), ex::just(), ex::just()});

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto f = []() {};
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
    }

    {
        std::atomic<bool> set_value_called{false};
        std::vector<ex::unique_any_sender<>> senders;
        senders.emplace_back(ex::just());
        senders.emplace_back(ex::just());
        senders.emplace_back(ex::just());
        auto s = ex::when_all_vector(std::move(senders));

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto f = []() {};
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
    }

    {
        std::atomic<bool> set_value_called{false};
        std::vector<ex::any_sender<>> senders;
        senders.emplace_back(ex::just());
        senders.emplace_back(ex::just());
        senders.emplace_back(ex::just());
        auto s = ex::when_all_vector(std::move(senders));

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto f = []() {};
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
    }

    {
        std::atomic<bool> set_value_called{false};
        std::vector<ex::any_sender<custom_type_non_default_constructible>>
            senders;
        senders.emplace_back(
            ex::just(custom_type_non_default_constructible{42}));
        senders.emplace_back(
            ex::just(custom_type_non_default_constructible{43}));
        senders.emplace_back(
            ex::just(custom_type_non_default_constructible{44}));
        auto s = ex::when_all_vector(std::move(senders));

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<
            hpx::tuple<std::vector<custom_type_non_default_constructible>>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto f = [](std::vector<custom_type_non_default_constructible> v) {
            HPX_TEST_EQ(v.size(), std::size_t(3));
            HPX_TEST_EQ(v[0].x, 42);
            HPX_TEST_EQ(v[1].x, 43);
            HPX_TEST_EQ(v[2].x, 44);
        };
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
    }

    {
        std::atomic<bool> set_value_called{false};
        std::vector<ex::unique_any_sender<
            custom_type_non_default_constructible_non_copyable>>
            senders;
        senders.emplace_back(
            ex::just(custom_type_non_default_constructible_non_copyable{42}));
        senders.emplace_back(
            ex::just(custom_type_non_default_constructible_non_copyable{43}));
        senders.emplace_back(
            ex::just(custom_type_non_default_constructible_non_copyable{44}));
        auto s = ex::when_all_vector(std::move(senders));

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<
            std::vector<custom_type_non_default_constructible_non_copyable>>>>(
            s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto f =
            [](std::vector<custom_type_non_default_constructible_non_copyable>
                    v) {
                HPX_TEST_EQ(v.size(), std::size_t(3));
                HPX_TEST_EQ(v[0].x, 42);
                HPX_TEST_EQ(v[1].x, 43);
                HPX_TEST_EQ(v[2].x, 44);
            };
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
    }

    // Test a combination with when_all
    {
        std::atomic<bool> set_value_called{false};
        std::vector<decltype(ex::just(std::declval<double>()))> senders1;
        senders1.emplace_back(ex::just(13.0));
        senders1.emplace_back(ex::just(14.0));
        senders1.emplace_back(ex::just(15.0));

        std::vector<ex::any_sender<>> senders2;
        senders2.emplace_back(ex::just());
        senders2.emplace_back(ex::just());

        std::vector<ex::unique_any_sender<int>> senders3;
        senders3.emplace_back(ex::just(42));
        senders3.emplace_back(ex::just(43));
        senders3.emplace_back(ex::just(44));
        senders3.emplace_back(ex::just(45));

        auto s = ex::when_all(ex::when_all_vector(std::move(senders1)),
            ex::when_all_vector(std::move(senders2)),
            ex::when_all_vector(std::move(senders3)));

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<
            hpx::variant<hpx::tuple<std::vector<double>, std::vector<int>>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto f = [](std::vector<double> v1, std::vector<int> v3) {
            HPX_TEST_EQ(v1.size(), std::size_t(3));
            HPX_TEST_EQ(v1[0], 13.0);
            HPX_TEST_EQ(v1[1], 14.0);
            HPX_TEST_EQ(v1[2], 15.0);

            HPX_TEST_EQ(v3.size(), std::size_t(4));
            HPX_TEST_EQ(v3[0], 42);
            HPX_TEST_EQ(v3[1], 43);
            HPX_TEST_EQ(v3[2], 44);
            HPX_TEST_EQ(v3[3], 45);
        };
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
    }

    // Failure path
    {
        std::atomic<bool> set_error_called{false};
        auto s = ex::when_all_vector(std::vector{error_sender<double>{}});

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<std::vector<double>>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto r = error_callback_receiver<check_exception_ptr>{
            check_exception_ptr{}, set_error_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_error_called);
    }

    {
        std::atomic<bool> set_error_called{false};
        auto s =
            ex::when_all_vector(std::vector{const_reference_error_sender{}});

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto r = error_callback_receiver<check_exception_ptr>{
            check_exception_ptr{}, set_error_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_error_called);
    }

    {
        std::atomic<bool> set_error_called{false};
        std::vector<ex::unique_any_sender<double>> senders;
        senders.emplace_back(error_sender<double>{});
        senders.emplace_back(ex::just(42.0));
        senders.emplace_back(ex::just(43.0));
        senders.emplace_back(ex::just(44.0));
        auto s = ex::when_all_vector(std::move(senders));

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<std::vector<double>>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto r = error_callback_receiver<check_exception_ptr>{
            check_exception_ptr{}, set_error_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_error_called);
    }

    {
        std::atomic<bool> set_error_called{false};
        std::vector<ex::unique_any_sender<double>> senders;
        senders.emplace_back(error_sender<double>{});
        senders.emplace_back(ex::just(42.0));
        senders.emplace_back(ex::just(43.0));
        senders.emplace_back(ex::just(44.0));
        auto s = ex::when_all_vector(std::move(senders));

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<std::vector<double>>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto r = error_callback_receiver<check_exception_ptr>{
            check_exception_ptr{}, set_error_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_error_called);
    }

    {
        std::atomic<bool> set_error_called{false};
        std::vector<ex::any_sender<double>> senders;
        senders.emplace_back(error_sender<double>{});
        senders.emplace_back(ex::just(42.0));
        senders.emplace_back(ex::just(43.0));
        senders.emplace_back(ex::just(44.0));
        auto s = ex::when_all_vector(std::move(senders));

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<std::vector<double>>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto r = error_callback_receiver<check_exception_ptr>{
            check_exception_ptr{}, set_error_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_error_called);
    }

    {
        std::atomic<bool> set_error_called{false};
        std::vector<ex::any_sender<double>> senders;
        senders.emplace_back(error_sender<double>{});
        senders.emplace_back(ex::just(42.0));
        senders.emplace_back(ex::just(43.0));
        senders.emplace_back(ex::just(44.0));
        auto s = ex::when_all_vector(std::move(senders));

        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<std::vector<double>>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<true>(s);

        auto r = error_callback_receiver<check_exception_ptr>{
            check_exception_ptr{}, set_error_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_error_called);
    }

    test_adl_isolation(
        ex::when_all_vector(std::vector{my_namespace::my_sender{}}));

    test_when_all_vector_lifecycle();
    test_when_all_vector_lvalue_connect();
    test_when_all_vector_stopped_propagation();
    test_when_all_vector_lifecycle();
    test_when_all_vector_lvalue_connect();
    test_when_all_vector_stopped_propagation();
    test_when_all_vector_regressions();

    return hpx::util::report_errors();
}

#if defined(HPX_CLANG_VERSION)
#pragma clang diagnostic pop
#endif
#else
int main()
{
    return 0;
}
#endif
