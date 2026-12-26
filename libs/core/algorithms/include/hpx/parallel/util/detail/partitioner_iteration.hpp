//  Copyright (c) 2016 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/modules/tracing.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <concepts>
#include <type_traits>
#include <utility>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parallel::util::detail {

    // The partitioners collect the results of all chunks in a vector, whose
    // elements are written concurrently by the tasks running the chunks. As
    // std::vector<bool> packs its elements into bits, this would be a data
    // race for chunk results of type bool. Those are passed on as
    // std::uint8_t instead.
    HPX_CXX_CORE_EXPORT template <typename Result>
    using partitioner_result_t =
        std::conditional_t<std::is_same_v<Result, bool>, std::uint8_t, Result>;

    // Hand-crafted function object allowing to replace a more complex
    // bind(hpx::functional::invoke_fused(), f1, _1)
    HPX_CXX_CORE_EXPORT template <typename Result, typename F>
    struct partitioner_iteration
    {
        std::decay_t<F> f_;

        // the number of times a call runs the loop body, from which its task
        // size is derived: the number of loop iterations, or of groups of
        // them for a loop body that handles several elements in the time its
        // task size stands for (see iterations_per_chunk)
        std::size_t iterations_ = 1;

        // Overload for tuple-like types - unpack using index_pack
        template <typename T>
            requires(hpx::traits::is_tuple_like_v<std::decay_t<T>>)
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Result operator()(T&& t)
        {
            using embedded_index_pack_type = hpx::util::make_index_pack<
                hpx::tuple_size<std::decay_t<T>>::value>;

            // NOLINTBEGIN(bugprone-use-after-move)
            if constexpr (std::invocable<F, embedded_index_pack_type, T&&>)
            {
                return HPX_INVOKE_R(
                    Result, f_, embedded_index_pack_type{}, HPX_FORWARD(T, t));
            }
            else
            {
                return (*this)(embedded_index_pack_type{}, HPX_FORWARD(T, t));
            }
            // NOLINTEND(bugprone-use-after-move)
        }

        // Overload for non-tuple types (std::size_t from stdexec bulk)
        template <typename T>
            requires(!hpx::traits::is_tuple_like_v<std::decay_t<T>>)
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Result operator()(T&& t)
        {
            return HPX_INVOKE_R(Result, f_, HPX_FORWARD(T, t));
        }

        template <std::size_t... Is, typename... Ts>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Result operator()(
            hpx::util::index_pack<Is...>, hpx::tuple<Ts...>& t)
        {
            return hpx::util::void_guard<Result>(),
                   HPX_INVOKE(f_, hpx::get<Is>(t)...);
        }

        template <std::size_t... Is, typename... Ts>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Result operator()(
            hpx::util::index_pack<Is...>, hpx::tuple<Ts...> const& t)
        {
            return hpx::util::void_guard<Result>(),
                   HPX_INVOKE(f_, hpx::get<Is>(t)...);
        }

        template <std::size_t... Is, typename... Ts>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr Result operator()(
            hpx::util::index_pack<Is...>, hpx::tuple<Ts...>&& t)
        {
            // NOLINTBEGIN(bugprone-use-after-move)
            return hpx::util::void_guard<Result>(),
                   HPX_INVOKE(f_, hpx::get<Is>(HPX_MOVE(t))...);
            // NOLINTEND(bugprone-use-after-move)
        }

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & f_ & iterations_;
        }
    };

    // The loop iterations of a partitioning are split evenly into the chunks of
    // its shape, each a call of the function. A loop body that handles
    // elements loop iterations in the time its task size stands for (see
    // elements_per_task_size) runs once per group of them.
    HPX_CXX_CORE_EXPORT template <typename Shape>
    [[nodiscard]] constexpr std::size_t iterations_per_chunk(
        std::size_t const count, Shape const& shape,
        std::size_t const elements = 1)
    {
        std::size_t const chunks = hpx::util::size(shape);
        std::size_t const iterations =
            chunks == 0 ? count : (count + chunks - 1) / chunks;
        return elements <= 1 ? iterations :
                               (iterations + elements - 1) / elements;
    }
}    // namespace hpx::parallel::util::detail

// A call of the wrapper runs a chunk of loop iterations, so its size is derived
// from the size of the loop body: from its run time if it gives one (see
// hpx::timed_task), the size the chunk's time falls into, else from the
// number of its calls (see bulk_task_size).
template <typename Result, typename F, hpx::threads::task_size Size>
struct hpx::traits::get_task_size<
    hpx::parallel::util::detail::partitioner_iteration<Result, F>, Size>
  : get_task_size<std::decay_t<F>, Size>
{
    [[nodiscard]] static constexpr threads::task_size call(
        hpx::parallel::util::detail::partitioner_iteration<Result, F> const&
            f) noexcept
    {
        if (auto const time = get_task_time<std::decay_t<F>>::call(f.f_);
            time.count() > 0)
        {
            return threads::task_size_of_duration(
                hpx::chrono::detail::saturating_product(
                    time, static_cast<std::uint64_t>(f.iterations_)));
        }
        threads::task_size const size = threads::bulk_task_size(
            get_task_size<std::decay_t<F>>::call(f.f_), f.iterations_);
        return size == threads::task_size::unknown ? Size : size;
    }
};

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
#include <hpx/modules/functional.hpp>

namespace hpx::traits {

    template <typename Result, typename F>
    struct get_function_address<
        parallel::util::detail::partitioner_iteration<Result, F>>
    {
        [[nodiscard]] static constexpr std::size_t call(
            parallel::util::detail::partitioner_iteration<Result, F> const&
                f) noexcept
        {
            return get_function_address<std::decay_t<F>>::call(f.f_);
        }
    };

    template <typename Result, typename F>
    struct get_function_annotation<
        parallel::util::detail::partitioner_iteration<Result, F>>
    {
        [[nodiscard]] static constexpr char const* call(
            parallel::util::detail::partitioner_iteration<Result, F> const&
                f) noexcept
        {
            return get_function_annotation<std::decay_t<F>>::call(f.f_);
        }
    };

    template <typename Result, typename F>
    struct get_function_annotation_tracing<
        parallel::util::detail::partitioner_iteration<Result, F>>
    {
        [[nodiscard]] static hpx::tracing::annotation_handle call(
            parallel::util::detail::partitioner_iteration<Result, F> const&
                f) noexcept
        {
            return get_function_annotation_tracing<std::decay_t<F>>::call(f.f_);
        }
    };

}    // namespace hpx::traits

#endif
