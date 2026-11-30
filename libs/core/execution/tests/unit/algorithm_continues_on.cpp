//  Copyright (c) 2021 ETH Zurich
//  Copyright (c) 2022 Hartmut Kaiser
//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/init.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/testing.hpp>

#include "algorithm_test_utils.hpp"

#include <atomic>
#include <exception>
#include <stdexcept>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>

#if defined(HPX_CLANG_VERSION)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif

namespace ex = hpx::execution::experimental;

// Move-only, non-exception error type.
struct custom_error
{
    int code;

    explicit custom_error(int c) noexcept
      : code(c)
    {
    }

    custom_error(custom_error&&) = default;
    custom_error& operator=(custom_error&&) = default;
    custom_error(custom_error const&) = delete;
    custom_error& operator=(custom_error const&) = delete;
};

// continues_on(sender, thread_pool_scheduler) is transformed into
// thread_pool_continues_on_sender, whose receiver must forward every error
// type of the predecessor unchanged, not only std::exception_ptr.
template <typename MakeError, typename VerifyError>
void test_thread_pool_continues_on_error(
    MakeError make_error, VerifyError verify_error)
{
    using error_type = decltype(make_error());

    ex::thread_pool_scheduler sched{};

    // The error reaches a plain receiver with its original type.
    {
        std::atomic<bool> set_error_called{false};
        auto f = [&](auto&& e) {
            if constexpr (std::is_same_v<std::decay_t<decltype(e)>, error_type>)
            {
                verify_error(e);
            }
            else
            {
                HPX_TEST_MSG(false, "error was not forwarded unchanged");
            }
        };
        auto s = ex::continues_on(ex::just_error(make_error()), sched);
        auto r = error_callback_receiver<decltype(f)>{f, set_error_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_error_called);
    }

    auto handle_error = [&](auto&& e) -> int {
        if constexpr (std::is_same_v<std::decay_t<decltype(e)>, error_type>)
        {
            verify_error(e);
            return 42;
        }
        else
        {
            HPX_TEST_MSG(false, "error was not forwarded unchanged");
            return -1;
        }
    };

    // The error is handled downstream by upon_error.
    {
        auto s = ex::just_error(make_error()) | ex::continues_on(sched) |
            ex::upon_error(handle_error);
        auto result = ex::sync_wait(std::move(s));
        HPX_TEST(result.has_value());
        HPX_TEST_EQ(hpx::get<0>(*result), 42);
    }

    // The error is produced on a thread of the target pool.
    {
        auto s = ex::schedule(sched) |
            ex::let_value([&]() { return ex::just_error(make_error()); }) |
            ex::continues_on(sched) | ex::upon_error(handle_error);
        auto result = ex::sync_wait(std::move(s));
        HPX_TEST(result.has_value());
        HPX_TEST_EQ(hpx::get<0>(*result), 42);
    }
}

void test_thread_pool_continues_on_errors()
{
    // std::error_code
    test_thread_pool_continues_on_error(
        [] { return std::make_error_code(std::errc::io_error); },
        [](std::error_code const& ec) {
            HPX_TEST(ec == std::make_error_code(std::errc::io_error));
        });

    // int
    test_thread_pool_continues_on_error(
        [] { return 7; }, [](int const& e) { HPX_TEST_EQ(e, 7); });

    // custom, move-only error type
    test_thread_pool_continues_on_error([] { return custom_error{13}; },
        [](custom_error const& e) { HPX_TEST_EQ(e.code, 13); });

    // std::exception_ptr
    test_thread_pool_continues_on_error(
        [] {
            return std::make_exception_ptr(std::runtime_error("test error"));
        },
        [](std::exception_ptr const& ep) {
            bool caught = false;
            try
            {
                std::rethrow_exception(ep);
            }
            catch (std::runtime_error const& e)
            {
                caught = true;
                HPX_TEST_EQ(std::string(e.what()), std::string("test error"));
            }
            HPX_TEST(caught);
        });
}

