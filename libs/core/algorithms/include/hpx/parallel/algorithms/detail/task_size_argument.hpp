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
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>
#include <hpx/parallel/util/detail/transfer_task_size.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <chrono>
#include <cstdint>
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
    // call F with several elements at once, as some policies do for every
    // function (see element_wise_policy) and the others may do for one that is
    // simd_safe.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename F,
        typename... Args>
    inline constexpr bool is_called_with_arguments_v =
        is_element_wise_policy_v<ExPolicy> &&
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

    // The size of an iteration that does count() times what call is the size of
    // (see task_size_of_iteration), in a loop with the cost cost: the time the
    // cost gives if there is one, else that of the calls if the function gives
    // its own (see hpx::timed_task). The calls don't change an unknown or large
    // size; count, which may have to walk a range, is called only where its
    // result matters.
    HPX_CXX_CORE_EXPORT template <typename Count>
    [[nodiscard]] constexpr hpx::threads::task_size_and_time task_size_of_calls(
        iteration_factors::iteration_cost const& cost,
        hpx::threads::task_size_and_time const& call, Count const& count)
    {
        if (cost.time.count() > 0)
        {
            return call;
        }

        hpx::threads::task_size_and_time iteration{call.size};
        iteration.core_cost = call.core_cost;
        if (call.time.count() > 0 && call.bytes == 0)
        {
            // (at least one call: a time of zero has no size)
            iteration.time = hpx::chrono::detail::saturating_product(call.time,
                (std::max) (static_cast<std::uint64_t>(count()),
                    std::uint64_t(1)));
            iteration.size =
                hpx::threads::task_size_of_duration(iteration.time);
        }
        else if (call.size != hpx::threads::task_size::unknown &&
            call.size != hpx::threads::task_size::large)
        {
            iteration.size = hpx::threads::bulk_task_size(call.size, count());
        }
        return iteration;
    }

    // The size of an iteration that does what count iterations of the given size
    // do, one after the other. An unknown or large size stays as it is.
    HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr hpx::threads::task_size_and_time
    task_size_of_iterations(
        hpx::threads::task_size_and_time size, std::size_t const count) noexcept
    {
        using hpx::chrono::detail::saturating_product;

        if (size.time.count() > 0)
        {
            size.time = saturating_product(size.time, count);
            size.operations = saturating_product(size.operations, count);
            size.bytes *= count;
            size.footprint *= count;
            size.size = hpx::threads::task_size_of_duration(size.time);
        }
        else if (size.size != hpx::threads::task_size::unknown &&
            size.size != hpx::threads::task_size::large)
        {
            size.size = hpx::threads::bulk_task_size(size.size, count);
        }
        return size;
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

    // How an iteration accesses an element of an iterator: whether it reads it,
    // whether it writes it, and whether an element read may be the one written
    // as well (see reads). Made by reads, writes and updates, for a single call
    // of task_size_of_iteration: it refers to the iterator.
    HPX_CXX_CORE_EXPORT template <typename Iter, bool Reads, bool Writes>
    struct task_size_access
    {
        using iterator = Iter;

        static constexpr bool is_read = Reads;
        static constexpr bool is_written = Writes;

        // the bytes of the element, 0 if they aren't known
        static constexpr std::size_t element_bytes =
            task_size_element_bytes<Iter>;

        // what the iteration moves
        static constexpr std::size_t moved_bytes =
            (std::size_t(Reads) + std::size_t(Writes)) * element_bytes;

        Iter const& it;
        bool compare_address = false;
    };

    // The iteration reads an element of first, which may be the one it writes
    // (an algorithm that may write its results over its input, such as
    // transform). has_elements says whether the range starting at first is not
    // empty: the addresses are read only for iterators that refer to an
    // element. An iterator given to task_size_of_iteration as it is stands for
    // an element that is read, but not compared with the one written.
    HPX_CXX_CORE_EXPORT template <typename Iter>
    [[nodiscard]] constexpr task_size_access<Iter, true, false> reads(
        Iter const& first, bool const has_elements) noexcept
    {
        return {first, has_elements};
    }

    // The iteration writes an element of dest.
    HPX_CXX_CORE_EXPORT template <typename Iter>
    [[nodiscard]] constexpr task_size_access<Iter, false, true> writes(
        Iter const& dest) noexcept
    {
        return {dest};
    }

    // The iteration reads an element of dest and writes it back.
    HPX_CXX_CORE_EXPORT template <typename Iter>
    [[nodiscard]] constexpr task_size_access<Iter, true, true> updates(
        Iter const& dest) noexcept
    {
        return {dest};
    }

    HPX_CXX_CORE_EXPORT template <typename Iter>
    [[nodiscard]] constexpr task_size_access<Iter, true, false>
    make_task_size_access(Iter const& it) noexcept
    {
        return {it};
    }

    HPX_CXX_CORE_EXPORT template <typename Iter, bool Reads, bool Writes>
    [[nodiscard]] constexpr task_size_access<Iter, Reads, Writes>
    make_task_size_access(
        task_size_access<Iter, Reads, Writes> const& access) noexcept
    {
        return access;
    }

    // Whether the element written is the one read. Only contiguous iterators
    // are compared, by the address of their elements: iterators into different
    // containers must not be compared with each other (checked iterators
    // abort), so other iterators are taken to refer to different sequences.
    HPX_CXX_CORE_EXPORT template <typename Written, typename Read>
    [[nodiscard]] constexpr bool is_task_size_access_in_place(
        [[maybe_unused]] Written const& written,
        [[maybe_unused]] Read const& read) noexcept
    {
        if constexpr (Written::is_written && !Written::is_read &&
            !Read::is_written &&
            std::contiguous_iterator<typename Written::iterator> &&
            std::contiguous_iterator<typename Read::iterator>)
        {
            return read.compare_address &&
                static_cast<void const volatile*>(
                    std::to_address(written.it)) ==
                static_cast<void const volatile*>(std::to_address(read.it));
        }
        else
        {
            return false;
        }
    }

    // How many of the elements an iteration reads are the one that access
    // writes.
    HPX_CXX_CORE_EXPORT template <typename Access, typename... Accesses>
    [[nodiscard]] constexpr std::size_t task_size_reads_in_place(
        Access const& access, Accesses const&... accesses) noexcept
    {
        return std::size_t(Access::is_read && Access::is_written) +
            (std::size_t(is_task_size_access_in_place(access, accesses)) + ... +
                0);
    }

    // See task_size_of_iteration.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args,
        typename F, typename... Accesses>
    [[nodiscard]] hpx::threads::task_size_and_time task_size_of_accesses(
        iteration_factors::iteration_cost const& cost, F const& f,
        Accesses const&... accesses) noexcept
    {
        static_assert((std::size_t(Accesses::is_written) + ... + 0) <= 1,
            "an iteration writes at most one element");

        hpx::threads::task_size_and_time const call =
            task_size_of_call<ExPolicy, Args...>(f);
        if (cost.time.count() > 0)
        {
            return task_size_of_cost(cost, call.core_cost);
        }

        hpx::threads::task_size size = call.size;
        [[maybe_unused]] auto const dereference = [&size](auto const& access) {
            using access_type = std::decay_t<decltype(access)>;
            if constexpr (access_type::is_read)
            {
                size = hpx::threads::combined_task_size(size,
                    hpx::traits::iterator_dereference_task_size<
                        typename access_type::iterator>::call(access.it));
            }
        };
        (dereference(accesses), ...);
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
            (Accesses::is_read || ...) &&
            ((Accesses::element_bytes != 0) && ...))
        {
            if (size == call.size && size != hpx::threads::task_size::unknown)
            {
                iteration = util::detail::iteration_memory_task_size(
                    (Accesses::moved_bytes + ...), cost.bytes_factor.value());
                if (has_operations)
                {
                    constexpr bool is_float =
                        ((Accesses::is_read &&
                             std::is_floating_point_v<std::iter_value_t<
                                 typename Accesses::iterator>>) ||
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

        // an element that is read and written back is moved for each read and
        // for the write and touched once (see task_size_and_time::footprint); a
        // footprint the function gives itself is kept
        constexpr std::size_t written_bytes =
            ((Accesses::is_written ? Accesses::element_bytes : 0) + ... + 0);
        if (written_bytes != 0 && iteration.footprint == 0)
        {
            std::size_t const moved_again = written_bytes *
                (task_size_reads_in_place(accesses, accesses...) + ... + 0);
            if (moved_again != 0 && iteration.bytes > moved_again)
            {
                iteration.footprint = iteration.bytes - moved_again;
            }
        }

        iteration.core_cost = call.core_cost + cost.core_cost;
        return iteration;
    }

    // The size of an iteration that accesses the elements accesses and calls f
    // with arguments of the types Args, in a loop with the cost cost (see
    // parts_iteration_cost). An access is an iterator, whose element is read,
    // or one of reads(first, has_elements), writes(dest) and updates(dest).
    //
    // Dereferencing an iterator that computes its element can take any amount
    // of time, which makes the size of the iteration unknown (see
    // traits::iterator_dereference_task_size). Dereferencing one that refers
    // to an existing element takes no longer than the smallest size: an
    // iteration whose size is still that of f keeps the run time of f, times
    // the calls of f if the cost counts them. The iterators of the elements
    // that are only written don't count here.
    //
    // A builtin arithmetic operation or comparison on builtin elements (see
    // traits::is_memory_bound_builtin_operation) costs about what its bytes
    // cost to read and write: the iteration gets the run time of the elements
    // it accesses (see memory_task_size), times the cost's factor, or that of
    // its operations if they take longer. The iteration keeps what each core
    // costs a loop that calls f (see task_size_and_time::core_cost), and adds
    // what it costs the loop.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args,
        typename F, typename... Accesses>
    [[nodiscard]] hpx::threads::task_size_and_time task_size_of_iteration(
        iteration_factors::iteration_cost const& cost, F const& f,
        Accesses const&... accesses) noexcept
    {
        return task_size_of_accesses<ExPolicy, Args...>(
            cost, f, make_task_size_access(accesses)...);
    }
}    // namespace hpx::parallel::detail
