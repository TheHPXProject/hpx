//  Copyright (c) 2017-2026 Hartmut Kaiser
//  Copyright (c) 2026 Sai Charan Arvapally
//  Copyright (c) 2017 Google
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/execution_base/dependency_graph.hpp>
#include <hpx/execution_base/detail/execution_member_detect.hpp>
#include <hpx/execution_base/traits/is_executor.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/tag_invoke.hpp>
#include <hpx/tag_invoke/macros.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::execution {

    ///////////////////////////////////////////////////////////////////////////
    /// Function invocations executed by a group of sequential execution agents
    /// execute in sequential order.
    HPX_CXX_CORE_EXPORT struct sequenced_execution_tag
    {
    };

    /// Function invocations executed by a group of parallel execution agents
    /// execute in unordered fashion. Any such invocations executing in the
    /// same thread are indeterminately sequenced with respect to each other.
    ///
    /// \note \a parallel_execution_tag is weaker than
    ///       \a sequenced_execution_tag.
    HPX_CXX_CORE_EXPORT struct parallel_execution_tag
    {
    };

    /// Function invocations executed by a group of vector execution agents are
    /// permitted to execute in unordered fashion when executed in different
    /// threads, and un-sequenced with respect to one another when executed in
    /// the same thread.
    ///
    /// \note \a unsequenced_execution_tag is weaker than
    ///       \a parallel_execution_tag.
    HPX_CXX_CORE_EXPORT struct unsequenced_execution_tag
    {
    };
}    // namespace hpx::execution

namespace hpx::parallel::execution {

    ///////////////////////////////////////////////////////////////////////////
    // Executor customization points
    namespace detail {

        /// \cond NOINTERNAL
        HPX_CXX_CORE_EXPORT template <typename Executor, typename Enable = void>
        struct async_execute_fn_helper;

        HPX_CXX_CORE_EXPORT template <typename Executor, typename Enable = void>
        struct sync_execute_fn_helper;

        HPX_CXX_CORE_EXPORT template <typename Executor, typename Enable = void>
        struct then_execute_fn_helper;

        HPX_CXX_CORE_EXPORT template <typename Executor, typename Enable = void>
        struct post_fn_helper;

        HPX_CXX_CORE_EXPORT template <typename Executor, typename Enable = void>
        struct bulk_async_execute_fn_helper;

        HPX_CXX_CORE_EXPORT template <typename Executor, typename Enable = void>
        struct bulk_sync_execute_fn_helper;

        HPX_CXX_CORE_EXPORT template <typename Executor, typename Enable = void>
        struct bulk_then_execute_fn_helper;

        HPX_CXX_CORE_EXPORT template <typename Executor, typename Enable = void>
        struct async_invoke_fn_helper;

        HPX_CXX_CORE_EXPORT template <typename Executor, typename Enable = void>
        struct sync_invoke_fn_helper;
        /// \endcond
    }    // namespace detail

    HPX_CXX_CORE_EXPORT struct sync_execute_t;
    HPX_CXX_CORE_EXPORT struct async_execute_t;
    HPX_CXX_CORE_EXPORT struct then_execute_t;
    HPX_CXX_CORE_EXPORT struct post_t;
    HPX_CXX_CORE_EXPORT struct bulk_sync_execute_t;
    HPX_CXX_CORE_EXPORT struct bulk_async_execute_t;
    HPX_CXX_CORE_EXPORT struct bulk_then_execute_t;

    namespace detail {

        /// \cond NOINTERNAL
        // Whether a customization point is customized for the given
        // arguments, by a member function of the executor or by a tag_invoke
        // overload. The customization points fall back to the emulations of
        // hpx/execution/executors/execution.hpp only where it is not, and the
        // emulations ask this instead of whether the customization point is
        // invocable: that would include the fallback being instantiated, whose
        // return type isn't deduced yet. These are concepts so that the
        // tag_invoke overloads are looked at only if there is no member
        // function (a tag_invoke overload may call the customization point).
        HPX_CXX_CORE_EXPORT template <typename Executor, typename F,
            typename... Ts>
        concept sync_execute_customized =
            has_sync_execute_member<Executor, F, Ts...> ||
            hpx::functional::is_tag_invocable_v<sync_execute_t, Executor&&, F&&,
                Ts&&...>;

        HPX_CXX_CORE_EXPORT template <typename Executor, typename F,
            typename... Ts>
        concept async_execute_customized =
            has_async_execute_member<Executor, F, Ts...> ||
            hpx::functional::is_tag_invocable_v<async_execute_t, Executor&&,
                F&&, Ts&&...>;

        HPX_CXX_CORE_EXPORT template <typename Executor, typename F,
            typename Future, typename... Ts>
        concept then_execute_customized =
            has_then_execute_member<Executor, F, Future, Ts...> ||
            hpx::functional::is_tag_invocable_v<then_execute_t, Executor&&, F&&,
                Future&&, Ts&&...>;

        HPX_CXX_CORE_EXPORT template <typename Executor, typename F,
            typename... Ts>
        concept post_customized = has_post_member<Executor, F, Ts...> ||
            hpx::functional::is_tag_invocable_v<post_t, Executor&&, F&&,
                Ts&&...>;

        // for shapes that aren't integral (the customization points turn
        // integral shapes into counting shapes first)
        HPX_CXX_CORE_EXPORT template <typename Executor, typename F,
            typename Shape, typename... Ts>
        concept bulk_sync_execute_customized =
            has_bulk_sync_execute_member<Executor, F, Shape, Ts...> ||
            hpx::functional::is_tag_invocable_v<bulk_sync_execute_t, Executor&&,
                F&&, Shape const&, Ts&&...>;