int hpx_main()
{
    // Success path
    {
        std::atomic<bool> set_value_called{false};
        std::atomic<bool> scheduler_schedule_called{false};
        std::atomic<bool> scheduler_execute_called{false};
        std::atomic<bool> overload_called{false};
        auto s = ex::continues_on(ex::just(),
            example_scheduler{scheduler_schedule_called,
                scheduler_execute_called, overload_called});
        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<>>>(s);
        check_error_types<hpx::variant<>>(s);
        check_sends_stopped<false>(s);

        auto f = [] {};
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
        HPX_TEST(!overload_called);
        HPX_TEST(scheduler_schedule_called);
        HPX_TEST(!scheduler_execute_called);
    }

    {
        std::atomic<bool> set_value_called{false};
        std::atomic<bool> scheduler_schedule_called{false};
        std::atomic<bool> scheduler_execute_called{false};
        std::atomic<bool> overload_called{false};
        auto s = ex::continues_on(ex::just(3),
            example_scheduler{scheduler_schedule_called,
                scheduler_execute_called, overload_called});
        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<int>>>(s);
        check_error_types<hpx::variant<>>(s);
        check_sends_stopped<false>(s);

        auto f = [](int x) { HPX_TEST_EQ(x, 3); };
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
        HPX_TEST(!overload_called);
        HPX_TEST(scheduler_schedule_called);
        HPX_TEST(!scheduler_execute_called);
    }

    {
        std::atomic<bool> set_value_called{false};
        std::atomic<bool> scheduler_schedule_called{false};
        std::atomic<bool> scheduler_execute_called{false};
        std::atomic<bool> overload_called{false};
        auto s = ex::continues_on(
            ex::just(custom_type_non_default_constructible{42}),
            example_scheduler{scheduler_schedule_called,
                scheduler_execute_called, overload_called});
        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<
            hpx::variant<hpx::tuple<custom_type_non_default_constructible>>>(s);
        check_error_types<hpx::variant<>>(s);
        check_sends_stopped<false>(s);

        auto f = [](auto x) { HPX_TEST_EQ(x.x, 42); };
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
        HPX_TEST(!overload_called);
        HPX_TEST(scheduler_schedule_called);
        HPX_TEST(!scheduler_execute_called);
    }

    {
        std::atomic<bool> set_value_called{false};
        std::atomic<bool> scheduler_schedule_called{false};
        std::atomic<bool> scheduler_execute_called{false};
        std::atomic<bool> overload_called{false};
        auto s = ex::continues_on(
            ex::just(custom_type_non_default_constructible_non_copyable{42}),
            example_scheduler{scheduler_schedule_called,
                scheduler_execute_called, overload_called});
        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);
        check_value_types<hpx::variant<
            hpx::tuple<custom_type_non_default_constructible_non_copyable>>>(s);
        check_error_types<hpx::variant<>>(s);
        check_sends_stopped<false>(s);

        auto f = [](auto x) { HPX_TEST_EQ(x.x, 42); };
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
        HPX_TEST(!overload_called);
        HPX_TEST(scheduler_schedule_called);
        HPX_TEST(!scheduler_execute_called);
    }

    {
        std::atomic<bool> set_value_called{false};
        std::atomic<bool> scheduler_execute_called{false};
        std::atomic<bool> scheduler_schedule_called{false};
        std::atomic<bool> overload_called{false};
        auto s = ex::continues_on(ex::just(std::string("hello"), 3),
            example_scheduler{scheduler_schedule_called,
                scheduler_execute_called, overload_called});
        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<std::string, int>>>(s);
        check_error_types<hpx::variant<>>(s);
        check_sends_stopped<false>(s);

        auto f = [](std::string s, int x) {
            HPX_TEST_EQ(s, std::string("hello"));
            HPX_TEST_EQ(x, 3);
        };
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_value_called);
        HPX_TEST(!overload_called);
        HPX_TEST(!scheduler_execute_called);
        HPX_TEST(scheduler_schedule_called);
    }

    // operator| overload
    {
        std::atomic<bool> set_value_called{false};
        std::atomic<bool> scheduler_execute_called{false};
        std::atomic<bool> scheduler_schedule_called{false};
        std::atomic<bool> overload_called{false};
        auto s = ex::just(std::string("hello"), 3) |
            ex::continues_on(example_scheduler{scheduler_schedule_called,
                scheduler_execute_called, overload_called});
        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<std::string, int>>>(s);
        check_error_types<hpx::variant<>>(s);
        check_sends_stopped<false>(s);

        auto f = [](std::string s, int x) {
            HPX_TEST_EQ(s, std::string("hello"));
            HPX_TEST_EQ(x, 3);
        };
        auto r = callback_receiver<decltype(f)>{f, set_value_called};
        auto os = ex::connect(std::move(s), r);
        ex::start(os);
        HPX_TEST(set_value_called);
        HPX_TEST(!overload_called);
        HPX_TEST(scheduler_schedule_called);
        HPX_TEST(!scheduler_execute_called);
    }

    // Failure path
    {
        std::atomic<bool> set_error_called{false};
        std::atomic<bool> overload_called{false};
        std::atomic<bool> scheduler_schedule_called{false};
        std::atomic<bool> scheduler_execute_called{false};
        auto s = ex::continues_on(error_sender{},
            example_scheduler{scheduler_schedule_called,
                scheduler_execute_called, overload_called});
        static_assert(ex::is_sender_v<decltype(s)>);
        static_assert(ex::is_sender_in_v<decltype(s), ex::empty_env>);

        check_value_types<hpx::variant<hpx::tuple<>>>(s);
        check_error_types<hpx::variant<std::exception_ptr>>(s);
        check_sends_stopped<false>(s);

        auto r = error_callback_receiver<check_exception_ptr>{
            check_exception_ptr{}, set_error_called};
        auto os = ex::connect(std::move(s), std::move(r));
        ex::start(os);
        HPX_TEST(set_error_called);
        HPX_TEST(!overload_called);
        // schedule is called anyways
        HPX_TEST(scheduler_schedule_called);
        HPX_TEST(!scheduler_execute_called);
    }

    test_thread_pool_continues_on_errors();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}

#if defined(HPX_CLANG_VERSION)
#pragma clang diagnostic pop
#endif
