//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace ex = hpx::execution::experimental;

template <typename T, typename Reference>
struct reference_sender
{
    using sender_concept = ex::sender_t;

    T* value;

    template <typename Env>
    static consteval auto get_completion_signatures() noexcept
    {
        return ex::completion_signatures<ex::set_value_t(Reference)>{};
    }

    ex::empty_env get_env() const noexcept
    {
        return {};
    }

    template <typename Receiver>
    struct operation_state
    {
        using operation_state_concept = ex::operation_state_t;

        std::decay_t<Receiver> receiver;
        T* value;

        void start() & noexcept
        {
            ex::set_value(std::move(receiver), static_cast<Reference>(*value));
        }
    };

    template <typename Receiver>
    auto connect(Receiver&& receiver) const
    {
        return operation_state<Receiver>{
            std::forward<Receiver>(receiver), value};
    }
};

struct throwing_move_value
{
    throwing_move_value() = default;
    throwing_move_value(throwing_move_value const&) = delete;
    throwing_move_value(throwing_move_value&&)
    {
        throw std::runtime_error("bulk value move");
    }
};

int hpx_main()
{
    ex::thread_pool_scheduler scheduler;

    std::atomic<int> value{0};
    hpx::this_thread::experimental::sync_wait(
        ex::bulk(scheduler,
            reference_sender<std::atomic<int>, std::atomic<int>&>{&value}, 4,
            [](int, std::atomic<int>& ref) { ++ref; }) |
        ex::then([&](std::atomic<int>& ref) { HPX_TEST(&ref == &value); }));
    HPX_TEST_EQ(value.load(), 4);

    // A throwing move reports the error without running a callback. Leak
    // detection checks that the work state also releases its worker references.
    throwing_move_value throwing_value;
    int calls = 0;
    HPX_TEST_THROW(
        hpx::this_thread::experimental::sync_wait(ex::bulk(scheduler,
            reference_sender<throwing_move_value, throwing_move_value&&>{
                &throwing_value},
            4, [&](int, throwing_move_value&) { ++calls; })),
        std::runtime_error);
    HPX_TEST_EQ(calls, 0);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
