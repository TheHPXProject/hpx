//  Copyright (c) 2021 ETH Zurich
//  Copyright (c) 2022-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/assert.hpp>
#include <hpx/execution/algorithms/detail/inject_scheduler.hpp>
#include <hpx/execution/algorithms/detail/partial_algorithm.hpp>
#include <hpx/execution/algorithms/detail/single_result.hpp>
#include <hpx/execution/algorithms/run_loop.hpp>
#include <hpx/modules/allocator_support.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/memory.hpp>
#include <hpx/modules/type_support.hpp>

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <memory>
#include <system_error>
#include <type_traits>
#include <utility>
#endif

namespace hpx::execution::experimental {

    // enforce proper formatting
    namespace detail {

        using run_loop_scheduler_type =
            decltype(std::declval<run_loop&>().get_scheduler());

        // Recover the parent `run_loop&` from HPX's concrete run-loop
        // scheduler through its public accessor instead of depending on the
        // scheduled sender's environment layout.
        inline hpx::execution::experimental::run_loop&
        get_run_loop_from_scheduler(run_loop_scheduler_type const&
                sched) noexcept(noexcept(sched.get_run_loop()))
        {
            return sched.get_run_loop();
        }

        template <typename OperationState>
        void start_operation_state(OperationState& op_state) noexcept
        {
            if constexpr (requires { op_state.start(); })
            {
                op_state.start();
            }
            else
            {
#if defined(HPX_CLANG_VERSION)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif
                hpx::execution::experimental::start(op_state);
#if defined(HPX_CLANG_VERSION)
#pragma clang diagnostic pop
#endif
            }
        }

#if defined(HPX_GCC_VERSION) && HPX_GCC_VERSION >= 110000
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
#endif
        HPX_CXX_CORE_EXPORT template <typename Data>
        struct future_receiver_base
        {
            using receiver_concept = hpx::execution::experimental::receiver_t;
            hpx::intrusive_ptr<Data> data;

        protected:
            // Note: MSVC toolset v142 fails compiling 'data->' below, using
            // '(*data).' instead
            template <typename U>
            void set_value_impl(U&& u) && noexcept
            {
                hpx::detail::try_catch_exception_ptr(
                    [&]() { (*data).set_value(HPX_FORWARD(U, u)); },
                    [&](std::exception_ptr ep) {
                        (*data).set_exception(HPX_MOVE(ep));
                    });
                data.reset();
            }

        public:
            template <typename E>
            void set_error(E&& err) && noexcept
            {
                if constexpr (std::is_same_v<std::decay_t<E>,
                                  std::exception_ptr>)
                {
                    data->set_exception(HPX_FORWARD(E, err));
                }
                else if constexpr (std::is_same_v<std::decay_t<E>,
                                       std::error_code>)
                {
                    data->set_exception(std::make_exception_ptr(
                        std::system_error(HPX_FORWARD(E, err))));
                }
                else
                {
                    data->set_exception(
                        std::make_exception_ptr(HPX_FORWARD(E, err)));
                }
                data.reset();
            }

            static void set_stopped() noexcept
            {
                std::terminate();
            }
        };
#if defined(HPX_GCC_VERSION) && HPX_GCC_VERSION >= 110000
#pragma GCC diagnostic pop
#endif

        HPX_CXX_CORE_EXPORT template <typename T>
        struct future_receiver
          : future_receiver_base<hpx::lcos::detail::future_data_base<T>>
        {
            template <typename U>
            void set_value(U&& u) && noexcept
            {
                HPX_MOVE(*this).set_value_impl(HPX_FORWARD(U, u));
            }
        };

        template <>
        struct future_receiver<void>
          : future_receiver_base<hpx::lcos::detail::future_data_base<void>>
        {
            void set_value() && noexcept
            {
                HPX_MOVE(*this).set_value_impl(hpx::util::unused);
            }
        };

        // The receivers below mark the operation as finished before they make
        // the future ready. Making the future ready runs the continuations
        // that are attached to it, and a continuation that runs synchronously
        // may call get() on the future, which runs the loop until the
        // operation is finished. A waiter that sees the operation finished
        // still waits in get() until the future is ready. The receivers don't
        // touch the loop after making the future ready.
        struct run_loop_future_data_base
        {
            bool loop_operation_finished = false;
        };

        HPX_CXX_CORE_EXPORT template <typename T>
        struct run_loop_future_receiver : future_receiver<T>
        {
            using base_type = future_receiver<T>;
            hpx::execution::experimental::run_loop& loop;
            run_loop_future_data_base* data;

            run_loop_future_receiver(run_loop& loop,
                run_loop_future_data_base* data,
                hpx::lcos::detail::future_data_base<T>* base_ptr)
              : base_type{{base_ptr}}
              , loop(loop)
              , data(data)
            {
            }

