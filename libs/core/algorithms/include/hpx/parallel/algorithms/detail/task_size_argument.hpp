//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>
#include <hpx/parallel/util/detail/transfer_task_size.hpp>

#include <chrono>
#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <type_traits>
#endif

namespace hpx::parallel::detail {

    // The type of an argument whose size is not known, for an element that
    // is passed through a projection, which may do any amount of work (see
    // traits::get_task_size_for).
    HPX_CXX_CORE_EXPORT struct unknown_task_size_argument
    {
    };

    // The type of the argument an algorithm calls its function with for an
    // element of Iter that is passed through the projection Proj.
    HPX_CXX_CORE_EXPORT template <typename Iter, typename Proj = hpx::identity>
    using task_size_argument_t =
        std::conditional_t<std::is_same_v<std::decay_t<Proj>, hpx::identity>,
            std::iter_reference_t<Iter>, unknown_task_size_argument>;

    // The same for an algorithm that calls its function with an Arg instead of
    // what Iter refers to, for instance with a copy of the element, which
    // isn't const even if the element is.
    HPX_CXX_CORE_EXPORT template <typename Arg, typename Proj = hpx::identity>
    using task_size_argument_as_t =
        std::conditional_t<std::is_same_v<std::decay_t<Proj>, hpx::identity>,
            Arg, unknown_task_size_argument>;

    // Whether an algorithm run with ExPolicy calls an F with arguments of the
    // types Args, so that its timing can be looked up for them (see
    // traits::get_task_timing_for): not if an element is passed through a
    // projection, whose result has no type here, and not if the algorithm may
    // call F with vector packs instead, as the vectorizing policies do for
    // every function and the kernels of the other policies for one that is
    // simd_safe.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename F,
        typename... Args>
    inline constexpr bool is_called_with_arguments_v =
        !hpx::is_vectorpack_execution_policy_v<ExPolicy> &&
        !(std::is_same_v<std::decay_t<Args>, unknown_task_size_argument> ||
            ...) &&
        (sizeof...(Args) == 0 ||
            !(hpx::traits::is_simd_safe_v<F, std::decay_t<Args>> && ...));

    // The size of a call of f with arguments of the types Args in an algorithm
    // run with ExPolicy, with its run time if f gives one (see
    // hpx::timed_task), to be read before f is moved into the function that
    // calls it.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args,
        typename F>
    [[nodiscard]] constexpr hpx::threads::task_size_and_time task_size_of_call(
        F const& f) noexcept
    {
        static_assert(hpx::is_execution_policy_v<ExPolicy>,
            "the first type has to be that of the execution policy");

        if constexpr (is_called_with_arguments_v<ExPolicy, F, Args...>)
        {
            return hpx::traits::get_task_timing_for<F, Args...>::call(f);
        }
        else
        {
            return hpx::traits::detail::task_timing_of<F, Args...>(f);
        }
    }

    // The bytes of an element of Iter, 0 if it isn't of a builtin type or
    // if Iter is void (no element written). A class template, so that
    // std::iter_value_t is named only for the iterators it is defined for.
    HPX_CXX_CORE_EXPORT template <typename Iter, typename Enable = void>
    struct task_size_element_bytes_of : std::integral_constant<std::size_t, 0>
    {
    };

    template <typename Iter>
        requires(!std::is_void_v<Iter> &&
            requires { typename std::iter_value_t<Iter>; } &&
            hpx::traits::detail::builtin_operand<std::iter_value_t<Iter>>)
    struct task_size_element_bytes_of<Iter>
      : std::integral_constant<std::size_t, sizeof(std::iter_value_t<Iter>)>
    {
    };

    HPX_CXX_CORE_EXPORT template <typename Iter>
    inline constexpr std::size_t task_size_element_bytes =
        task_size_element_bytes_of<Iter>::value;

    // The size of an iteration whose cost gives its time (see
    // iteration_cost::time), core_cost what each core costs it otherwise.
    HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr hpx::threads::task_size_and_time
    task_size_of_cost(iteration_factors::iteration_cost const& cost,
        std::chrono::nanoseconds const core_cost) noexcept
    {
        hpx::threads::task_size_and_time iteration{
            hpx::threads::task_size_of_duration(cost.time), cost.time};
        iteration.core_cost = core_cost + cost.core_cost;
        return iteration;
    }

