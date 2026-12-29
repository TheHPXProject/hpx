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
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>
#include <hpx/parallel/util/detail/transfer_task_size.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <ratio>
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

    // The value of Ratio, a std::ratio.
    HPX_CXX_CORE_EXPORT template <typename Ratio>
    inline constexpr float ratio_value =
        static_cast<float>(Ratio::num) / static_cast<float>(Ratio::den);

    // time times Ratio, a std::ratio, rounded down to a picosecond.
    HPX_CXX_CORE_EXPORT template <typename Ratio>
    [[nodiscard]] constexpr hpx::chrono::picoseconds scaled_time(
        hpx::chrono::picoseconds const time) noexcept
    {
        return time / Ratio::den * Ratio::num +
            time % Ratio::den * Ratio::num / Ratio::den;
    }

    // The size of an iteration that dereferences the iterators its, calls f
    // with arguments of the types Args and, unless OutIter is void, writes
    // the result to an element of OutIter, as task_size_of_iteration
    // describes. A builtin arithmetic operation or comparison on builtin
    // elements (see traits::is_memory_bound_builtin_operation) costs about
    // what its bytes cost to read and write: the iteration gets the run time
    // of the elements of its and of the element it writes (see
    // memory_task_size), times Factor (a std::ratio): what an iteration of
    // the algorithm takes over the time of those bytes on one core (measured
    // with libs/core/algorithms/tests/performance/task_size_single_loop.cpp,
    // --per_element), more than 1 for an algorithm whose work for an element
    // depends on the result of the operation. Factor may also be an
    // operation count (iteration_factors::operations): the iteration then
    // takes the longer of its bytes and its operations, and an operation that
    // gives its own time (hpx::timed_task) is called the counted number of
    // times. The iteration keeps what each core costs a loop that calls f
    // (see task_size_and_time::core_cost).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename OutIter,
        typename Factor, typename... Args, typename F, typename... Iters>
    [[nodiscard]] hpx::threads::task_size_and_time task_size_of_iteration_with(
        F const& f, Iters const&... its) noexcept
    {
        hpx::threads::task_size_and_time const call =
            task_size_of_call<ExPolicy, Args...>(f);
        hpx::threads::task_size size = call.size;
        ((size = hpx::threads::combined_task_size(size,
              hpx::traits::iterator_dereference_task_size<Iters>::call(its))),
            ...);
        if (size == call.size && call.time.count() > 0)
        {
            // an operation that gives its own time, and maybe what that
            // follows from: an operation count calls it Calls times per
            // iteration
            hpx::threads::task_size_and_time iteration = call;
            if constexpr (iteration_factors::is_operation_count_v<Factor>)
            {
                using calls = typename Factor::calls;
                iteration.time = scaled_time<calls>(call.time);
                iteration.operations = scaled_time<calls>(call.operations);
                iteration.bytes = call.bytes * calls::num / calls::den;
                iteration.size =
                    hpx::threads::task_size_of_duration(iteration.time);
            }
            return iteration;
        }

        hpx::threads::task_size_and_time iteration;
        iteration.size = size;
        iteration.core_cost = call.core_cost;
        if (size != call.size)
        {
            return iteration;
        }

        if constexpr (hpx::traits::is_memory_bound_builtin_operation<
                          std::decay_t<F>>::value &&
            sizeof...(Iters) != 0 &&
            ((task_size_element_bytes<Iters> != 0) && ...) &&
            (std::is_void_v<OutIter> || task_size_element_bytes<OutIter> != 0))
        {
            if (size != hpx::threads::task_size::unknown)
            {
                constexpr std::size_t bytes =
                    (task_size_element_bytes<Iters> + ...) +
                    task_size_element_bytes<OutIter>;
                // the bytes times their factor, and for an operation count
                // the time of the operations: the calls of the operation,
                // each the time of its size times that of the elements' kind
                auto result = util::detail::iteration_memory_task_size(bytes,
                    ratio_value<iteration_factors::bytes_factor_t<Factor>>);
                if constexpr (iteration_factors::is_operation_count_v<Factor>)
                {
                    result.operations =
                        scaled_time<typename Factor::template iteration_time<
                            std::iter_value_t<Iters>...>>(
                            hpx::threads::task_size_duration(size));
                    if (result.operations > result.time)
                    {
                        result.time = result.operations;
                        result.size =
                            hpx::threads::task_size_of_duration(result.time);
                    }
                }
                result.core_cost = call.core_cost;
                return result;
            }
        }
        return iteration;
    }

    // The factor of an iteration of the loop the parts of a parallel
    // algorithm run: Tag is the dispatch point the algorithm calls for its
    // parts (sequential_find_t<policy_kind_t<ExPolicy>>, for instance), Args
    // the types the choice of the loop depends on. Without a specialization
    // the parts run the algorithm's own loop, whose factor the algorithm has.
    // Another implementation of the dispatch point, taken for some of these
    // types, specializes this for them with its own factor (a member type
    // factor), next to its overload of the dispatch point and under the same
    // condition, so that the factor describes the loop that runs. Only
    // implementations whose factor differs from the algorithm's need to
    // specialize it.
    HPX_CXX_CORE_EXPORT template <typename Tag, typename... Args>
    struct parts_iteration_factor
    {
    };

    // The size of an iteration as task_size_of_iteration_with gives it, with
    // the factor of the loop the parts run (Parts, a parts_iteration_factor)
    // where it has one, else with Factor, the algorithm's factor.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename OutIter,
        typename Factor, typename Parts, typename... Args, typename F,
        typename... Iters>
    [[nodiscard]] hpx::threads::task_size_and_time task_size_of_parts_iteration(
        F const& f, Iters const&... its) noexcept
    {
        if constexpr (requires { typename Parts::factor; })
        {
            return task_size_of_iteration_with<ExPolicy, OutIter,
                typename Parts::factor, Args...>(f, its...);
        }
        else
        {
            return task_size_of_iteration_with<ExPolicy, OutIter, Factor,
                Args...>(f, its...);
        }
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

    // The size of an iteration that calls f once per element.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename OutIter,
        typename... Args, typename F, typename... Iters>
    [[nodiscard]] hpx::threads::task_size_and_time
    task_size_of_iteration_writing(F const& f, Iters const&... its) noexcept
    {
        return task_size_of_iteration_with<ExPolicy, OutIter,
            iteration_factors::memory_bound, Args...>(f, its...);
    }

    // The size of an iteration as task_size_of_iteration_into gives it, with
    // the factor Factor (see task_size_of_iteration_with).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename OutIter,
        typename Factor, typename... Args, typename F, typename Iter>
    [[nodiscard]] hpx::threads::task_size_and_time
    task_size_of_iteration_into_with(F const& f, OutIter const& dest,
        Iter const& first, bool const has_elements) noexcept
    {
        auto size =
            task_size_of_iteration_with<ExPolicy, OutIter, Factor, Args...>(
                f, first);
        if (task_size_writes_input(dest, first, has_elements))
        {
            size = task_size_in_place<OutIter>(size);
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
        F const& f, OutIter const& dest, Iter const& first,
        bool const has_elements) noexcept
    {
        return task_size_of_iteration_into_with<ExPolicy, OutIter,
            iteration_factors::memory_bound, Args...>(
            f, dest, first, has_elements);
    }

    // The size of an iteration that reads an element of dest, calls f with
    // arguments of the types Args and writes the result back to that
    // element: it moves the element's bytes twice and touches them once.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args,
        typename F, typename OutIter>
    [[nodiscard]] hpx::threads::task_size_and_time
    task_size_of_iteration_updating(F const& f, OutIter const& dest) noexcept
    {
        return task_size_in_place<OutIter>(
            task_size_of_iteration_writing<ExPolicy, OutIter, Args...>(
                f, dest));
    }

    // The size of an iteration that dereferences the iterators its and calls
    // f with arguments of the types Args, to be read before f is moved into
    // the function that calls it. Dereferencing an iterator that computes
    // its element can take any amount of time, which makes the size of the
    // iteration unknown (see traits::iterator_dereference_task_size).
    //
    // Dereferencing an iterator that refers to an existing element takes no
    // longer than the smallest size: an iteration whose size is still that
    // of f keeps the run time of f.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args,
        typename F, typename... Iters>
    [[nodiscard]] hpx::threads::task_size_and_time task_size_of_iteration(
        F const& f, Iters const&... its) noexcept
    {
        return task_size_of_iteration_writing<ExPolicy, void, Args...>(
            f, its...);
    }
}    // namespace hpx::parallel::detail
