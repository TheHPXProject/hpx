//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \page hpx::simd_safe
/// \headerfile hpx/functional.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/functional/traits/is_simd_safe.hpp>
#include <hpx/modules/tag_invoke.hpp>
#include <hpx/modules/thread_support.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <utility>
#endif

namespace hpx {

    ///////////////////////////////////////////////////////////////////////////
    /// A function that can be called with packs of values (see simd_safe). The
    /// mark is the type, so the wrapper adds no storage.
    HPX_CXX_CORE_EXPORT template <typename F>
    struct simd_safe_function
    {
        F f;

        // constrained, so that the wrapper is invocable exactly as f is
        // (callers detect which arguments f takes)
        template <typename... Ts>
            requires(hpx::is_invocable_v<F&, Ts...>)
        HPX_HOST_DEVICE constexpr decltype(auto) operator()(Ts&&... ts)
        {
            return HPX_INVOKE(f, HPX_FORWARD(Ts, ts)...);
        }

        template <typename... Ts>
            requires(hpx::is_invocable_v<F const&, Ts...>)
        HPX_HOST_DEVICE constexpr decltype(auto) operator()(Ts&&... ts) const
        {
            return HPX_INVOKE(f, HPX_FORWARD(Ts, ts)...);
        }
    };

    /// \brief Returns a function that the algorithms may call with packs of
    ///        values in place of single values, whatever execution policy they
    ///        were given.
    ///
    /// Marking \a f promises that
    ///
    /// - it can be called with packs of the types it is called with, and each
    ///   lane of the result is what the call with that lane's values gives,
    /// - its result doesn't depend on how often or in which order it is called.
    ///
    /// An exception thrown by \a f terminates the program if the algorithm
    /// calls it with packs, as it does for the unsequenced policies: it can't
    /// be told which of the values has caused it. This depends on the types
    /// the algorithm is called with, not on whether a particular call had a
    /// pack. If the algorithm calls \a f with single values only, the exception
    /// is reported as the execution policy says. A function that has to report
    /// errors by throwing shouldn't be marked.
    ///
    /// The operations HPX knows, as std::plus<>, don't need the mark (see
    /// hpx::traits::is_simd_safe).
    ///
    /// Whether the mark has an effect is up to the algorithm, which may call
    /// the function with single values as well.
    ///
    /// The mark combines with nano_task, timed_task, with_stack_size,
    /// annotated_function and the other annotations of a function in any
    /// order: what was given to \a f is kept, and a function annotated later
    /// keeps the mark.
    ///
    /// A call with values of builtin types is taken to run for about a
    /// nanosecond (a nano task) if nothing gives \a f a task size or a run
    /// time. Parallel algorithms choose the number of cores by it. Give a
    /// function that runs longer its size or its run time, for instance with
    /// small_task or timed_task.
    ///
    /// \param f Function to mark
    HPX_CXX_CORE_EXPORT template <typename F>
    HPX_HOST_DEVICE constexpr simd_safe_function<std::decay_t<F>> simd_safe(
        F&& f)
    {
        return {HPX_FORWARD(F, f)};
    }
}    // namespace hpx

///////////////////////////////////////////////////////////////////////////////
// Everything HPX knows about the function holds for the marked function: what
// it does, its task size, run time, stack size, address and annotation.
template <typename F>
struct hpx::traits::wrapped_function_traits<hpx::simd_safe_function<F>>
{
    using type = F;

    [[nodiscard]] static constexpr type const& unwrap(
        hpx::simd_safe_function<F> const& f) noexcept
    {
        return f.f;
    }
};

// The size of a call is nano if nothing else is known, as for the builtin
// operations: most functions that work on packs are a few of those. A size
// given to the function inside, which can be known at run time only, or to a
// wrapper around the marked function wins. value is therefore the size known
// from the type of the function inside.
template <typename F, typename... Args>
    requires(sizeof...(Args) != 0 &&
        (hpx::traits::detail::builtin_operand<Args> && ...))
struct hpx::traits::get_task_size_for<hpx::simd_safe_function<F>, Args...>
{
    static constexpr threads::task_size value =
        get_task_size_for<F, Args...>::value;

    [[nodiscard]] static constexpr threads::task_size call(
        hpx::simd_safe_function<F> const& f) noexcept
    {
        threads::task_size const size =
            get_task_size_for<F, Args...>::call(f.f);
        return size != threads::task_size::unknown ? size :
                                                     threads::task_size::nano;
    }
};

template <typename F, typename T>
struct hpx::traits::is_simd_safe<hpx::simd_safe_function<F>, T> : std::true_type
{
};