            template <typename U>
            void set_value(U&& u) && noexcept
            {
                auto data_keepalive = this->base_type::data;
                loop.complete_operation(data->loop_operation_finished);
                HPX_MOVE(*static_cast<base_type*>(this))
                    .set_value(HPX_FORWARD(U, u));
            }

            template <typename E>
            void set_error(E&& e) && noexcept
            {
                auto data_keepalive = this->base_type::data;
                loop.complete_operation(data->loop_operation_finished);
                HPX_MOVE(*static_cast<base_type*>(this))
                    .set_error(HPX_FORWARD(E, e));
            }

            void set_stopped() && noexcept
            {
                auto data_keepalive = this->base_type::data;
                loop.complete_operation(data->loop_operation_finished);
                base_type::set_stopped();
            }
        };

        template <>
        struct run_loop_future_receiver<void> : future_receiver<void>
        {
            using base_type = future_receiver<void>;
            hpx::execution::experimental::run_loop& loop;
            run_loop_future_data_base* data;

            run_loop_future_receiver(run_loop& loop,
                run_loop_future_data_base* data,
                hpx::lcos::detail::future_data_base<void>* base_ptr)
              : base_type{{base_ptr}}
              , loop(loop)
              , data(data)
            {
            }

            void set_value() && noexcept
            {
                auto data_keepalive = this->base_type::data;
                loop.complete_operation(data->loop_operation_finished);
                HPX_MOVE(*static_cast<base_type*>(this)).set_value();
            }

            template <typename E>
            void set_error(E&& e) && noexcept
            {
                auto data_keepalive = this->base_type::data;
                loop.complete_operation(data->loop_operation_finished);
                HPX_MOVE(*static_cast<base_type*>(this))
                    .set_error(HPX_FORWARD(E, e));
            }

            void set_stopped() && noexcept
            {
                auto data_keepalive = this->base_type::data;
                loop.complete_operation(data->loop_operation_finished);
                base_type::set_stopped();
            }
        };

#if defined(HPX_GCC_VERSION) && HPX_GCC_VERSION >= 110000
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
#pragma GCC diagnostic ignored "-Wstringop-overflow"
#endif
        HPX_CXX_CORE_EXPORT template <typename T, typename Allocator,
            typename OperationState, typename Derived = void>
        struct future_data
          : hpx::lcos::detail::future_data_allocator<T, Allocator,
                std::conditional_t<std::is_void_v<Derived>,
                    future_data<T, Allocator, OperationState, Derived>,
                    Derived>>
        {
            future_data& operator=(future_data const&) = delete;
            future_data& operator=(future_data&&) = delete;

            using derived_type = std::conditional_t<std::is_void_v<Derived>,
                future_data, Derived>;
            using base_type = hpx::lcos::detail::future_data_allocator<T,
                Allocator, derived_type>;
            using operation_state_type = std::decay_t<OperationState>;
            using init_no_addref = base_type::init_no_addref;
            using other_allocator = std::allocator_traits<
                Allocator>::template rebind_alloc<future_data>;

            operation_state_type op_state;

            // NOLINTBEGIN(bugprone-crtp-constructor-accessibility)
            future_data(future_data const&) = delete;
            future_data(future_data&&) = delete;

            template <typename Sender>
            future_data(init_no_addref no_addref, other_allocator const& alloc,
                Sender&& sender)
              : base_type(no_addref, alloc)
              , op_state(hpx::execution::experimental::connect(
                    HPX_FORWARD(Sender, sender),
                    detail::future_receiver<T>{{this}}))
            {
                detail::start_operation_state(op_state);
            }

            template <typename Sender, typename ReceiverFactory>
            future_data(init_no_addref no_addref, other_allocator const& alloc,
                Sender&& sender, ReceiverFactory&& receiver_factory)
              : base_type(no_addref, alloc)
              , op_state(hpx::execution::experimental::connect(
                    HPX_FORWARD(Sender, sender), receiver_factory(*this)))
            {
            }
            // NOLINTEND(bugprone-crtp-constructor-accessibility)
        };

        HPX_CXX_CORE_EXPORT template <typename T, typename Allocator,
            typename OperationState>
        struct future_data_with_run_loop
          : future_data<T, Allocator, OperationState,
                future_data_with_run_loop<T, Allocator, OperationState>>
          , run_loop_future_data_base
        {
            hpx::execution::experimental::run_loop& loop;

            using base_type = future_data<T, Allocator, OperationState,
                future_data_with_run_loop>;
            using init_no_addref = base_type::init_no_addref;
            using other_allocator = base_type::other_allocator;

            template <typename Sender>
            future_data_with_run_loop(init_no_addref no_addref,
                other_allocator const& alloc,
                run_loop_scheduler_type const& sched, Sender&& sender)
              : base_type(no_addref, alloc, HPX_FORWARD(Sender, sender),
                    [this, &sched](auto& self) {
                        return run_loop_future_receiver<T>{
                            get_run_loop_from_scheduler(sched), this, &self};
                    })
              , run_loop_future_data_base{}
              , loop(get_run_loop_from_scheduler(sched))
            {
                detail::start_operation_state(this->op_state);
            }

            hpx::util::unused_type* get_result_void(
                error_code& ec = throws) override
            {
                execute_deferred(ec);
                return this->base_type::get_result_void(ec);
            }

            void execute_deferred(error_code& = throws) override
            {
                loop.run_until(
                    [this]() { return this->loop_operation_finished; });
            }
        };

