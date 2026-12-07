//  Copyright (c) 2017-2018 John Biddiscombe
//  Copyright (c) 2020-2024 Hartmut Kaiser
//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/threading_base.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#endif

#include <hpx/config/warnings_prefix.hpp>

// --------------------------------------------------------------------
//
// --------------------------------------------------------------------
namespace hpx::execution::experimental {

    // by convention the title is 7 chars (for alignment)
    HPX_CXX_CORE_EXPORT using print_on = hpx::debug::enable_print<false>;
    inline constexpr print_on lim_debug("LIMEXEC");

    ///////////////////////////////////////////////////////////////////////////
    namespace detail {

        HPX_HAS_MEMBER_XXX_TRAIT_DEF(in_flight_estimate)
    }    // namespace detail

    HPX_CXX_CORE_EXPORT template <typename BaseExecutor>
    struct limiting_executor
    {
        // --------------------------------------------------------------------
        // this is the default wrapper struct that invokes count up / down
        // and uses the limiting executor counter to control throttling
        //
        // Note that we have to add a dummy template parameter B (same as BaseName)
        // to inner struct, to allow template deduction to SFINAE properly
        // and not give us an incomplete type on the 'in flight' specialization
        // --------------------------------------------------------------------
        template <typename F, typename B = BaseExecutor, typename Enable = void>
        struct throttling_wrapper
        {
        private:
            // The tasks in flight a bulk launch counted up for invocations
            // that haven't started yet. Shared by the copies of the wrapper;
            // when the last one is gone (the launch completed, threw, or
            // skipped elements after one of them threw), the invocations
            // that never started can't start anymore, and their count is
            // released.
            struct bulk_reservations
            {
                bulk_reservations(
                    limiting_executor& lim, std::size_t const n) noexcept
                  : limiting_(lim)
                  , unstarted_(n)
                {
                }

                bulk_reservations(bulk_reservations const&) = delete;
                bulk_reservations& operator=(bulk_reservations const&) = delete;

                ~bulk_reservations()
                {
                    // destroying the last shared_ptr orders this after the
                    // decrements in operator() of all copies
                    auto const unstarted =
                        unstarted_.load(std::memory_order_relaxed);

                    // A completed launch has nothing left to release. Its
                    // future holds a copy of the wrapper and may outlive the
                    // limiting_executor, which mustn't be accessed then.
                    if (unstarted != 0)
                    {
                        limiting_.count_down(unstarted);
                    }
                }

                limiting_executor& limiting_;
                std::atomic<std::size_t> unstarted_;
            };

        public:
            // a single task: f is invoked once, which counts down once
            throttling_wrapper(
                limiting_executor& lim, BaseExecutor const& /* base */, F&& f)
              : limiting_(lim)
              , f_(HPX_FORWARD(F, f))
            {
                throttle();
            }

            // a bulk launch: f is invoked up to num_invocations times (once
            // per element), each invocation counts down once, and the
            // invocations that never start are counted down when the last
            // copy of the wrapper is gone
            throttling_wrapper(limiting_executor& lim,
                BaseExecutor const& /* base */, F&& f,
                std::size_t const num_invocations)
              : limiting_(lim)
              , f_(HPX_FORWARD(F, f))
              // allocate before counting up, so that a failure to allocate
              // leaves nothing counted
              , reservations_(num_invocations == 0 ?
                        nullptr :
                        std::make_shared<bulk_reservations>(lim, 0))
            {
                // throttle as for a single task, so that the wait doesn't
                // depend on the tasks that are about to be launched
                throttle();

                // account for the other invocations, or for none at all
                if (num_invocations == 0)
                {
                    limiting_.count_down();
                }
                else
                {
                    limiting_.count_up(num_invocations - 1);
                    reservations_->unstarted_.store(
                        num_invocations, std::memory_order_relaxed);
                }
            }

            // when task completes, on_exit destructor calls count_down
            template <typename... Ts>
            decltype(auto) operator()(Ts&&... ts)
            {
                if (reservations_)
                {
                    // this invocation counts down itself
                    reservations_->unstarted_.fetch_sub(
                        1, std::memory_order_relaxed);
                }

                auto on_exit = hpx::experimental::scope_exit([&] {
                    lim_debug.debug(hpx::debug::str<>("Count Down"));
                    limiting_.count_down();
                });

                return HPX_INVOKE(f_, HPX_FORWARD(Ts, ts)...);
            }

        private:
            // count this task up, and wait while too many are in flight
            void throttle()
            {
                limiting_.count_up();
                if (exceeds_upper())
                {
                    lim_debug.debug(hpx::debug::str<>("Exceeds_upper"));

                    // Don't count this task while waiting: it hasn't been
                    // launched, and with a lower threshold of 0 the count
                    // could otherwise never drop to it.
                    limiting_.count_down();
                    hpx::util::yield_while([&]() { return exceeds_lower(); });
                    limiting_.count_up();

                    lim_debug.debug(hpx::debug::str<>("Below_lower"));
                }
            }