    // The size of an iteration in a loop with the cost cost, for loops whose
    // size follows from what they do with their elements (see
    // transfer_task_size.hpp): the time the cost gives if there is one, size
    // otherwise. The other factors of the cost have no effect on such loops.
    HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr hpx::threads::task_size_and_time
    task_size_with_cost(iteration_factors::iteration_cost const& cost,
        hpx::threads::task_size_and_time size) noexcept
    {
        if (cost.time.count() > 0)
        {
            return task_size_of_cost(cost, size.core_cost);
        }
        size.core_cost += cost.core_cost;
        return size;
    }

    // The size of an iteration that makes count() calls of the size call, in a
    // loop with the cost cost: the time the cost gives if there is one. The
    // calls don't change an unknown or large size; count, which may have to
    // walk a range, is called only where its result matters.
    HPX_CXX_CORE_EXPORT template <typename Count>
    [[nodiscard]] constexpr hpx::threads::task_size_and_time task_size_of_calls(
        iteration_factors::iteration_cost const& cost,
        hpx::threads::task_size call, Count const& count)
    {
        if (cost.time.count() <= 0 &&
            call != hpx::threads::task_size::unknown &&
            call != hpx::threads::task_size::large)
        {
            call = hpx::threads::bulk_task_size(call, count());
        }
        return task_size_with_cost(cost, {call});
    }

    // The size of an iteration that does nothing but call f with arguments of
    // the types Args, in a loop with the cost cost: that of the call, whose
    // bytes and operations are f's own, unless the cost gives the time.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args,
        typename F>
    [[nodiscard]] constexpr hpx::threads::task_size_and_time task_size_of_call(
        iteration_factors::iteration_cost const& cost, F const& f) noexcept
    {
        return task_size_with_cost(
            cost, task_size_of_call<ExPolicy, Args...>(f));
    }

    // The size of an iteration that dereferences the iterators its, calls f
    // with arguments of the types Args and, unless OutIter is void, writes
    // the result to an element of OutIter, in a loop with the cost cost (see
    // parts_iteration_cost).
    //
    // Dereferencing an iterator that computes its element can take any amount
    // of time, which makes the size of the iteration unknown (see
    // traits::iterator_dereference_task_size). Dereferencing one that refers
    // to an existing element takes no longer than the smallest size: an
    // iteration whose size is still that of f keeps the run time of f, times
    // the calls of f if the cost counts them.
    //
    // A builtin arithmetic operation or comparison on builtin elements (see
    // traits::is_memory_bound_builtin_operation) costs about what its bytes
    // cost to read and write: the iteration gets the run time of the elements
    // of its and of the element it writes (see memory_task_size), times the
    // cost's factor, or that of its operations if they take longer. The
    // iteration keeps what each core costs a loop that calls f (see
    // task_size_and_time::core_cost), and adds what it costs the loop.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename OutIter,
        typename... Args, typename F, typename... Iters>
    [[nodiscard]] hpx::threads::task_size_and_time
    task_size_of_iteration_writing(
        iteration_factors::iteration_cost const& cost, F const& f,
        Iters const&... its) noexcept
    {
        hpx::threads::task_size_and_time const call =
            task_size_of_call<ExPolicy, Args...>(f);
        if (cost.time.count() > 0)
        {
            return task_size_of_cost(cost, call.core_cost);
        }

        hpx::threads::task_size size = call.size;
        ((size = hpx::threads::combined_task_size(size,
              hpx::traits::iterator_dereference_task_size<Iters>::call(its))),
            ...);
        bool const has_operations = cost.calls.num != 0;

        hpx::threads::task_size_and_time iteration;
        iteration.size = size;
        if (size == call.size && call.time.count() > 0)
        {
            // an operation that gives its own time, and maybe what that
            // follows from
            iteration = call;
            if (has_operations)
            {
                iteration.time = cost.calls.scale(call.time);
                iteration.operations = cost.calls.scale(call.operations);
                iteration.bytes = call.bytes *
                    static_cast<std::size_t>(cost.calls.num) /
                    static_cast<std::size_t>(cost.calls.den);
                iteration.size =
                    hpx::threads::task_size_of_duration(iteration.time);
            }
        }
        else if constexpr (hpx::traits::is_memory_bound_builtin_operation<
                               std::decay_t<F>>::value &&
            sizeof...(Iters) != 0 &&
            ((task_size_element_bytes<Iters> != 0) && ...) &&
            (std::is_void_v<OutIter> || task_size_element_bytes<OutIter> != 0))
        {
            if (size == call.size && size != hpx::threads::task_size::unknown)
            {
                constexpr std::size_t bytes =
                    (task_size_element_bytes<Iters> + ...) +
                    task_size_element_bytes<OutIter>;
                iteration = util::detail::iteration_memory_task_size(
                    bytes, cost.bytes_factor.value());
                if (has_operations)
                {
                    constexpr bool is_float =
                        (std::is_floating_point_v<std::iter_value_t<Iters>> ||
                            ...);
                    auto const& call_time =
                        is_float ? cost.float_time : cost.integer_time;
                    iteration_factors::ratio const operations_time{
                        cost.calls.num * call_time.num,
                        cost.calls.den * call_time.den};
                    iteration.operations = operations_time.scale(
                        hpx::threads::task_size_duration(size));
                    if (iteration.operations > iteration.time)
                    {
                        iteration.time = iteration.operations;
                        iteration.size =
                            hpx::threads::task_size_of_duration(iteration.time);
                    }
                }
            }
        }
        iteration.core_cost = call.core_cost + cost.core_cost;
        return iteration;
    }