        ///////////////////////////////////////////////////////////////////////
        HPX_CXX_CORE_EXPORT template <typename Sender, typename Allocator>
        auto make_future(Sender&& sender, Allocator const& allocator)
        {
            using allocator_type = Allocator;

            using value_types = hpx::execution::experimental::value_types_of_t<
                std::decay_t<Sender>, hpx::execution::experimental::empty_env,
                meta::pack, meta::pack>;

            using result_type =
                std::decay_t<detail::single_result_t<value_types>>;
            using operation_state_type = hpx::util::invoke_result_t<
                hpx::execution::experimental::connect_t, Sender,
                detail::future_receiver<result_type>>;

            using shared_state =
                future_data<result_type, allocator_type, operation_state_type>;
            using init_no_addref = shared_state::init_no_addref;
            using other_allocator = std::allocator_traits<
                allocator_type>::template rebind_alloc<shared_state>;
            using allocator_traits = std::allocator_traits<other_allocator>;
            using unique_ptr = std::unique_ptr<shared_state,
                util::allocator_deleter<other_allocator>>;

            other_allocator alloc(allocator);
            unique_ptr p(allocator_traits::allocate(alloc, 1),
                hpx::util::allocator_deleter<other_allocator>{alloc});

            allocator_traits::construct(alloc, p.get(), init_no_addref{}, alloc,
                HPX_FORWARD(Sender, sender));

            return hpx::traits::future_access<future<result_type>>::create(
                p.release(), false);
        }
#if defined(HPX_GCC_VERSION) && HPX_GCC_VERSION >= 110000
#pragma GCC diagnostic pop
#endif

        ///////////////////////////////////////////////////////////////////////
        HPX_CXX_CORE_EXPORT template <typename Sender, typename Allocator>
        auto make_future_with_run_loop(
            decltype(std::declval<hpx::execution::experimental::run_loop>()
                    .get_scheduler()) const& sched,
            Sender&& sender, Allocator const& allocator)
        {
            using allocator_type = Allocator;

            using value_types = hpx::execution::experimental::value_types_of_t<
                std::decay_t<Sender>, hpx::execution::experimental::empty_env,
                meta::pack, meta::pack>;

            using result_type =
                std::decay_t<detail::single_result_t<value_types>>;
            using operation_state_type = hpx::util::invoke_result_t<
                hpx::execution::experimental::connect_t, Sender,
                detail::run_loop_future_receiver<result_type>>;

            using shared_state = future_data_with_run_loop<result_type,
                allocator_type, operation_state_type>;
            using init_no_addref = shared_state::init_no_addref;
            using other_allocator = std::allocator_traits<
                allocator_type>::template rebind_alloc<shared_state>;
            using allocator_traits = std::allocator_traits<other_allocator>;
            using unique_ptr = std::unique_ptr<shared_state,
                util::allocator_deleter<other_allocator>>;

            other_allocator alloc(allocator);
            unique_ptr p(allocator_traits::allocate(alloc, 1),
                hpx::util::allocator_deleter<other_allocator>{alloc});

            allocator_traits::construct(alloc, p.get(), init_no_addref{}, alloc,
                sched, HPX_FORWARD(Sender, sender));

            return hpx::traits::future_access<future<result_type>>::create(
                p.release(), false);
        }
    }    // namespace detail
}    // namespace hpx::execution::experimental

namespace hpx::traits::detail {

    template <typename T, typename Allocator, typename OperationState,
        typename NewAllocator>
    struct shared_state_allocator<hpx::execution::experimental::detail::
                                      future_data<T, Allocator, OperationState>,
        NewAllocator>
    {
        using type = hpx::execution::experimental::detail::future_data<T,
            NewAllocator, OperationState>;
    };

    template <typename T, typename Allocator, typename OperationState,
        typename NewAllocator>
    struct shared_state_allocator<
        hpx::execution::experimental::detail::future_data_with_run_loop<T,
            Allocator, OperationState>,
        NewAllocator>
    {
        using type =
            hpx::execution::experimental::detail::future_data_with_run_loop<T,
                NewAllocator, OperationState>;
    };
}    // namespace hpx::traits::detail

