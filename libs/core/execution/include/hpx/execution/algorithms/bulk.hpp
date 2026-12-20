//  Copyright (c) 2020 ETH Zurich
//  Copyright (c) 2021-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <hpx/execution/algorithms/detail/partial_algorithm.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/type_support.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::execution::experimental {

    HPX_CXX_CORE_EXPORT struct bulk_t;

    ///////////////////////////////////////////////////////////////////////////
    namespace detail {

        template <typename Sender, typename Env>
            requires(
                requires(Sender const& sender, Env const& env) {
                    get_completion_scheduler<set_value_t>(get_env(sender), env);
                } || requires(Env const& env) { get_scheduler(env); })
        auto bulk_connection_scheduler(Sender const& sender, Env const& env)
        {
            if constexpr (requires {
                              get_completion_scheduler<set_value_t>(
                                  get_env(sender), env);
                          })
            {
                return get_completion_scheduler<set_value_t>(
                    get_env(sender), env);
            }
            else
            {
                return get_scheduler(env);
            }
        }

        template <typename Scheduler, typename Sender, typename Shape,
            typename F, typename Receiver>
            requires has_query_v<Scheduler, bulk_t, Sender, Shape, F>
        auto connect_scheduler_bulk(Scheduler&& scheduler, Sender&& sender,
            Shape&& shape, F&& f, Receiver&& receiver);

        template <typename Self, typename T>
        decltype(auto) forward_bulk_member(T& member) noexcept
        {
            if constexpr (std::is_lvalue_reference_v<Self>)
            {
                return (member);
            }
            else
            {
                return HPX_MOVE(member);
            }
        }

        HPX_CXX_CORE_EXPORT template <typename Sender, typename Shape,
            typename F>
        struct bulk_sender
        {
            HPX_NO_UNIQUE_ADDRESS std::decay_t<Sender> sender;
            HPX_NO_UNIQUE_ADDRESS std::decay_t<Shape> shape;
            HPX_NO_UNIQUE_ADDRESS std::decay_t<F> f;

            using sender_concept = hpx::execution::experimental::sender_t;

            template <typename... Args>
            using default_set_value =
                hpx::execution::experimental::completion_signatures<
                    hpx::execution::experimental::set_value_t(Args...)>;

            template <typename Arg>
            using default_set_error =
                hpx::execution::experimental::completion_signatures<
                    hpx::execution::experimental::set_error_t(Arg)>;

            using disable_set_stopped =
                hpx::execution::experimental::completion_signatures<>;

            struct default_set_value_fn
            {
                template <class... Args>
                consteval auto operator()() const noexcept
                {
                    return hpx::execution::experimental::completion_signatures<
                        hpx::execution::experimental::set_value_t(Args...)>{};
                }
            };

            struct default_set_error_fn
            {
                template <class Err>
                consteval auto operator()() const noexcept
                {
                    return hpx::execution::experimental::completion_signatures<
                        hpx::execution::experimental::set_error_t(
                            std::decay_t<Err>)>{};
                }
            };

            template <typename Self, typename Env>
            static consteval auto get_completion_signatures() noexcept
                -> decltype(hpx::execution::experimental::
                        transform_completion_signatures(
                            hpx::execution::experimental::
                                completion_signatures_of_t<Sender, Env>{},
                            default_set_value_fn{}, default_set_error_fn{},
                            hpx::execution::experimental::keep_completion<
                                hpx::execution::experimental::set_stopped_t>{},
                            hpx::execution::experimental::completion_signatures<
                                hpx::execution::experimental::set_error_t(
                                    std::exception_ptr)>{}))
            {
                return {};
            }

            constexpr auto get_env() const noexcept
            {
                return hpx::execution::experimental::get_env(sender);
            };

            template <typename Receiver>
            struct bulk_receiver
            {
                using receiver_concept =
                    hpx::execution::experimental::receiver_t;
                HPX_NO_UNIQUE_ADDRESS std::decay_t<Receiver> receiver;
                HPX_NO_UNIQUE_ADDRESS std::decay_t<Shape> shape;
                HPX_NO_UNIQUE_ADDRESS std::decay_t<F> f;

                template <typename Receiver_, typename Shape_, typename F_>
                bulk_receiver(Receiver_&& receiver, Shape_&& shape, F_&& f)
                  : receiver(HPX_FORWARD(Receiver_, receiver))
                  , shape(HPX_FORWARD(Shape_, shape))
                  , f(HPX_FORWARD(F_, f))
                {
                }

                using env_type = decltype(hpx::execution::experimental::get_env(
                    std::declval<std::decay_t<Receiver> const&>()));

                env_type get_env() const noexcept
                {
                    return hpx::execution::experimental::get_env(receiver);
                }

                template <typename Error>
                void set_error(Error&& error) && noexcept
                {
                    hpx::execution::experimental::set_error(
                        HPX_MOVE(receiver), HPX_FORWARD(Error, error));
                }

                void set_stopped() && noexcept
                {
                    hpx::execution::experimental::set_stopped(
                        HPX_MOVE(receiver));
                }

                template <typename... Ts>
                void set_value(Ts&&... ts) && noexcept
                {
                    hpx::detail::try_catch_exception_ptr(
                        [&]() {
                            for (auto const& s : shape)
                            {
                                HPX_INVOKE(f, s, ts...);
                            }
                            hpx::execution::experimental::set_value(
                                HPX_MOVE(receiver), HPX_FORWARD(Ts, ts)...);
                        },
                        [&](std::exception_ptr ep) {
                            hpx::execution::experimental::set_error(
                                HPX_MOVE(receiver), HPX_MOVE(ep));
                        });
                }
            };

            template <typename Self, typename Receiver>
            static auto connect_generic(Self&& self, Receiver&& receiver)
            {
                auto bulk =
                    bulk_receiver<Receiver>(HPX_FORWARD(Receiver, receiver),
                        forward_bulk_member<Self>(self.shape),
                        forward_bulk_member<Self>(self.f));
                return hpx::execution::experimental::connect(
                    forward_bulk_member<Self>(self.sender), HPX_MOVE(bulk));
            }

            template <typename Self, typename Receiver>
            static auto connect_impl(Self&& self, Receiver&& receiver)
            {
                // The receiver environment may supply a scheduler only when
                // the sender is connected, as with on(scheduler, sender).
                auto&& env = hpx::execution::experimental::get_env(receiver);
                if constexpr (requires {
                                  bulk_connection_scheduler(self.sender, env);
                              })
                {
                    using scheduler_type =
                        decltype(bulk_connection_scheduler(self.sender, env));
                    if constexpr (has_query_v<scheduler_type, bulk_t,
                                      decltype(forward_bulk_member<Self>(
                                          self.sender)),
                                      decltype(forward_bulk_member<Self>(
                                          self.shape)),
                                      decltype(forward_bulk_member<Self>(
                                          self.f))>)
                    {
                        auto scheduler =
                            bulk_connection_scheduler(self.sender, env);
                        return connect_scheduler_bulk(HPX_MOVE(scheduler),
                            forward_bulk_member<Self>(self.sender),
                            forward_bulk_member<Self>(self.shape),
                            forward_bulk_member<Self>(self.f),
                            HPX_FORWARD(Receiver, receiver));
                    }
                    else
                    {
                        return connect_generic(HPX_FORWARD(Self, self),
                            HPX_FORWARD(Receiver, receiver));
                    }
                }
                else
                {
                    return connect_generic(HPX_FORWARD(Self, self),
                        HPX_FORWARD(Receiver, receiver));
                }
            }

            template <typename Receiver>
            auto connect(Receiver&& receiver) &&
            {
                return connect_impl(
                    HPX_MOVE(*this), HPX_FORWARD(Receiver, receiver));
            }

            template <typename Receiver>
            auto connect(Receiver&& receiver) &
            {
                return connect_impl(*this, HPX_FORWARD(Receiver, receiver));
            }
        };
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    //
    // execution::bulk is used to run a task repeatedly for every index in an
    // index space.
    //
    // Returns a sender describing the task of invoking the provided function
    // with every index in the provided shape along with the values sent by the
    // input sender. The returned sender completes once all invocations have
    // completed, or an error has occurred. If it completes by sending values,
    // they are equivalent to those sent by the input sender.
    //
    // No instance of function will begin executing until the returned sender is
    // started. Each invocation of function runs in an execution agent whose
    // forward progress guarantees are determined by the scheduler on which they
    // are run. All agents created by a single use of bulk execute with the same
    // guarantee. This allows, for instance, a scheduler to execute all
    // invocations of the function in parallel.
    //
    // The bulk operation is intended to be used at the point where the number
    // of agents to be created is known and provided to bulk via its shape
    // parameter. For some parallel computations, the number of agents to be
    // created may be a function of the input data or dynamic conditions of the
    // execution environment. In such cases, bulk can be combined with
    // additional operations such as let_value to deliver dynamic shape
    // information to the bulk operation.
    //
    // Overloads, highest preference first: completion-scheduler routing,
    // explicit scheduler.query, default bulk_sender, then partial apply.
    HPX_CXX_CORE_EXPORT inline constexpr struct bulk_t final
    {
        // Prefer the sender's completion scheduler when it customizes bulk.
        // clang-format off
        template <typename Sender, typename Shape, typename F,
            HPX_CONCEPT_REQUIRES_(
                is_sender_v<Sender> &&
                experimental::detail::is_completion_scheduler_tag_invocable_v<
                    hpx::execution::experimental::set_value_t, Sender,
                    bulk_t, Shape, F&&
                >
            )>
        // clang-format on
        constexpr HPX_FORCEINLINE auto operator()(
            Sender&& sender, Shape const& shape, F&& f) const
        {
            auto scheduler =
                hpx::execution::experimental::get_completion_scheduler<
                    hpx::execution::experimental::set_value_t>(
                    hpx::execution::experimental::get_env(sender));

            return HPX_FORWARD(decltype(scheduler), scheduler)
                .query(bulk_t{}, HPX_FORWARD(Sender, sender), shape,
                    HPX_FORWARD(F, f));
        }

        // Explicit scheduler: bulk(sched, sender, shape, f)
        template <typename Scheduler, typename Sender, typename Shape,
            typename F>
        constexpr auto operator()(
            Scheduler&& sched, Sender&& sender, Shape const& shape, F&& f) const
            requires has_query_v<Scheduler, bulk_t, Sender, Shape const&, F&&>
        {
            return HPX_FORWARD(Scheduler, sched)
                .query(bulk_t{}, HPX_FORWARD(Sender, sender), shape,
                    HPX_FORWARD(F, f));
        }

        // Default: integral shape -> counting_shape
        // clang-format off
        template <typename Sender, typename Shape, typename F,
            HPX_CONCEPT_REQUIRES_(
                is_sender_v<Sender> &&
                std::is_integral_v<Shape> &&
                !experimental::detail::is_completion_scheduler_tag_invocable_v<
                    hpx::execution::experimental::set_value_t, Sender,
                    bulk_t, Shape, F&&
                >
            )>
        // clang-format on
        constexpr HPX_FORCEINLINE auto operator()(
            Sender&& sender, Shape const& shape, F&& f) const
        {
            return detail::bulk_sender<Sender, hpx::util::counting_shape<Shape>,
                F>{HPX_FORWARD(Sender, sender),
                hpx::util::counting_shape(shape), HPX_FORWARD(F, f)};
        }

        // Default: non-integral shape
        // clang-format off
        template <typename Sender, typename Shape, typename F,
            HPX_CONCEPT_REQUIRES_(
                is_sender_v<Sender> &&
                !std::is_integral_v<std::decay_t<Shape>> &&
                !experimental::detail::is_completion_scheduler_tag_invocable_v<
                    hpx::execution::experimental::set_value_t, Sender,
                    bulk_t, Shape, F&&
                >
            )>
        // clang-format on
        constexpr HPX_FORCEINLINE auto operator()(
            Sender&& sender, Shape&& shape, F&& f) const
        {
            return detail::bulk_sender<Sender, Shape, F>{
                HPX_FORWARD(Sender, sender), HPX_FORWARD(Shape, shape),
                HPX_FORWARD(F, f)};
        }

        // Partial: bulk(shape, f) | ...
        template <typename Shape, typename F>
        constexpr HPX_FORCEINLINE auto operator()(Shape&& shape, F&& f) const
        {
            return detail::partial_algorithm<bulk_t, Shape, F>{
                HPX_FORWARD(Shape, shape), HPX_FORWARD(F, f)};
        }
    } bulk{};

    namespace detail {
        template <typename Scheduler, typename Sender, typename Shape,
            typename F, typename Receiver>
            requires has_query_v<Scheduler, bulk_t, Sender, Shape, F>
        auto connect_scheduler_bulk(Scheduler&& scheduler, Sender&& sender,
            Shape&& shape, F&& f, Receiver&& receiver)
        {
            return hpx::execution::experimental::connect(
                HPX_FORWARD(Scheduler, scheduler)
                    .query(bulk_t{}, HPX_FORWARD(Sender, sender),
                        HPX_FORWARD(Shape, shape), HPX_FORWARD(F, f)),
                HPX_FORWARD(Receiver, receiver));
        }
    }    // namespace detail
}    // namespace hpx::execution::experimental