    // The size of an iteration that writes no element.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args,
        typename F, typename... Iters>
    [[nodiscard]] hpx::threads::task_size_and_time task_size_of_iteration(
        iteration_factors::iteration_cost const& cost, F const& f,
        Iters const&... its) noexcept
    {
        return task_size_of_iteration_writing<ExPolicy, void, Args...>(
            cost, f, its...);
    }

    // Whether the iterators dest and first refer to the same element, for
    // an algorithm that may write its results over its input (transform
    // into its input). Only contiguous iterators are compared, by the address
    // of their elements: iterators into different containers must not be
    // compared with each other (checked iterators abort), so other iterators
    // are taken to refer to different sequences. has_elements says whether
    // the range starting at first is not empty: the addresses are read only
    // for iterators that refer to an element.
    HPX_CXX_CORE_EXPORT template <typename OutIter, typename Iter>
    [[nodiscard]] constexpr bool task_size_writes_input(OutIter const& dest,
        Iter const& first, bool const has_elements) noexcept
    {
        if constexpr (std::contiguous_iterator<OutIter> &&
            std::contiguous_iterator<Iter>)
        {
            return has_elements &&
                static_cast<void const volatile*>(std::to_address(dest)) ==
                static_cast<void const volatile*>(std::to_address(first));
        }
        else
        {
            return false;
        }
    }

    // The size of an iteration (see task_size_of_iteration_writing) that
    // writes its result to an element of OutIter it also reads: its bytes
    // count that element twice, its footprint once (see
    // task_size_and_time::footprint). A footprint the function gives itself
    // is kept.
    HPX_CXX_CORE_EXPORT template <typename OutIter>
    [[nodiscard]] constexpr hpx::threads::task_size_and_time task_size_in_place(
        hpx::threads::task_size_and_time size) noexcept
    {
        constexpr std::size_t written = task_size_element_bytes<OutIter>;
        if (size.footprint == 0 && written != 0 && size.bytes > written)
        {
            size.footprint = size.bytes - written;
        }
        return size;
    }

    // The size of an iteration that reads an element of first, calls f with
    // arguments of the types Args and writes the result to an element of
    // dest, which may be the same element (an algorithm that writes its
    // results over its input, see task_size_in_place). has_elements says
    // whether the range starting at first is not empty (see
    // task_size_writes_input).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename OutIter,
        typename... Args, typename F, typename Iter>
    [[nodiscard]] hpx::threads::task_size_and_time task_size_of_iteration_into(
        iteration_factors::iteration_cost const& cost, F const& f,
        OutIter const& dest, Iter const& first,
        bool const has_elements) noexcept
    {
        auto size = task_size_of_iteration_writing<ExPolicy, OutIter, Args...>(
            cost, f, first);
        if (task_size_writes_input(dest, first, has_elements))
        {
            size = task_size_in_place<OutIter>(size);
        }
        return size;
    }

    // The size of an iteration that reads an element of dest, calls f with
    // arguments of the types Args and writes the result back to that
    // element: it moves the element's bytes twice and touches them once.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args,
        typename F, typename OutIter>
    [[nodiscard]] hpx::threads::task_size_and_time
    task_size_of_iteration_updating(
        iteration_factors::iteration_cost const& cost, F const& f,
        OutIter const& dest) noexcept
    {
        return task_size_in_place<OutIter>(
            task_size_of_iteration_writing<ExPolicy, OutIter, Args...>(
                cost, f, dest));
    }
}    // namespace hpx::parallel::detail