        public:
            // returns true if too many tasks would be in flight
            // NB. we use ">" because we count up right before testing
            bool exceeds_upper() const noexcept
            {
                return (limiting_.count_ > limiting_.upper_threshold_);
            }
            // returns true if we have not yet reached the lower threshold
            bool exceeds_lower() const noexcept
            {
                return (limiting_.count_ > limiting_.lower_threshold_);
            }

            limiting_executor& limiting_;
            F f_;
            std::shared_ptr<bulk_reservations> reservations_;
        };

        // this is a specialized wrapper struct that skips count up / down
        // and uses the underlying executor to get a count of tasks
        // 'in flight' for the throttling.
        // The dummy B template param must match BaseExecutor and helps
        // deduction rules complete this type so that the default implementation
        // (above) still works
        template <typename F, typename B>
        struct throttling_wrapper<F, B,
            std::enable_if_t<detail::has_in_flight_estimate_v<B>>>
        {
            throttling_wrapper(limiting_executor const& lim,
                BaseExecutor const& base, F&& f,
                std::size_t const /* num_invocations */ = 1)
              : limiting_(lim)
              , f_(HPX_FORWARD(F, f))
            {
                if (exceeds_upper(base))
                {
                    lim_debug.debug(hpx::debug::str<>("Exceeds_upper"),
                        "in_flight",
                        hpx::debug::dec<4>(base.in_flight_estimate()));
                    hpx::util::yield_while(
                        [&]() { return exceeds_lower(base); });
                    lim_debug.debug(hpx::debug::str<>("Below_lower"),
                        "in_flight",
                        hpx::debug::dec<4>(base.in_flight_estimate()));
                }
            }

            template <typename... Ts>
            decltype(auto) operator()(Ts&&... ts)
            {
                return HPX_INVOKE(f_, HPX_FORWARD(Ts, ts)...);
            }

            // NB. use ">=" because counting is external
            // (after invocation probably)
            bool exceeds_upper(BaseExecutor const& base) const noexcept
            {
                return (
                    base.in_flight_estimate() >= limiting_.upper_threshold_);
            }
            bool exceeds_lower(BaseExecutor const& base) const noexcept
            {
                return (base.in_flight_estimate() > limiting_.lower_threshold_);
            }

            limiting_executor const& limiting_;
            F f_;
        };

    public:
        using execution_category = typename BaseExecutor::execution_category;
        using executor_parameters_type =
            typename BaseExecutor::executor_parameters_type;