namespace hpx::execution::experimental {

    ///////////////////////////////////////////////////////////////////////////
    // execution::make_future is a sender consumer that submits the work
    // described by the provided sender for execution, similarly to
    // ensure_started, except that it returns a future that provides an optional
    // tuple of values that were sent by the provided sender on its completion
    // of work.
    //
    // Where 4.20.1 execution::schedule and 4.20.3 execution::transfer_just are
    // meant to enter the domain of senders, make_future is meant to exit the
    // domain of senders, retrieving the result of the task graph.
    //
    // If the provided sender sends an error instead of values, make_future
    // stores that error as an exception in the future, or the original
    // exception if the error is of type std::exception_ptr.
    //
    // If the provided sender sends the "stopped" signal instead of values,
    // make_future calls std::terminate.
    //
    // Overloads, highest preference first: completion-scheduler routing,
    // explicit scheduler.query, default, inject_scheduler, then partial.
    HPX_CXX_CORE_EXPORT inline constexpr struct make_future_t final
    {
        // Prefer the sender's completion scheduler when it customizes
        // make_future.
        // clang-format off
        template <typename Sender,
            typename Allocator = hpx::util::internal_allocator<>,
            HPX_CONCEPT_REQUIRES_(
                is_sender_v<Sender> &&
                hpx::traits::is_allocator_v<Allocator> &&
                experimental::detail::is_completion_scheduler_tag_invocable_v<
                    hpx::execution::experimental::set_value_t,
                    Sender, make_future_t, Allocator
                >
            )>
        // clang-format on
        constexpr HPX_FORCEINLINE auto operator()(
            Sender&& sender, Allocator const& allocator = Allocator{}) const
        {
            auto scheduler =
                hpx::execution::experimental::get_completion_scheduler<
                    hpx::execution::experimental::set_value_t>(
                    hpx::execution::experimental::get_env(sender));

            return make_future_t{}(
                HPX_MOVE(scheduler), HPX_FORWARD(Sender, sender), allocator);
        }

        // Explicit scheduler: make_future(sched, sender, alloc)
        template <typename Scheduler, typename Sender,
            typename Allocator = hpx::util::internal_allocator<>>
        constexpr auto operator()(Scheduler&& sched, Sender&& sender,
            Allocator const& allocator = Allocator{}) const
            requires(
                has_query_v<Scheduler, make_future_t, Sender, Allocator const&>)
        {
            return HPX_FORWARD(Scheduler, sched)
                .query(make_future_t{}, HPX_FORWARD(Sender, sender), allocator);
        }

        // Default: sender (+ optional allocator)
        // clang-format off
        template <typename Sender,
            typename Allocator = hpx::util::internal_allocator<>,
            HPX_CONCEPT_REQUIRES_(
                is_sender_v<Sender> &&
                hpx::traits::is_allocator_v<Allocator> &&
                !experimental::detail::is_completion_scheduler_tag_invocable_v<
                    hpx::execution::experimental::set_value_t,
                    Sender, make_future_t, Allocator
                >
            )>
        // clang-format on
        constexpr HPX_FORCEINLINE auto operator()(
            Sender&& sender, Allocator const& allocator = Allocator{}) const
        {
            return detail::make_future(HPX_FORWARD(Sender, sender), allocator);
        }

        // Partial with scheduler: make_future(sched) | ...
        // clang-format off
        template <typename Scheduler,
            typename Allocator = hpx::util::internal_allocator<>,
            HPX_CONCEPT_REQUIRES_(
                hpx::execution::experimental::is_scheduler_v<Scheduler> &&
                hpx::traits::is_allocator_v<Allocator>
            )>
        // clang-format on
        constexpr HPX_FORCEINLINE auto operator()(Scheduler&& scheduler,
            Allocator const& allocator = Allocator{}) const
        {
            return hpx::execution::experimental::detail::inject_scheduler<
                make_future_t, Scheduler, Allocator>{
                HPX_FORWARD(Scheduler, scheduler), allocator};
        }

        // Partial: make_future(alloc) | ...
        // clang-format off
        template <typename Allocator = hpx::util::internal_allocator<>,
            HPX_CONCEPT_REQUIRES_(
                hpx::traits::is_allocator_v<Allocator>
            )>
        // clang-format on
        constexpr HPX_FORCEINLINE auto operator()(
            Allocator const& allocator = Allocator{}) const
        {
            return detail::partial_algorithm<make_future_t, Allocator>{
                allocator};
        }
    } make_future{};

    template <typename Sender, typename Allocator>
    auto run_loop::run_loop_scheduler::query(
        make_future_t, Sender&& sender, Allocator const& allocator) const
    {
        return detail::make_future_with_run_loop(
            *this, HPX_FORWARD(Sender, sender), allocator);
    }
}    // namespace hpx::execution::experimental