        HPX_CXX_CORE_EXPORT template <typename Executor, typename F,
            typename Shape, typename... Ts>
        concept bulk_async_execute_customized =
            has_bulk_async_execute_member<Executor, F, Shape, Ts...> ||
            hpx::traits::is_bulk_two_way_executor_v<std::decay_t<Executor>> ||
            hpx::functional::is_tag_invocable_v<bulk_async_execute_t,
                Executor&&, F&&, Shape const&, Ts&&...>;

        HPX_CXX_CORE_EXPORT template <typename Executor, typename F,
            typename Shape, typename Future, typename... Ts>
        concept bulk_then_execute_customized =
            has_bulk_then_execute_member<Executor, F, Shape, Future, Ts...> ||
            hpx::functional::is_tag_invocable_v<bulk_then_execute_t, Executor&&,
                F&&, Shape const&, Future&&, Ts&&...>;
        /// \endcond
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    // define customization points

    // OneWayExecutor customization point: execution::sync_execute

    /// Customization point for synchronous execution agent creation.
    ///
    /// This synchronously creates a single function invocation f() using
    /// the associated executor. The execution of the supplied function
    /// synchronizes with the caller
    ///
    /// \param exec [in] The executor object to use for scheduling of the
    ///             function \a f.
    /// \param f    [in] The function which will be scheduled using the
    ///             given executor.
    /// \param ts   [in] Additional arguments to use to invoke \a f.
    ///
    /// \returns f(ts...)'s result
    ///
    /// \note It will call exec.sync_execute(f, ts...) if the executor exposes
    ///       a corresponding member function. For two-way executors it will
    ///       invoke async_execute and wait for the task's completion before
    ///       returning.
    ///
    HPX_CXX_CORE_EXPORT inline constexpr struct sync_execute_t final
    {
        // Primary: forward to member function if available
        template <typename Executor, typename F, typename... Ts>
            requires(detail::has_sync_execute_member<Executor, F, Ts...>)
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Ts&&... ts) const
        {
            return HPX_FORWARD(Executor, exec)
                .sync_execute(HPX_FORWARD(F, f), HPX_FORWARD(Ts, ts)...);
        }

        // Deprecated: ADL tag_invoke backwards compatibility
        template <typename Executor, typename F, typename... Ts>
            requires(!detail::has_sync_execute_member<Executor, F, Ts...> &&
                hpx::functional::is_tag_invocable_v<sync_execute_t, Executor &&,
                    F &&, Ts && ...>)
        HPX_DEPRECATED_V(2, 0,
            "tag_invoke overloads for sync_execute are deprecated. "
            "Define a .sync_execute() member function instead.")
        HPX_FORCEINLINE decltype(auto)
        operator()(Executor&& exec, F&& f, Ts&&... ts) const
        {
            return hpx::functional::tag_invoke_ns::tag_invoke(sync_execute_t{},
                HPX_FORWARD(Executor, exec), HPX_FORWARD(F, f),
                HPX_FORWARD(Ts, ts)...);
        }