        // --------------------------------------------------------------------
        limiting_executor(BaseExecutor& ex, std::size_t lower,
            std::size_t upper, bool block_on_destruction = true)
          : executor_(ex)
          , count_(0)
          , lower_threshold_(lower)
          , upper_threshold_(upper)
          , block_(block_on_destruction)
        {
            if (lower > upper)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "limiting_executor::limiting_executor",
                    "lower threshold ({}) must not exceed upper "
                    "threshold ({})",
                    lower, upper);
            }
        }

        limiting_executor(std::size_t lower, std::size_t upper,
            bool block_on_destruction = true)
          : executor_(BaseExecutor{})
          , count_(0)
          , lower_threshold_(lower)
          , upper_threshold_(upper)
          , block_(block_on_destruction)
        {
            if (lower > upper)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "limiting_executor::limiting_executor",
                    "lower threshold ({}) must not exceed upper "
                    "threshold ({})",
                    lower, upper);
            }
        }

        // --------------------------------------------------------------------
        ~limiting_executor()
        {
            if (block_)
            {
                set_and_wait(0, 0);
            }
        }

        // --------------------------------------------------------------------
        constexpr limiting_executor const& context() const noexcept
        {
            return *this;
        }

    public:
        // --------------------------------------------------------------------
        // OneWayExecutor interface
        template <typename F, typename... Ts>
        decltype(auto) sync_execute(F&& f, Ts&&... ts) const
        {
            return hpx::parallel::execution::sync_execute(executor_,
                throttling_wrapper<F>(*this, executor_, HPX_FORWARD(F, f)),
                HPX_FORWARD(Ts, ts)...);
        }

        // --------------------------------------------------------------------
        // TwoWayExecutor interface
        template <typename F, typename... Ts>
        decltype(auto) async_execute(F&& f, Ts&&... ts)
        {
            return hpx::parallel::execution::async_execute(executor_,
                throttling_wrapper<F>(*this, executor_, HPX_FORWARD(F, f)),
                HPX_FORWARD(Ts, ts)...);
        }

        template <typename F, typename Future, typename... Ts>
        decltype(auto) then_execute(F&& f, Future&& predecessor, Ts&&... ts)
        {
            return hpx::parallel::execution::then_execute(executor_,
                throttling_wrapper<F>(*this, executor_, HPX_FORWARD(F, f)),
                HPX_FORWARD(Future, predecessor), HPX_FORWARD(Ts, ts)...);
        }

        // --------------------------------------------------------------------
        // post : for general apply()
        // NonBlockingOneWayExecutor (adapted) interface
        // --------------------------------------------------------------------
        template <typename F, typename... Ts>
        void post(F&& f, Ts&&... ts)
        {
            hpx::parallel::execution::post(executor_,
                throttling_wrapper<F>(*this, executor_, HPX_FORWARD(F, f)),
                HPX_FORWARD(Ts, ts)...);
        }

        // --------------------------------------------------------------------
        // BulkTwoWayExecutor interface
        template <typename F, typename S, typename... Ts>
            requires(!std::is_integral_v<S>)
        decltype(auto) bulk_async_execute(F&& f, S const& shape, Ts&&... ts)
        {
            return hpx::parallel::execution::bulk_async_execute(executor_,
                throttling_wrapper<F>(*this, executor_, HPX_FORWARD(F, f),
                    hpx::util::size(shape)),
                shape, HPX_FORWARD(Ts, ts)...);
        }

        // --------------------------------------------------------------------
        template <typename F, typename S, typename Future, typename... Ts>
            requires(!std::is_integral_v<S>)
        decltype(auto) bulk_then_execute(
            F&& f, S const& shape, Future&& predecessor, Ts&&... ts)
        {
            return hpx::parallel::execution::bulk_then_execute(executor_,
                throttling_wrapper<F>(*this, executor_, HPX_FORWARD(F, f),
                    hpx::util::size(shape)),
                shape, HPX_FORWARD(Future, predecessor),
                HPX_FORWARD(Ts, ts)...);
        }

    public:
        // --------------------------------------------------------------------
        // wait (suspend) until the number of tasks 'in flight' on this executor
        // drops to the lower threshold
        void wait()
        {
            hpx::util::yield_while(
                [&]() { return (count_ > lower_threshold_); });
        }

        // --------------------------------------------------------------------
        // wait (suspend) until all tasks launched on this executor have completed
        void wait_all()
        {
            hpx::util::yield_while([&]() { return (count_ > 0); });
        }

        void set_threshold(std::size_t lower, std::size_t upper)
        {
            if (lower > upper)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "limiting_executor::set_threshold",
                    "lower threshold ({}) must not exceed upper "
                    "threshold ({})",
                    lower, upper);
            }
            lower_threshold_ = lower;
            upper_threshold_ = upper;
        }

    private:
        void count_up(std::size_t const n = 1) noexcept
        {
            count_ += n;
        }

        void count_down(std::size_t const n = 1) const noexcept
        {
            count_ -= n;
        }

        void set_and_wait(std::size_t lower, std::size_t upper)
        {
            set_threshold(lower, upper);
            wait();
        }

    private:
        // --------------------------------------------------------------------
        BaseExecutor executor_;
        mutable std::atomic<std::size_t> count_;
        mutable std::size_t lower_threshold_;
        mutable std::size_t upper_threshold_;
        bool block_;
    };
}    // namespace hpx::execution::experimental

namespace hpx::execution::experimental {

    // --------------------------------------------------------------------
    // simple forwarding implementations of executor traits
    // --------------------------------------------------------------------
    template <typename BaseExecutor>
    struct is_one_way_executor<
        hpx::execution::experimental::limiting_executor<BaseExecutor>>
      : is_one_way_executor<std::decay_t<BaseExecutor>>
    {
    };

    template <typename BaseExecutor>
    struct is_never_blocking_one_way_executor<
        hpx::execution::experimental::limiting_executor<BaseExecutor>>
      : is_never_blocking_one_way_executor<std::decay_t<BaseExecutor>>
    {
    };

    template <typename BaseExecutor>
    struct is_two_way_executor<
        hpx::execution::experimental::limiting_executor<BaseExecutor>>
      : is_two_way_executor<std::decay_t<BaseExecutor>>
    {
    };

    template <typename BaseExecutor>
    struct is_bulk_one_way_executor<
        hpx::execution::experimental::limiting_executor<BaseExecutor>>
      : is_bulk_one_way_executor<std::decay_t<BaseExecutor>>
    {
    };

    template <typename BaseExecutor>
    struct is_bulk_two_way_executor<
        hpx::execution::experimental::limiting_executor<BaseExecutor>>
      : is_bulk_two_way_executor<std::decay_t<BaseExecutor>>
    {
    };

    template <typename BaseExecutor>
    struct is_scheduler_executor<
        hpx::execution::experimental::limiting_executor<BaseExecutor>>
      : is_scheduler_executor<std::decay_t<BaseExecutor>>
    {
    };
}    // namespace hpx::execution::experimental

#include <hpx/config/warnings_suffix.hpp>
