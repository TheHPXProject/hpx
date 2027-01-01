//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/parallel/algorithms/detail/reduce_deterministic.hpp>
#include <hpx/parallel/algorithms/detail/rfa.hpp>
#include <hpx/parallel/datapar/iteration_factors.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/datapar/reduce.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <array>
#include <bit>
#include <iterator>
#include <limits>
#include <memory>
#include <numeric>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    // The unsigned integer with the size of T.
    template <typename T>
    using datapar_bits_t =
        std::conditional_t<sizeof(T) == sizeof(std::uint64_t), std::uint64_t,
            std::uint32_t>;

    // Whether reduce_deterministic, called with ExPolicy on a range of Iter,
    // adding up values of type T, runs the kernel below: for contiguous ranges
    // of float or double that aren't converted to another type, if the bits of
    // a pack of them can be accessed as a pack of integers.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename T>
    constexpr bool datapar_reduce_deterministic_applies() noexcept
    {
        if constexpr (!hpx::is_unsequenced_execution_policy_v<
                          std::decay_t<ExPolicy>> &&
            datapar_policy_takes_kernel_v<ExPolicy> &&
            (std::is_same_v<T, float> || std::is_same_v<T, double>) )
        {
            using packs = traits::policy_datapar_packs_t<ExPolicy>;
            using backend = typename packs::backend;
            using pack = datapar_reduce_pack_t<Iter, packs>;
            if constexpr (std::is_same_v<std::iter_value_t<Iter>, T> &&
                !std::is_void_v<pack> &&
                datapar_kernel_value_type_v<datapar_bits_t<T>, backend>)
            {
                using bits = traits::datapar_pack_t<packs, datapar_bits_t<T>>;
                if constexpr (traits::is_vector_pack_v<bits>)
                {
                    return traits::vector_pack_size_v<bits> ==
                        traits::vector_pack_size_v<pack> &&
                        sizeof(bits) == sizeof(pack) &&
                        std::is_trivially_copyable_v<bits> &&
                        std::is_trivially_copyable_v<pack>;
                }
            }
        }
        return false;
    }

    // Adds up init and count elements as reproducible_floating_accumulator::
    // add_until does: the result is the same. Each lane of the packs adds up
    // its own elements. The lanes are combined whenever the largest absolute
    // value needs other parts, or before a part has taken more elements than
    // it can hold.
    //
    // Not inlined, for the same reason as datapar_reduce_kernel.
    HPX_CXX_CORE_EXPORT template <typename Pack, typename BitsPack, typename T>
    HPX_HOST_DEVICE HPX_NOINLINE rfa::reproducible_floating_accumulator<T>
    datapar_reduce_deterministic_kernel(
        T const* first, std::size_t const count, T const init)
    {
        using accumulator = rfa::reproducible_floating_accumulator<T>;
        using bits_type = datapar_bits_t<T>;

        constexpr std::size_t fold = accumulator::FOLD;
        constexpr std::size_t lanes = traits::vector_pack_size_v<Pack>;

        // Two sums: a step waits for the one before it for a single addition.
        constexpr std::size_t sums = 2;
        constexpr std::size_t step = sums * lanes;

        // A comparison and a selection wait longer for the ones before them.
        constexpr std::size_t maxima = 4;

        // the steps for which the largest absolute value is found in advance
        constexpr std::size_t block_steps = 32;
        static_assert(block_steps <= accumulator::endurance());

        using parts_type = std::array<Pack, fold>;

        BitsPack const lowest_bit(bits_type(1));
        BitsPack const no_sign(
            static_cast<bits_type>(~bits_type(0) >> bits_type(1)));

        auto const load = [&](std::size_t const i) HPX_LAMBDA_FORCEINLINE {
            return datapar_load_pack<Pack>(first + i);
        };
        auto const set_lowest_bit = [&](Pack const& x) HPX_LAMBDA_FORCEINLINE {
            BitsPack const bits = std::bit_cast<BitsPack>(x) | lowest_bit;
            return std::bit_cast<Pack>(bits);
        };
        auto const abs = [&](Pack const& x) HPX_LAMBDA_FORCEINLINE {
            BitsPack const bits = std::bit_cast<BitsPack>(x) & no_sign;
            return std::bit_cast<Pack>(bits);
        };
        // (NaNs aren't larger than any value, they make the sum NaN)
        auto const larger =
            [](Pack const& a, Pack const& b)
                HPX_LAMBDA_FORCEINLINE { return traits::choose(a < b, b, a); };
        auto const add = [&](parts_type& parts, Pack x) HPX_LAMBDA_FORCEINLINE {
            for (std::size_t i = 0; i != fold - 1; ++i)
            {
                Pack const old = parts[i];
                Pack const sum = old + set_lowest_bit(x);
                x = x + (old - sum);
                parts[i] = sum;
            }
            parts[fold - 1] = parts[fold - 1] + set_lowest_bit(x);
        };

        accumulator result;
        result.zero();
        result += init;

        parts_type parts0;
        parts_type parts1;
        std::size_t added = 0;    // to each lane

        auto const clear_parts = [&] {
            auto const empty = result.empty_parts();
            std::transform(empty.begin(), empty.end(), parts0.begin(),
                [](T const part) { return Pack(part); });
            parts1 = parts0;
            added = 0;
        };
        // Adds the lanes of packs, which hold n elements each. What was added
        // to several lanes is added up without rounding, as long as one part
        // can hold the elements of all of them.
        auto const add_lanes = [&](parts_type packs, std::size_t const n) {
            auto const empty = result.empty_parts();
            auto sum = empty;
            std::size_t held = 0;
            for (std::size_t lane = 0; lane != lanes; ++lane)
            {
                if (held + n > accumulator::endurance())
                {
                    result.add_parts(sum);
                    sum = empty;
                    held = 0;
                }
                for (std::size_t i = 0; i != fold; ++i)
                {
                    sum[i] +=
                        static_cast<T>(traits::get(packs[i], lane)) - empty[i];
                }
                held += n;
            }
            result.add_parts(sum);
        };
        auto const add_parts = [&] {
            if (added == 0)
                return;

            if (sums * added <= accumulator::endurance())
            {
                auto const empty = result.empty_parts();
                parts_type both;
                for (std::size_t i = 0; i != fold; ++i)
                    both[i] = parts0[i] + (parts1[i] - Pack(empty[i]));
                add_lanes(both, sums * added);
            }
            else
            {
                add_lanes(parts0, added);
                add_lanes(parts1, added);
            }
        };
        auto const add_elements = [&](std::size_t const i, std::size_t n) {
            result.add_until(first + i, [&n](T const*) { return n-- == 0; });
        };

        clear_parts();
        std::size_t i = 0;
        while (count - i >= step)
        {
            std::size_t const end =
                i + (std::min) (block_steps, (count - i) / step) * step;

            std::array<Pack, maxima> largest;
            largest.fill(Pack(T(0)));
            std::size_t j = i;
            for (/**/; end - j >= maxima * lanes; j += maxima * lanes)
            {
                for (std::size_t k = 0; k != maxima; ++k)
                {
                    largest[k] = larger(largest[k], abs(load(j + k * lanes)));
                }
            }
            for (/**/; j != end; j += lanes)
                largest[0] = larger(largest[0], abs(load(j)));

            Pack all_largest = std::accumulate(
                largest.begin() + 1, largest.end(), largest[0], larger);
            T block_max(0);
            for (std::size_t lane = 0; lane != lanes; ++lane)
            {
                block_max = (std::max) (block_max,
                    static_cast<T>(traits::get(all_largest, lane)));
            }

            if (!result.is_prepared_for(block_max))
            {
                add_parts();
                result.prepare_for(block_max);
                clear_parts();
            }

            if (result.scales_elements())
            {
                add_elements(i, end - i);
                i = end;
                continue;
            }

            // (copies, which the compiler can keep in registers)
            parts_type local0 = parts0;
            parts_type local1 = parts1;
            for (/**/; i != end; i += step)
            {
                add(local0, load(i));
                add(local1, load(i + lanes));
                ++added;
            }
            parts0 = local0;
            parts1 = local1;

            if (added > accumulator::endurance() - block_steps)
            {
                add_parts();
                clear_parts();
            }
        }
        add_parts();
        add_elements(i, count - i);
        return result;
    }

    // Runs the kernel for a call datapar_reduce_deterministic_applies accepts,
    // and the scalar loop for a few elements: the lanes have to be added up.
    template <typename ExPolicy, typename Iter, typename T>
    HPX_HOST_DEVICE rfa::reproducible_floating_accumulator<T>
    datapar_reduce_deterministic_n(
        Iter first, std::size_t const count, T const init)
    {
        using packs = traits::policy_datapar_packs_t<ExPolicy>;
        using pack = traits::datapar_pack_t<packs, T>;
        using bits = traits::datapar_pack_t<packs, datapar_bits_t<T>>;

        constexpr std::size_t few_elements = 32;

        T const* const data = std::to_address(first);
        if (count < few_elements)
        {
            std::size_t n = count;
            return deterministic_sum(
                data, [&n](T const*) { return n-- == 0; }, init);
        }
        return datapar_reduce_deterministic_kernel<pack, bits>(
            data, count, init);
    }

    ///////////////////////////////////////////////////////////////////////////
    // The overloads of the dispatch point: for the calls that run the kernel
    // and for all calls with the vectorpack policies.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename T>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            (datapar_reduce_deterministic_applies<ExPolicy, Iter, T>() &&
                std::sized_sentinel_for<Sent, Iter>) )
    HPX_HOST_DEVICE HPX_FORCEINLINE rfa::reproducible_floating_accumulator<T>
    hpx_invoke(sequential_reduce_deterministic_t<ExPolicy>, Iter first,
        Sent last, T init)
    {
        if constexpr (datapar_reduce_deterministic_applies<ExPolicy, Iter,
                          T>() &&
            std::sized_sentinel_for<Sent, Iter>)
        {
            return datapar_reduce_deterministic_n<ExPolicy>(
                first, static_cast<std::size_t>(last - first), init);
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            return sequential_reduce_deterministic<base_policy_type>(
                first, last, init);
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename T>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_reduce_deterministic_applies<ExPolicy, Iter, T>())
    HPX_HOST_DEVICE HPX_FORCEINLINE rfa::reproducible_floating_accumulator<T>
    hpx_invoke(sequential_reduce_deterministic_t<ExPolicy>, Iter first,
        std::size_t count, T init)
    {
        if constexpr (datapar_reduce_deterministic_applies<ExPolicy, Iter, T>())
        {
            return datapar_reduce_deterministic_n<ExPolicy>(first, count, init);
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            return sequential_reduce_deterministic<base_policy_type>(
                first, count, init);
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // Where the parts take the kernel, an iteration has the kernel's cost
    // (iteration_factors::reduce_deterministic_kernel) instead of that of the
    // scalar loop (iteration_factors::reduce_deterministic; see
    // parts_iteration_cost).
    template <typename ExPolicy, typename Iter, typename T>
        requires(datapar_reduce_deterministic_applies<ExPolicy, Iter, T>())
    struct parts_iteration_cost<sequential_reduce_deterministic_t<ExPolicy>,
        Iter, T>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::reduce_deterministic_kernel;
    };

    // Whether the parts of reduce_deterministic with ExPolicy on a range of
    // Iter, Iteration their loop body, run the kernel.
    template <typename ExPolicy, typename Iter, typename Iteration>
    inline constexpr bool datapar_reduce_deterministic_iteration_applies_v =
        false;

    template <typename ExPolicy, typename Iter, typename P, typename T>
    inline constexpr bool datapar_reduce_deterministic_iteration_applies_v<
        ExPolicy, Iter, reduce_deterministic_iteration<P, T>> =
        datapar_reduce_deterministic_applies<ExPolicy, Iter, T>();
}    // namespace hpx::parallel::detail

// A call of the functions in a part that runs the kernel handles a pack of
// elements, as with the vectorpack policies (see policy_elements_per_call).
template <typename ExPolicy, typename Iter, typename Iteration>
    requires(
        hpx::parallel::detail::datapar_reduce_deterministic_iteration_applies_v<
            ExPolicy, Iter, Iteration>)
struct hpx::parallel::util::detail::elements_per_call<ExPolicy, Iter, Iteration>
{
    [[nodiscard]] static constexpr std::size_t call(
        Iteration const&, hpx::threads::task_size const size) noexcept
    {
        return hpx::parallel::util::detail::policy_elements_per_call<
            hpx::parallel::detail::datapar_kernel_policy_t<ExPolicy>,
            Iter>::call(size);
    }
};

#endif