        // Fallback: use fn_helper
        template <executor_any Executor, typename F, typename... Ts>
            requires(!detail::sync_execute_customized<Executor, F, Ts...> &&
                (std::invocable<F &&, Ts && ...> ||
                    hpx::traits::is_action_v<std::decay_t<F>>) )
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Ts&&... ts) const
        {
            return detail::sync_execute_fn_helper<std::decay_t<Executor>>::call(
                HPX_FORWARD(Executor, exec), HPX_FORWARD(F, f),
                HPX_FORWARD(Ts, ts)...);
        }
    } sync_execute{};

    ///////////////////////////////////////////////////////////////////////////
    // TwoWayExecutor customization points: execution::async_execute,
    // execution::sync_execute, and execution::then_execute

    /// Customization point for asynchronous execution agent creation.
    ///
    /// This asynchronously creates a single function invocation f() using
    /// the associated executor.
    ///
    /// \param exec [in] The executor object to use for scheduling of the
    ///             function \a f.
    /// \param f    [in] The function which will be scheduled using the
    ///             given executor.
    /// \param ts   [in] Additional arguments to use to invoke \a f.
    ///
    /// \note Executors have to implement only `async_execute()`. All other
    ///       functions will be emulated by this or other customization
    ///       points in terms of this single basic primitive. However, some
    ///       executors will naturally specialize all operations for
    ///       maximum efficiency.
    ///
    /// \note This is valid for one way executors (calls
    ///       make_ready_future(exec.sync_execute(f, ts...) if it exists)
    ///       and for two-way executors (calls exec.async_execute(f, ts...)
    ///       if it exists).
    ///
    /// \returns f(ts...)'s result through a future
    ///
    HPX_CXX_CORE_EXPORT inline constexpr struct async_execute_t final
    {
        // Primary: forward to member function if available
        template <typename Executor, typename F, typename... Ts>
            requires(detail::has_async_execute_member<Executor, F, Ts...>)
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Ts&&... ts) const
        {
            return HPX_FORWARD(Executor, exec)
                .async_execute(HPX_FORWARD(F, f), HPX_FORWARD(Ts, ts)...);
        }

        // Deprecated: ADL tag_invoke backwards compatibility
        template <typename Executor, typename F, typename... Ts>
            requires(!detail::has_async_execute_member<Executor, F, Ts...> &&
                hpx::functional::is_tag_invocable_v<async_execute_t,
                    Executor &&, F &&, Ts && ...>)
        HPX_DEPRECATED_V(2, 0,
            "tag_invoke overloads for async_execute are deprecated. "
            "Define an .async_execute() member function instead.")
        HPX_FORCEINLINE decltype(auto)
        operator()(Executor&& exec, F&& f, Ts&&... ts) const
        {
            return hpx::functional::tag_invoke_ns::tag_invoke(async_execute_t{},
                HPX_FORWARD(Executor, exec), HPX_FORWARD(F, f),
                HPX_FORWARD(Ts, ts)...);
        }

        // Fallback: use fn_helper
        template <executor_any Executor, typename F, typename... Ts>
            requires(!detail::async_execute_customized<Executor, F, Ts...> &&
                (std::invocable<F &&, Ts && ...> ||
                    hpx::traits::is_action_v<std::decay_t<F>>) )
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Ts&&... ts) const
        {
            return detail::async_execute_fn_helper<
                std::decay_t<Executor>>::call(HPX_FORWARD(Executor, exec),
                HPX_FORWARD(F, f), HPX_FORWARD(Ts, ts)...);
        }
    } async_execute{};

    /// Customization point for execution agent creation depending on a
    /// given future.
    ///
    /// This creates a single function invocation f() using the associated
    /// executor after the given future object has become ready.
    ///
    /// \param exec [in] The executor object to use for scheduling of the
    ///             function \a f.
    /// \param f    [in] The function which will be scheduled using the
    ///             given executor.
    /// \param predecessor [in] The future object the execution of the
    ///             given function depends on.
    /// \param ts   [in] Additional arguments to use to invoke \a f.
    ///
    /// \returns f(ts...)'s result through a future
    ///
    /// \note This is valid for two-way executors (calls
    ///       exec.then_execute(f, predecessor, ts...) if it exists) and
    ///       for one way executors (calls predecessor.then(bind(f, ts...))).
    ///
    HPX_CXX_CORE_EXPORT inline constexpr struct then_execute_t final
    {
        // Primary: forward to member function if available
        template <typename Executor, typename F, typename Future,
            typename... Ts>
            requires(
                detail::has_then_execute_member<Executor, F, Future, Ts...>)
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Future&& predecessor, Ts&&... ts) const
        {
            return HPX_FORWARD(Executor, exec)
                .then_execute(HPX_FORWARD(F, f),
                    HPX_FORWARD(Future, predecessor), HPX_FORWARD(Ts, ts)...);
        }

        // Deprecated: ADL tag_invoke backwards compatibility
        template <typename Executor, typename F, typename Future,
            typename... Ts>
            requires(
                !detail::has_then_execute_member<Executor, F, Future, Ts...> &&
                hpx::functional::is_tag_invocable_v<then_execute_t, Executor &&,
                    F &&, Future &&, Ts && ...>)
        HPX_DEPRECATED_V(2, 0,
            "tag_invoke overloads for then_execute are deprecated. "
            "Define a .then_execute() member function instead.")
        HPX_FORCEINLINE decltype(auto)
        operator()(
            Executor&& exec, F&& f, Future&& predecessor, Ts&&... ts) const
        {
            return hpx::functional::tag_invoke_ns::tag_invoke(then_execute_t{},
                HPX_FORWARD(Executor, exec), HPX_FORWARD(F, f),
                HPX_FORWARD(Future, predecessor), HPX_FORWARD(Ts, ts)...);
        }

        // Fallback: use fn_helper
        template <executor_any Executor, typename F, typename Future,
            typename... Ts>
            requires(
                !detail::then_execute_customized<Executor, F, Future, Ts...> &&
                std::invocable<F &&, Future &&, Ts && ...>)
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Future&& predecessor, Ts&&... ts) const
        {
            return detail::then_execute_fn_helper<std::decay_t<Executor>>::call(
                HPX_FORWARD(Executor, exec), HPX_FORWARD(F, f),
                HPX_FORWARD(Future, predecessor), HPX_FORWARD(Ts, ts)...);
        }
    } then_execute{};

    ///////////////////////////////////////////////////////////////////////
    // NonBlockingOneWayExecutor customization point: execution::post

    /// Customization point for asynchronous fire & forget execution
    /// agent creation.
    ///
    /// This asynchronously (fire & forget) creates a single function
    /// invocation f() using the associated executor.
    ///
    /// \param exec [in] The executor object to use for scheduling of the
    ///             function \a f.
    /// \param f    [in] The function which will be scheduled using the
    ///             given executor.
    /// \param ts   [in] Additional arguments to use to invoke \a f.
    ///
    /// \note This is valid for two-way executors (calls
    ///       exec.post(f, ts...), if available, otherwise
    ///       it calls exec.async_execute(f, ts...) while discarding the
    ///       returned future), and for non-blocking two-way executors
    ///       (calls exec.post(f, ts...) if it exists).
    ///
    HPX_CXX_CORE_EXPORT inline constexpr struct post_t final
    {
        // Primary: forward to member function if available
        template <typename Executor, typename F, typename... Ts>
            requires(detail::has_post_member<Executor, F, Ts...>)
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Ts&&... ts) const
        {
            return HPX_FORWARD(Executor, exec)
                .post(HPX_FORWARD(F, f), HPX_FORWARD(Ts, ts)...);
        }

        // Deprecated: ADL tag_invoke backwards compatibility
        template <typename Executor, typename F, typename... Ts>
            requires(!detail::has_post_member<Executor, F, Ts...> &&
                hpx::functional::is_tag_invocable_v<post_t, Executor &&, F &&,
                    Ts && ...>)
        HPX_DEPRECATED_V(2, 0,
            "tag_invoke overloads for post are deprecated. "
            "Define a .post() member function instead.")
        HPX_FORCEINLINE decltype(auto)
        operator()(Executor&& exec, F&& f, Ts&&... ts) const
        {
            return hpx::functional::tag_invoke_ns::tag_invoke(post_t{},
                HPX_FORWARD(Executor, exec), HPX_FORWARD(F, f),
                HPX_FORWARD(Ts, ts)...);
        }

        // Fallback: use fn_helper
        template <executor_any Executor, typename F, typename... Ts>
            requires(!detail::post_customized<Executor, F, Ts...>)
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Ts&&... ts) const
        {
            return detail::post_fn_helper<std::decay_t<Executor>>::call(
                HPX_FORWARD(Executor, exec), HPX_FORWARD(F, f),
                HPX_FORWARD(Ts, ts)...);
        }
    } post{};

    ///////////////////////////////////////////////////////////////////////
    // BulkTwoWayExecutor customization points:
    // execution::bulk_async_execute, execution::bulk_sync_execute,
    // execution::bulk_then_execute

    /// Bulk form of synchronous execution agent creation.
    ///
    /// \note This is deliberately different from the bulk_sync_execute
    ///       customization points specified in P0443.The bulk_sync_execute
    ///       customization point defined here is more generic and is used
    ///       as the workhorse for implementing the specified APIs.
    ///
    /// This synchronously creates a group of function invocations f(i)
    /// whose ordering is given by the execution_category associated with
    /// the executor. The function synchronizes the execution of all
    /// scheduled functions with the caller.
    ///
    /// Here \a i takes on all values in the index space implied by shape.
    /// All exceptions thrown by invocations of f(i) are reported in a
    /// manner consistent with parallel algorithm execution through the
    /// returned future.
    ///
    /// \param exec  [in] The executor object to use for scheduling of the
    ///              function \a f.
    /// \param f     [in] The function which will be scheduled using the
    ///              given executor.
    /// \param shape [in] The shape objects which defines the iteration
    ///              boundaries for the arguments to be passed to \a f.
    /// \param ts    [in] Additional arguments to use to invoke \a f.
    ///
    /// \returns The return type of \a executor_type::bulk_sync_execute
    ///          if defined by \a executor_type. Otherwise, a vector holding
    ///          the returned values of each invocation of \a f except when
    ///          \a f returns void, which case void is returned.
    ///
    /// \note This calls exec.bulk_sync_execute(f, shape, ts...) if it
    ///       exists; otherwise it executes sync_execute(f, shape, ts...)
    ///       as often as needed.
    ///
    HPX_CXX_CORE_EXPORT inline constexpr struct bulk_sync_execute_t final
    {
        // Primary: forward to member function if available
        template <typename Executor, typename F, typename Shape, typename... Ts>
            requires(!std::integral<Shape> &&
                detail::has_bulk_sync_execute_member<Executor, F, Shape, Ts...>)
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Shape const& shape, Ts&&... ts) const
        {
            return HPX_FORWARD(Executor, exec)
                .bulk_sync_execute(
                    HPX_FORWARD(F, f), shape, HPX_FORWARD(Ts, ts)...);
        }

        // Deprecated: ADL tag_invoke backwards compatibility
        template <typename Executor, typename F, typename Shape, typename... Ts>
            requires(!std::integral<Shape> &&
                !detail::has_bulk_sync_execute_member<Executor, F, Shape,
                    Ts...> &&
                hpx::functional::is_tag_invocable_v<bulk_sync_execute_t,
                    Executor &&, F &&, Shape const&, Ts && ...>)
        HPX_DEPRECATED_V(2, 0,
            "tag_invoke overloads for bulk_sync_execute are deprecated. "
            "Define a .bulk_sync_execute() member function instead.")
        HPX_FORCEINLINE decltype(auto)
        operator()(Executor&& exec, F&& f, Shape const& shape, Ts&&... ts) const
        {
            return hpx::functional::tag_invoke_ns::tag_invoke(
                bulk_sync_execute_t{}, HPX_FORWARD(Executor, exec),
                HPX_FORWARD(F, f), shape, HPX_FORWARD(Ts, ts)...);
        }

        // Fallback: non-integral shape
        template <executor_any Executor, typename F, typename Shape,
            typename... Ts>
            requires(!std::integral<Shape> &&
                !detail::bulk_sync_execute_customized<Executor, F, Shape,
                    Ts...>)
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Shape const& shape, Ts&&... ts) const
        {
            return detail::bulk_sync_execute_fn_helper<
                std::decay_t<Executor>>::call(HPX_FORWARD(Executor, exec),
                HPX_FORWARD(F, f), shape, HPX_FORWARD(Ts, ts)...);
        }

        // Integral shape: convert to counting_shape and recurse
        template <executor_any Executor, typename F, typename Shape,
            typename... Ts>
            requires(std::integral<Shape>)
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Shape const& shape, Ts&&... ts) const
        {
            return (*this)(HPX_FORWARD(Executor, exec), HPX_FORWARD(F, f),
                hpx::util::counting_shape(shape), HPX_FORWARD(Ts, ts)...);
        }
    } bulk_sync_execute{};

    /// Bulk form of asynchronous execution agent creation.
    ///
    /// \note This is deliberately different from the bulk_async_execute
    ///       customization points specified in P0443.The bulk_async_execute
    ///       customization point defined here is more generic and is used
    ///       as the workhorse for implementing the specified APIs.
    ///
    /// This asynchronously creates a group of function invocations f(i)
    /// whose ordering is given by the execution_category associated with
    /// the executor.
    ///
    /// Here \a i takes on all values in the index space implied by shape.
    /// All exceptions thrown by invocations of f(i) are reported in a
    /// manner consistent with parallel algorithm execution through the
    /// returned future.
    ///
    /// \param exec  [in] The executor object to use for scheduling of the
    ///              function \a f.
    /// \param f     [in] The function which will be scheduled using the
    ///              given executor.
    /// \param shape [in] The shape objects which defines the iteration
    ///              boundaries for the arguments to be passed to \a f.
    /// \param ts    [in] Additional arguments to use to invoke \a f.
    ///
    /// \returns The return type of \a executor_type::bulk_async_execute if
    ///          defined by \a executor_type. Otherwise, a vector
    ///          of futures holding the returned values of each invocation
    ///          of \a f.
    ///
    /// \note This calls exec.bulk_async_execute(f, shape, ts...) if it
    ///       exists; otherwise it executes async_execute(f, shape, ts...)
    ///       as often as needed.
    ///
    HPX_CXX_CORE_EXPORT inline constexpr struct bulk_async_execute_t final
    {
        // Primary: forward to member function if available
        template <typename Executor, typename F, typename Shape, typename... Ts>
            requires(!std::integral<Shape> &&
                detail::has_bulk_async_execute_member<Executor, F, Shape,
                    Ts...>)
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Shape const& shape, Ts&&... ts) const
        {
            return HPX_FORWARD(Executor, exec)
                .bulk_async_execute(
                    HPX_FORWARD(F, f), shape, HPX_FORWARD(Ts, ts)...);
        }

        // Trait-based: executor is marked as bulk_two_way_executor but concept
        // check fails (e.g. due to circular return type deduction)
        template <typename Executor, typename F, typename Shape, typename... Ts>
            requires(!std::integral<Shape> &&
                !detail::has_bulk_async_execute_member<Executor, F, Shape,
                    Ts...> &&
                hpx::traits::is_bulk_two_way_executor_v<
                    std::decay_t<Executor>> &&
                !hpx::functional::is_tag_invocable_v<bulk_async_execute_t,
                    Executor &&, F &&, Shape const&, Ts && ...>)
        HPX_FORCEINLINE auto operator()(
            Executor&& exec, F&& f, Shape const& shape, Ts&&... ts) const
            -> decltype(HPX_FORWARD(Executor, exec)
                    .bulk_async_execute(
                        HPX_FORWARD(F, f), shape, HPX_FORWARD(Ts, ts)...))
        {
            return HPX_FORWARD(Executor, exec)
                .bulk_async_execute(
                    HPX_FORWARD(F, f), shape, HPX_FORWARD(Ts, ts)...);
        }

        // Deprecated: ADL tag_invoke backwards compatibility
        template <typename Executor, typename F, typename Shape, typename... Ts>
            requires(!std::integral<Shape> &&
                !detail::has_bulk_async_execute_member<Executor, F, Shape,
                    Ts...> &&
                hpx::functional::is_tag_invocable_v<bulk_async_execute_t,
                    Executor &&, F &&, Shape const&, Ts && ...>)
        HPX_DEPRECATED_V(2, 0,
            "tag_invoke overloads for bulk_async_execute are deprecated. "
            "Define a .bulk_async_execute() member function instead.")
        HPX_FORCEINLINE decltype(auto)
        operator()(Executor&& exec, F&& f, Shape const& shape, Ts&&... ts) const
        {
            return hpx::functional::tag_invoke_ns::tag_invoke(
                bulk_async_execute_t{}, HPX_FORWARD(Executor, exec),
                HPX_FORWARD(F, f), shape, HPX_FORWARD(Ts, ts)...);
        }

        // Fallback: non-integral shape, not bulk_two_way_executor
        template <executor_any Executor, typename F, typename Shape,
            typename... Ts>
            requires(!std::integral<Shape> &&
                !detail::bulk_async_execute_customized<Executor, F, Shape,
                    Ts...>)
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Shape const& shape, Ts&&... ts) const
        {
            return detail::bulk_async_execute_fn_helper<
                std::decay_t<Executor>>::call(HPX_FORWARD(Executor, exec),
                HPX_FORWARD(F, f), shape, HPX_FORWARD(Ts, ts)...);
        }

        // Integral shape: convert to counting_shape and recurse
        template <executor_any Executor, typename F, typename Shape,
            typename... Ts>
            requires(std::integral<Shape>)
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Shape const& shape, Ts&&... ts) const
        {
            return (*this)(HPX_FORWARD(Executor, exec), HPX_FORWARD(F, f),
                hpx::util::counting_shape(shape), HPX_FORWARD(Ts, ts)...);
        }
    } bulk_async_execute{};

    /// Bulk form of execution agent creation depending on a given future.
    ///
    /// \note This is deliberately different from the then_sync_execute
    ///       customization points specified in P0443.The bulk_then_execute
    ///       customization point defined here is more generic and is used
    ///       as the workhorse for implementing the specified APIs.
    ///
    /// This creates a group of function invocations f(i)
    /// whose ordering is given by the execution_category associated with
    /// the executor.
    ///
    /// Here \a i takes on all values in the index space implied by shape.
    /// All exceptions thrown by invocations of f(i) are reported in a
    /// manner consistent with parallel algorithm execution through the
    /// returned future.
    ///
    /// \param exec  [in] The executor object to use for scheduling of the
    ///              function \a f.
    /// \param f     [in] The function which will be scheduled using the
    ///              given executor.
    /// \param shape [in] The shape objects which defines the iteration
    ///              boundaries for the arguments to be passed to \a f.
    /// \param predecessor [in] The future object the execution of the
    ///             given function depends on.
    /// \param ts    [in] Additional arguments to use to invoke \a f.
    ///
    /// \returns The return type of \a executor_type::bulk_then_execute
    ///          if defined by \a executor_type. Otherwise, a vector holding
    ///          the returned values of each invocation of \a f.
    ///
    /// \note This calls exec.bulk_then_execute(f, shape, pred, ts...) if it
    ///       exists; otherwise it executes
    ///       sync_execute(f, shape, pred.share(), ts...) (if this executor
    ///       is also an OneWayExecutor), or
    ///       async_execute(f, shape, pred.share(), ts...) (if this executor
    ///       is also a TwoWayExecutor) - as often as needed.
    ///
    HPX_CXX_CORE_EXPORT inline constexpr struct bulk_then_execute_t final
    {
        // Primary: forward to member function if available
        template <typename Executor, typename F, typename Shape,
            typename Future, typename... Ts>
            requires(!std::integral<Shape> &&
                detail::has_bulk_then_execute_member<Executor, F, Shape, Future,
                    Ts...>)
        HPX_FORCEINLINE decltype(auto) operator()(Executor&& exec, F&& f,
            Shape const& shape, Future&& predecessor, Ts&&... ts) const
        {
            return HPX_FORWARD(Executor, exec)
                .bulk_then_execute(HPX_FORWARD(F, f), shape,
                    HPX_FORWARD(Future, predecessor), HPX_FORWARD(Ts, ts)...);
        }

        // Deprecated: ADL tag_invoke backwards compatibility
        template <typename Executor, typename F, typename Shape,
            typename Future, typename... Ts>
            requires(!std::integral<Shape> &&
                !detail::has_bulk_then_execute_member<Executor, F, Shape,
                    Future, Ts...> &&
                hpx::functional::is_tag_invocable_v<bulk_then_execute_t,
                    Executor &&, F &&, Shape const&, Future &&, Ts && ...>)
        HPX_DEPRECATED_V(2, 0,
            "tag_invoke overloads for bulk_then_execute are deprecated. "
            "Define a .bulk_then_execute() member function instead.")
        HPX_FORCEINLINE decltype(auto)
        operator()(Executor&& exec, F&& f, Shape const& shape,
            Future&& predecessor, Ts&&... ts) const
        {
            return hpx::functional::tag_invoke_ns::tag_invoke(
                bulk_then_execute_t{}, HPX_FORWARD(Executor, exec),
                HPX_FORWARD(F, f), shape, HPX_FORWARD(Future, predecessor),
                HPX_FORWARD(Ts, ts)...);
        }

        // Fallback: non-integral shape
        template <executor_any Executor, typename F, typename Shape,
            typename Future, typename... Ts>
            requires(!std::integral<Shape> &&
                !detail::bulk_then_execute_customized<Executor, F, Shape,
                    Future, Ts...>)
        HPX_FORCEINLINE decltype(auto) operator()(Executor&& exec, F&& f,
            Shape const& shape, Future&& predecessor, Ts&&... ts) const
        {
            return detail::bulk_then_execute_fn_helper<
                std::decay_t<Executor>>::call(HPX_FORWARD(Executor, exec),
                HPX_FORWARD(F, f), shape, HPX_FORWARD(Future, predecessor),
                HPX_FORWARD(Ts, ts)...);
        }

        // Integral shape: convert to counting_shape and recurse
        template <executor_any Executor, typename F, typename Shape,
            typename Future, typename... Ts>
            requires(std::integral<Shape>)
        HPX_FORCEINLINE decltype(auto) operator()(Executor&& exec, F&& f,
            Shape const& shape, Future&& predecessor, Ts&&... ts) const
        {
            return (*this)(HPX_FORWARD(Executor, exec), HPX_FORWARD(F, f),
                hpx::util::counting_shape(shape),
                HPX_FORWARD(Future, predecessor), HPX_FORWARD(Ts, ts)...);
        }
    } bulk_then_execute{};

    namespace detail {

        // Runs a job graph in waves, on executors that don't run it
        // themselves: one bulk_sync_execute over the jobs that are ready,
        // whose jobs report what they release to their own slot (no lock);
        // those jobs are the next wave, until a wave releases nothing. An
        // exception ends the run after its wave.
        template <typename BulkSyncExecute, typename Executor, typename F,
            typename Graph, typename... Ts>
        void bulk_sync_execute_waves(BulkSyncExecute const& bulk_sync_execute,
            Executor&& exec, F& f, Graph const& graph, Ts&... ts)
        {
            using job_range = std::pair<std::uint32_t, std::uint32_t>;

            auto run = graph.start();

            std::vector<std::uint32_t> wave;
            auto const append = [](std::vector<std::uint32_t>& jobs,
                                    std::uint32_t first, std::uint32_t last) {
                auto const range = std::views::iota(first, last);
                jobs.insert(jobs.end(), range.begin(), range.end());
            };
            run.ready([&](std::uint32_t first, std::uint32_t last) {
                append(wave, first, last);
            });

            // the jobs each job of a wave released, kept from wave to wave
            std::vector<std::vector<job_range>> released;
            std::vector<std::uint32_t> next;
            while (!wave.empty())
            {
                if (released.size() < wave.size())
                {
                    released.resize(wave.size());
                }

                bulk_sync_execute(
                    exec,
                    [&](std::size_t const i, auto&&... args) {
                        HPX_INVOKE(f, wave[i], args...);
                        run.finish(wave[i],
                            [&released, i](
                                std::uint32_t first, std::uint32_t last) {
                                released[i].emplace_back(first, last);
                            });
                    },
                    wave.size(), ts...);

                next.clear();
                for (std::size_t i = 0; i != wave.size(); ++i)
                {
                    for (auto const& [first, last] : released[i])
                    {
                        append(next, first, last);
                    }
                    released[i].clear();
                }
                wave.swap(next);
            }
        }
    }    // namespace detail

    /// Bulk form of synchronous execution agent creation for jobs that wait
    /// for other jobs.
    ///
    /// This synchronously invokes f(j, ts...) once for each job j of the
    /// given graph, each after the jobs it waits for have finished: for a
    /// static_job_graph, after all jobs of the nodes its node depends on.
    /// The jobs that don't wait for each other run in parallel, as the
    /// executor runs the elements of a bulk operation. All exceptions thrown
    /// by invocations of f are reported as for bulk_sync_execute. After an
    /// exception, the jobs that have not started may not run.
    ///
    /// The graph must not be changed while the operation runs.
    ///
    /// \param exec  [in] The executor object to use for scheduling of the
    ///              function \a f.
    /// \param f     [in] The function which will be invoked for each job.
    /// \param graph [in] The graph of the jobs, a job_graph, for instance a
    ///              finished dependency_graph.
    /// \param ts    [in] Additional arguments to use to invoke \a f.
    ///
    /// \note This calls exec.bulk_sync_execute_dependent(f, graph, ts...) if
    ///       it exists for the graph's type. Otherwise it runs a
    ///       static_job_graph level by level, each level with
    ///       bulk_sync_execute(exec, f, jobs, ts...), and any other job_graph
    ///       in waves: each wave with one bulk_sync_execute over the jobs
    ///       that the jobs of the wave before released.
    ///
    HPX_CXX_CORE_EXPORT inline constexpr struct
        bulk_sync_execute_dependent_t final
    {
        // Primary: forward to member function if available
        template <typename Executor, typename F,
            hpx::execution::experimental::job_graph Graph, typename... Ts>
            requires(detail::has_bulk_sync_execute_dependent_member<Executor, F,
                Graph, Ts...>)
        HPX_FORCEINLINE void operator()(
            Executor&& exec, F&& f, Graph const& graph, Ts&&... ts) const
        {
            if constexpr (hpx::execution::experimental::static_job_graph<Graph>)
            {
                HPX_ASSERT(graph.finished());
            }
            HPX_FORWARD(Executor, exec)
                .bulk_sync_execute_dependent(
                    HPX_FORWARD(F, f), graph, HPX_FORWARD(Ts, ts)...);
        }

        // Fallback for static graphs: run the levels of the graph one after
        // the other
        template <executor_any Executor, typename F,
            hpx::execution::experimental::static_job_graph Graph,
            typename... Ts>
            requires(!detail::has_bulk_sync_execute_dependent_member<Executor,
                F, Graph, Ts...>)
        void operator()(
            Executor&& exec, F&& f, Graph const& graph, Ts&&... ts) const
        {
            HPX_ASSERT(graph.finished());
            hpx::execution::experimental::level_order<Graph> const order(graph);
            for (std::uint32_t level = 0; level != order.levels(); ++level)
            {
                bulk_sync_execute(exec, f, order.jobs_of_level(level), ts...);
            }
        }

        // Fallback for any other graph: run it in waves
        template <executor_any Executor, typename F,
            hpx::execution::experimental::job_graph Graph, typename... Ts>
            requires(!detail::has_bulk_sync_execute_dependent_member<Executor,
                         F, Graph, Ts...> &&
                !hpx::execution::experimental::static_job_graph<Graph>)
        void operator()(
            Executor&& exec, F&& f, Graph const& graph, Ts&&... ts) const
        {
            detail::bulk_sync_execute_waves(
                bulk_sync_execute, exec, f, graph, ts...);
        }
    } bulk_sync_execute_dependent{};

    /// Bulk form of asynchronous execution agent creation for jobs that wait
    /// for other jobs.
    ///
    /// This asynchronously invokes f(j, ts...) once for each job j of the
    /// given graph, as bulk_sync_execute_dependent does. All exceptions
    /// thrown by invocations of f are reported through the returned future.
    ///
    /// The graph must not be changed or destroyed before the returned
    /// future has become ready.
    ///
    /// \param exec  [in] The executor object to use for scheduling of the
    ///              function \a f.
    /// \param f     [in] The function which will be invoked for each job.
    /// \param graph [in] The graph of the jobs, a job_graph, for instance a
    ///              finished dependency_graph.
    /// \param ts    [in] Additional arguments to use to invoke \a f.
    ///
    /// \returns The future returned by the executor: by
    ///          exec.bulk_async_execute_dependent(f, graph, ts...) if it
    ///          exists, otherwise by async_execute.
    ///
    /// \note This calls exec.bulk_async_execute_dependent(f, graph, ts...)
    ///       if it exists for the graph's type; otherwise it runs
    ///       bulk_sync_execute_dependent on the executor with async_execute.
    ///
    HPX_CXX_CORE_EXPORT inline constexpr struct
        bulk_async_execute_dependent_t final
    {
        // Primary: forward to member function if available
        template <typename Executor, typename F,
            hpx::execution::experimental::job_graph Graph, typename... Ts>
            requires(detail::has_bulk_async_execute_dependent_member<Executor,
                F, Graph, Ts...>)
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Graph const& graph, Ts&&... ts) const
        {
            if constexpr (hpx::execution::experimental::static_job_graph<Graph>)
            {
                HPX_ASSERT(graph.finished());
            }
            return HPX_FORWARD(Executor, exec)
                .bulk_async_execute_dependent(
                    HPX_FORWARD(F, f), graph, HPX_FORWARD(Ts, ts)...);
        }

        // Fallback: run the synchronous form asynchronously
        template <executor_any Executor, typename F,
            hpx::execution::experimental::job_graph Graph, typename... Ts>
            requires(!detail::has_bulk_async_execute_dependent_member<Executor,
                F, Graph, Ts...>)
        decltype(auto) operator()(
            Executor&& exec, F&& f, Graph const& graph, Ts&&... ts) const
        {
            if constexpr (hpx::execution::experimental::static_job_graph<Graph>)
            {
                HPX_ASSERT(graph.finished());
            }
            return async_execute(
                exec,
                [exec, f = HPX_FORWARD(F, f), &graph](auto&&... args) mutable {
                    bulk_sync_execute_dependent(exec, f, graph, args...);
                },
                HPX_FORWARD(Ts, ts)...);
        }
    } bulk_async_execute_dependent{};

    /// Asynchronously invoke the given set of nullary functions, each on its
    /// own execution agent
    ///
    /// This creates a group of function invocations whose ordering is given by
    /// the execution_category associated with the executor.
    ///
    /// All exceptions thrown by invocations of the functions are reported in a
    /// manner consistent with parallel algorithm execution through the returned
    /// future.
    ///
    /// \param exec  [in] The executor object to use for scheduling of the
    ///              functions \a fs.
    /// \param fs    [in] The functions which will be scheduled using the
    ///              given executor.
    ///
    /// \returns The return type of \a executor_type::async_invoke if defined by
    ///          \a executor_type. Otherwise, a future<void>
    ///          representing finishing the execution of all functions \a fs.
    ///
    /// \note This calls exec.async_invoke(fs...) if it exists; otherwise it
    ///       executes async_execute(fs) for each fs.
    ///
    HPX_CXX_CORE_EXPORT inline constexpr struct async_invoke_t final
    {
        // Primary: forward to member function if available
        template <typename Executor, typename F, typename... Fs>
            requires(detail::has_async_invoke_member<Executor, F, Fs...>)
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Fs&&... fs) const
        {
            return HPX_FORWARD(Executor, exec)
                .async_invoke(HPX_FORWARD(F, f), HPX_FORWARD(Fs, fs)...);
        }

        // Deprecated: ADL tag_invoke backwards compatibility
        template <typename Executor, typename F, typename... Fs>
            requires(!detail::has_async_invoke_member<Executor, F, Fs...> &&
                hpx::functional::is_tag_invocable_v<async_invoke_t, Executor &&,
                    F &&, Fs && ...>)
        HPX_DEPRECATED_V(2, 0,
            "tag_invoke overloads for async_invoke are deprecated. "
            "Define an .async_invoke() member function instead.")
        HPX_FORCEINLINE decltype(auto)
        operator()(Executor&& exec, F&& f, Fs&&... fs) const
        {
            return hpx::functional::tag_invoke_ns::tag_invoke(async_invoke_t{},
                HPX_FORWARD(Executor, exec), HPX_FORWARD(F, f),
                HPX_FORWARD(Fs, fs)...);
        }

        // Fallback: use fn_helper
        template <executor_any Executor, typename F, typename... Fs>
            requires(!detail::has_async_invoke_member<Executor, F, Fs...> &&
                !hpx::functional::is_tag_invocable_v<async_invoke_t,
                    Executor &&, F &&, Fs && ...> &&
                std::invocable<F> && (std::invocable<Fs> && ...))
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Fs&&... fs) const
        {
            return detail::async_invoke_fn_helper<std::decay_t<Executor>>::call(
                HPX_FORWARD(Executor, exec), HPX_FORWARD(F, f),
                HPX_FORWARD(Fs, fs)...);
        }
    } async_invoke{};

    /// Synchronously invoke the given set of nullary functions, each on its own
    /// execution agent
    ///
    /// This creates a group of function invocations whose ordering is given by
    /// the execution_category associated with the executor.
    ///
    /// All exceptions thrown by invocations of the functions are reported in a
    /// manner consistent with parallel algorithm execution through the returned
    /// future.
    ///
    /// \param exec  [in] The executor object to use for scheduling of the
    ///              functions \a fs.
    /// \param fs    [in] The functions which will be scheduled using the
    ///              given executor.
    ///
    /// \returns The return type of \a executor_type::async_invoke if defined by
    ///          \a executor_type.
    ///
    /// \note This calls exec.sync_invoke(fs...) if it exists; otherwise it
    ///       executes sync_execute(fs) for each fs.
    ///
    HPX_CXX_CORE_EXPORT inline constexpr struct sync_invoke_t final
    {
        // Primary: forward to member function if available
        template <typename Executor, typename F, typename... Fs>
            requires(detail::has_sync_invoke_member<Executor, F, Fs...>)
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Fs&&... fs) const
        {
            return HPX_FORWARD(Executor, exec)
                .sync_invoke(HPX_FORWARD(F, f), HPX_FORWARD(Fs, fs)...);
        }

        // Deprecated: ADL tag_invoke backwards compatibility
        template <typename Executor, typename F, typename... Fs>
            requires(!detail::has_sync_invoke_member<Executor, F, Fs...> &&
                hpx::functional::is_tag_invocable_v<sync_invoke_t, Executor &&,
                    F &&, Fs && ...>)
        HPX_DEPRECATED_V(2, 0,
            "tag_invoke overloads for sync_invoke are deprecated. "
            "Define a .sync_invoke() member function instead.")
        HPX_FORCEINLINE decltype(auto)
        operator()(Executor&& exec, F&& f, Fs&&... fs) const
        {
            return hpx::functional::tag_invoke_ns::tag_invoke(sync_invoke_t{},
                HPX_FORWARD(Executor, exec), HPX_FORWARD(F, f),
                HPX_FORWARD(Fs, fs)...);
        }

        // Fallback: use fn_helper
        template <executor_any Executor, typename F, typename... Fs>
            requires(!detail::has_sync_invoke_member<Executor, F, Fs...> &&
                !hpx::functional::is_tag_invocable_v<sync_invoke_t, Executor &&,
                    F &&, Fs && ...> &&
                std::invocable<F> && (std::invocable<Fs> && ...))
        HPX_FORCEINLINE decltype(auto) operator()(
            Executor&& exec, F&& f, Fs&&... fs) const
        {
            return detail::sync_invoke_fn_helper<std::decay_t<Executor>>::call(
                HPX_FORWARD(Executor, exec), HPX_FORWARD(F, f),
                HPX_FORWARD(Fs, fs)...);
        }
    } sync_invoke{};
}    // namespace hpx::parallel::execution
