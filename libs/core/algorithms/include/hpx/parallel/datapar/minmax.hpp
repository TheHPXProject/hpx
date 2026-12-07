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
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/minmax.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/datapar/iteration_factors.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/util/result_types.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <array>
#include <iterator>
#include <optional>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // The number of lanes of the packs of datapar_min_max_element_kernel for
    // ExPolicy: those of the policy the kernel runs with (0 for the native
    // packs).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr std::size_t datapar_min_max_element_lanes_v =
        hpx::execution::policy_traits<
            datapar_kernel_policy_t<ExPolicy>>::num_lanes;

    ///////////////////////////////////////////////////////////////////////////
    // Whether datapar_min_max_element_kernel can call F as it does: through
    // a const reference, with projected packs of type P (an accumulator as
    // the second argument) and with projected elements of type PS.
    template <typename F, typename P, typename PS>
    concept datapar_min_max_comparator =
        requires(F const& f, P const& v, P& acc, PS const& x) {
            traits::choose(HPX_INVOKE(f, v, acc), v, acc);
            traits::all_of(HPX_INVOKE(f, x, x));
        };

    // Whether datapar_min_max_element_kernel can call Proj and F as it does:
    // the projection it calls in place of Proj (datapar_kernel_projection_t)
    // through a const reference with packs of types V and S (single
    // elements), F with their results.
    template <typename F, typename Proj, typename V, typename S>
    concept datapar_min_max_callables =
        requires(datapar_kernel_projection_t<Proj> const& proj, V const& v,
            S const& s) {
            HPX_INVOKE(proj, v);
            HPX_INVOKE(proj, s);
        } &&
        datapar_min_max_comparator<F,
            std::decay_t<decltype(HPX_INVOKE(
                std::declval<datapar_kernel_projection_t<Proj> const&>(),
                std::declval<V const&>()))>,
            std::decay_t<decltype(HPX_INVOKE(
                std::declval<datapar_kernel_projection_t<Proj> const&>(),
                std::declval<S const&>()))>>;

    ///////////////////////////////////////////////////////////////////////////
    // Whether min_element, max_element and minmax_element called with
    // ExPolicy on a range of Iter take datapar_min_max_element_kernel: a
    // contiguous, non-volatile range of a vectorizable value type, and a
    // comparator known to order the values with < or > and an identity
    // projection (compared lane-wise with hpx::parallel::detail::less or
    // greater), where the policy takes the kernels
    // (datapar_policy_takes_kernel_v). The vectorpack policies take it as
    // well for comparators and projections that accept packs and single
    // elements (packs of one lane). A policy of one lane is scalar, it takes
    // the scalar loop.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename F,
        typename Proj>
    constexpr bool datapar_min_max_element_applies() noexcept
    {
        constexpr std::size_t lanes = datapar_min_max_element_lanes_v<ExPolicy>;

        // (nested, the value type is named only for contiguous iterators)
        if constexpr (lanes != 1 && hpx::traits::is_contiguous_iterator_v<Iter>)
        {
            using T = std::iter_value_t<Iter>;
            if constexpr (util::detail::iterator_datapar_compatible_v<Iter>)
            {
                using V = traits::vector_pack_type_t<T, lanes>;
                using S = traits::vector_pack_type_t<T, 1>;
                if constexpr (traits::is_vector_pack_v<V>)
                {
                    if constexpr (datapar_order_v<F, T> !=
                            datapar_order::none &&
                        datapar_identity_v<Proj>)
                    {
                        // (the other policies only for the value types
                        // they run through the kernels)
                        return datapar_policy_takes_kernel_v<ExPolicy> &&
                            (hpx::is_vectorpack_execution_policy_v<
                                 std::decay_t<ExPolicy>> ||
                                datapar_kernel_value_type_v<T>);
                    }
                    else if constexpr (hpx::is_vectorpack_execution_policy_v<
                                           std::decay_t<ExPolicy>>)
                    {
                        return datapar_pack_predicate<F, Proj, Proj, V, V> &&
                            datapar_lane_predicate<F, Proj, Proj, S, S> &&
                            datapar_min_max_callables<F, Proj, V, S>;
                    }
                }
            }
        }
        return false;
    }

    ///////////////////////////////////////////////////////////////////////////
    // f with its arguments swapped. max_element keeps an element x if
    // f(value, x); min_element with the swapped comparator does the same.
    HPX_CXX_CORE_EXPORT template <typename F>
    struct datapar_swapped_arguments
    {
        F const& f;

        template <typename A, typename B>
        constexpr decltype(auto) operator()(A const& a, B const& b) const
        {
            return HPX_INVOKE(f, b, a);
        }
    };

    // The comparator max_element runs the kernel of min_element with: a
    // comparator with a known order compares in the other direction,
    // others are called with their arguments swapped.
    HPX_CXX_CORE_EXPORT template <typename T, typename F>
    constexpr auto datapar_swapped_comparator_of(F const& f) noexcept
    {
        if constexpr (datapar_order_v<F, T> == datapar_order::ascending)
        {
            return hpx::parallel::detail::greater{};
        }
        else if constexpr (datapar_order_v<F, T> == datapar_order::descending)
        {
            return hpx::parallel::detail::less{};
        }
        else
        {
            return datapar_swapped_arguments<F>{f};
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // The positions of the smallest and the largest elements of
    // [first, first + count), as the scalar loops find them. f and the
    // projection are called with packs of Lanes lanes (native packs for 0;
    // single elements in packs of one lane).
    HPX_CXX_CORE_EXPORT template <typename T, std::size_t Lanes = 0>
    struct datapar_min_max_element_kernel
    {
        static_assert(Lanes != 1, "a policy of one lane takes the scalar loop");

        using V = traits::vector_pack_type_t<T, Lanes>;
        using S = traits::vector_pack_type_t<T, 1>;

        static constexpr std::size_t size = traits::vector_pack_size_v<V>;
        static constexpr std::size_t block = 64 * size;

        // the number of independent accumulators of a scan
        static constexpr std::size_t ways = 4;
        static_assert(block % (ways * size) == 0);

        template <typename Proj>
        using projected_pack = std::decay_t<decltype(HPX_INVOKE(
            std::declval<Proj const&>(), std::declval<V const&>()))>;

        template <typename Proj>
        using projected_element = std::decay_t<decltype(HPX_INVOKE(
            std::declval<Proj const&>(), std::declval<S const&>()))>;

        template <typename Proj>
        [[nodiscard]] static projected_element<Proj> element(
            T const* p, Proj const& proj)
        {
            S const s(traits::vector_pack_load<S, T>::unaligned(p));
            return HPX_INVOKE(proj, s);
        }

        template <typename Proj>
        [[nodiscard]] static projected_pack<Proj> pack(
            T const* p, Proj const& proj)
        {
            V const a(traits::vector_pack_load<V, T>::unaligned(p));
            return HPX_INVOKE(proj, a);
        }

        // One scalar loop, run over blocks of 64 native packs: the loop
        // keeps a value, starting with the first element, and replaces it by
        // the next element x if f(x, value) (Last == false: the first of the
        // smallest elements for a strict weak order f), or if !f(x, value)
        // (Last == true: the last of the largest elements). A block keeps,
        // lane by lane, the element the loop would keep of the elements in
        // the lane (for Last == false starting with the value so far). If the
        // element kept of all lanes replaces the value, it becomes the value,
        // and the block is remembered with the value before it. At the end,
        // the remembered block is walked as the scalar loop would walk it,
        // starting with that earlier value, to find the position; the
        // elements after the last full block are compared one by one.
        template <bool Last, typename F, typename Proj>
        struct scan
        {
            using P = projected_pack<Proj>;
            using PS = projected_element<Proj>;

            F const& f;
            PS value;
            std::size_t pos = 0;

            // the block holding the value, and the value before it
            bool in_block = false;
            std::size_t value_block = 0;
            PS before;

            // the lanes of the current block, in independent accumulators
            // (pack k of a block goes to accumulator k % ways), so that the
            // comparisons of consecutive packs don't wait for each other
            std::array<P, ways> lanes;

            scan(F const& comp, PS const& first)
              : f(comp)
              , value(first)
              , before(first)
            {
                lanes.fill(P(traits::get(value, 0)));
            }

            // whether the scalar loop replaces current by x
            [[nodiscard]] bool replaces(PS const& x, PS const& current) const
            {
                return static_cast<bool>(
                           traits::all_of(HPX_INVOKE(f, x, current))) != Last;
            }

            void add(P const& v, std::size_t const w)
            {
                P& acc = lanes[w];
                if constexpr (Last)
                {
                    acc = traits::choose(HPX_INVOKE(f, v, acc), acc, v);
                }
                else
                {
                    acc = traits::choose(HPX_INVOKE(f, v, acc), v, acc);
                }
            }

            // the first pack of an accumulator in a block: for Last == false,
            // the lanes start with the value (no lane is replaced by an
            // element the value isn't replaced by, a NaN for <); for
            // Last == true with the pack, so that the block is remembered
            // only if one of its elements replaces the value
            void start_block(P const& v, std::size_t const w)
            {
                if constexpr (Last)
                {
                    lanes[w] = v;
                }
                else
                {
                    PS v0 = value;
                    lanes[w] = P(traits::get(v0, 0));
                    add(v, w);
                }
            }

            void end_block(std::size_t const i)
            {
                // only the values matter here (the position is found by
                // walking the block), so the accumulators are combined as
                // packs of the block
                for (std::size_t w = 1; w != ways; ++w)
                {
                    add(lanes[w], 0);
                }

                PS m(traits::get(lanes[0], 0));
                for (std::size_t l = 1; l != size; ++l)
                {
                    PS const lane(traits::get(lanes[0], l));
                    if (replaces(lane, m))
                    {
                        m = lane;
                    }
                }

                if (replaces(m, value))
                {
                    before = value;
                    value = m;
                    value_block = i;
                    in_block = true;
                }
            }

            void add_element(PS const& x, std::size_t const i)
            {
                if (replaces(x, value))
                {
                    value = x;
                    pos = i;
                    in_block = false;
                }
            }

            [[nodiscard]] std::size_t position(T const* first, Proj const& proj)
            {
                if (in_block)
                {
                    // the position where the scalar loop reaches the value
                    PS current = before;
                    for (std::size_t j = value_block; j != value_block + block;
                        ++j)
                    {
                        PS const x = element(first + j, proj);
                        if (replaces(x, current))
                        {
                            current = x;
                            pos = j;
                        }
                    }
                }
                return pos;
            }
        };

// GCC 14 takes the loads of the packs for reads past the end of a range of
// fewer elements than a block, which never reaches them (count - i >= block)
#if defined(HPX_GCC_VERSION) && HPX_GCC_VERSION >= 140000
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
#endif
        // The position of the first smallest element (0 if count < 2), as
        // the scalar loop of min_element finds it. This finds the position
        // the scalar loop finds where f is a strict weak order, and also for
        // < on floating point values with NaN: no lane is replaced by a NaN,
        // and a NaN as the first element is never replaced. max_element runs
        // it with its comparator's arguments swapped.
        template <typename F, typename Proj>
        [[nodiscard]] static std::size_t first_smallest(T const* first,
            std::size_t const count, F const& f, Proj const& proj)
        {
            if (count < 2)
            {
                return 0;
            }

            scan<false, F, Proj> smallest(f, element(first, proj));

            std::size_t i = 1;
            for (; count - i >= block; i += block)
            {
                for (std::size_t w = 0; w != ways; ++w)
                {
                    smallest.start_block(pack(first + i + w * size, proj), w);
                }
                for (std::size_t k = ways * size; k != block; k += ways * size)
                {
                    for (std::size_t w = 0; w != ways; ++w)
                    {
                        smallest.add(pack(first + i + k + w * size, proj), w);
                    }
                }
                smallest.end_block(i);
            }

            for (; i != count; ++i)
            {
                smallest.add_element(element(first + i, proj), i);
            }
            return smallest.position(first, proj);
        }

        // The positions of the first smallest and the last largest element,
        // as the scalar loop of minmax_element finds them where f is a strict
        // weak order, or nothing if a projected value is a floating point
        // NaN. The
        // scalar loop takes the elements in pairs and
        // compares only one element of a pair with the smallest element so
        // far, so with NaN its result depends on the pairs.
        struct min_max_positions
        {
            std::size_t smallest = 0;
            std::size_t largest = 0;
        };

        template <typename F, typename Proj>
        [[nodiscard]] static std::optional<min_max_positions>
        smallest_and_largest(T const* first, std::size_t const count,
            F const& f, Proj const& proj)
        {
            if (count < 2)
            {
                return min_max_positions{};
            }

            // the comparator sees the projected values: a NaN among them in
            // the packs is kept in the lanes of unordered, one among the
            // single elements in nan
            using P = projected_pack<Proj>;
            using PS = projected_element<Proj>;
            using E = std::decay_t<decltype(traits::get(
                std::declval<PS&>(), std::size_t(0)))>;
            constexpr bool floating_point = std::is_floating_point_v<E>;
            [[maybe_unused]] P unordered(E(0));
            [[maybe_unused]] bool nan = false;
            auto const note_nan = [&]([[maybe_unused]] PS x) {
                if constexpr (floating_point)
                {
                    E const e = traits::get(x, 0);
                    nan = nan || e != e;
                }
            };
            auto const load = [&](T const* p) {
                P const v = pack(p, proj);
                if constexpr (floating_point)
                {
                    unordered = traits::choose(v == v, unordered, v);
                }
                return v;
            };

            projected_element<Proj> const e0 = element(first, proj);
            note_nan(e0);
            scan<false, F, Proj> smallest(f, e0);
            scan<true, F, Proj> largest(f, e0);

            std::size_t i = 1;
            for (; count - i >= block; i += block)
            {
                for (std::size_t w = 0; w != ways; ++w)
                {
                    projected_pack<Proj> const v = load(first + i + w * size);
                    smallest.start_block(v, w);
                    largest.start_block(v, w);
                }
                for (std::size_t k = ways * size; k != block; k += ways * size)
                {
                    for (std::size_t w = 0; w != ways; ++w)
                    {
                        projected_pack<Proj> const v =
                            load(first + i + k + w * size);
                        smallest.add(v, w);
                        largest.add(v, w);
                    }
                }
                smallest.end_block(i);
                largest.end_block(i);
            }

            for (; i != count; ++i)
            {
                projected_element<Proj> const x = element(first + i, proj);
                note_nan(x);
                smallest.add_element(x, i);
                largest.add_element(x, i);
            }

            if constexpr (floating_point)
            {
                for (std::size_t l = 0; l != size; ++l)
                {
                    E const e = traits::get(unordered, l);
                    nan = nan || e != e;
                }
                if (nan)
                {
                    return std::nullopt;
                }
            }

            return min_max_positions{
                smallest.position(first, proj), largest.position(first, proj)};
        }
#if defined(HPX_GCC_VERSION) && HPX_GCC_VERSION >= 140000
#pragma GCC diagnostic pop
#endif
    };

    // min_element, max_element and minmax_element with
    // datapar_min_max_element_kernel, on a contiguous range, with packs of
    // Lanes lanes.
    HPX_CXX_CORE_EXPORT template <std::size_t Lanes>
    struct datapar_min_max_element
    {
        template <typename Iter, typename F, typename Proj>
        [[nodiscard]] static Iter smallest(
            Iter first, std::size_t const count, F const& f, Proj const& proj)
        {
            using T = std::iter_value_t<Iter>;
            auto&& comp = datapar_order_comparator_of<T>(f);
            std::size_t const pos =
                datapar_min_max_element_kernel<T, Lanes>::first_smallest(
                    hpx::util::get_unwrapped(first), count, comp, proj);
            return std::next(first, static_cast<std::ptrdiff_t>(pos));
        }

        template <typename Iter, typename F, typename Proj>
        [[nodiscard]] static Iter largest(
            Iter first, std::size_t const count, F const& f, Proj const& proj)
        {
            using T = std::iter_value_t<Iter>;
            auto const comp = datapar_swapped_comparator_of<T>(f);
            std::size_t const pos =
                datapar_min_max_element_kernel<T, Lanes>::first_smallest(
                    hpx::util::get_unwrapped(first), count, comp, proj);
            return std::next(first, static_cast<std::ptrdiff_t>(pos));
        }

        template <typename Iter, typename F, typename Proj>
        [[nodiscard]] static std::optional<util::min_max_result<Iter>>
        smallest_and_largest(
            Iter first, std::size_t const count, F const& f, Proj const& proj)
        {
            using T = std::iter_value_t<Iter>;
            auto&& comp = datapar_order_comparator_of<T>(f);
            auto const pos =
                datapar_min_max_element_kernel<T, Lanes>::smallest_and_largest(
                    hpx::util::get_unwrapped(first), count, comp, proj);
            if (!pos)
            {
                return std::nullopt;
            }
            return util::min_max_result<Iter>{
                std::next(first, static_cast<std::ptrdiff_t>(pos->smallest)),
                std::next(first, static_cast<std::ptrdiff_t>(pos->largest))};
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // The vectorpack policies take the kernel where the range, the comparator
    // and the projection allow it, the other policies where the result can't
    // differ from the scalar loop (datapar_min_max_element_applies);
    // everything else runs the scalar loop.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Policy,
        typename FwdIter, typename Sent, typename F, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_min_max_element_applies<ExPolicy, FwdIter, std::decay_t<F>,
                std::decay_t<Proj>>())
    HPX_HOST_DEVICE HPX_FORCEINLINE FwdIter hpx_invoke(
        sequential_min_element_t<ExPolicy>, Policy&& policy, FwdIter first,
        Sent last, F&& f, Proj&& proj)
    {
        if constexpr (datapar_min_max_element_applies<ExPolicy, FwdIter,
                          std::decay_t<F>, std::decay_t<Proj>>())
        {
            auto const count = static_cast<std::size_t>(
                hpx::parallel::detail::distance(first, last));
            return datapar_min_max_element<
                datapar_min_max_element_lanes_v<ExPolicy>>::smallest(first,
                count, f, hpx::traits::identity_projection_for(proj));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_min_element_t<base_policy_type>::invoke_default(
                hpx::execution::experimental::to_non_simd(
                    HPX_FORWARD(Policy, policy)),
                first, last, HPX_FORWARD(F, f), HPX_FORWARD(Proj, proj));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename F, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_min_max_element_applies<ExPolicy, FwdIter, std::decay_t<F>,
                std::decay_t<Proj>>())
    HPX_HOST_DEVICE HPX_FORCEINLINE FwdIter hpx_invoke(
        sequential_min_element_t<ExPolicy>, FwdIter it, std::size_t const count,
        F const& f, Proj const& proj)
    {
        if constexpr (datapar_min_max_element_applies<ExPolicy, FwdIter,
                          std::decay_t<F>, std::decay_t<Proj>>())
        {
            return datapar_min_max_element<
                datapar_min_max_element_lanes_v<ExPolicy>>::smallest(it, count,
                f, hpx::traits::identity_projection_for(proj));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_min_element_t<base_policy_type>::invoke_default(
                it, count, f, proj);
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Policy,
        typename FwdIter, typename Sent, typename F, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_min_max_element_applies<ExPolicy, FwdIter, std::decay_t<F>,
                std::decay_t<Proj>>())
    HPX_HOST_DEVICE HPX_FORCEINLINE FwdIter hpx_invoke(
        sequential_max_element_t<ExPolicy>, Policy&& policy, FwdIter first,
        Sent last, F&& f, Proj&& proj)
    {
        if constexpr (datapar_min_max_element_applies<ExPolicy, FwdIter,
                          std::decay_t<F>, std::decay_t<Proj>>())
        {
            auto const count = static_cast<std::size_t>(
                hpx::parallel::detail::distance(first, last));
            return datapar_min_max_element<
                datapar_min_max_element_lanes_v<ExPolicy>>::largest(first,
                count, f, hpx::traits::identity_projection_for(proj));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_max_element_t<base_policy_type>::invoke_default(
                hpx::execution::experimental::to_non_simd(
                    HPX_FORWARD(Policy, policy)),
                first, last, HPX_FORWARD(F, f), HPX_FORWARD(Proj, proj));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename F, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_min_max_element_applies<ExPolicy, FwdIter, std::decay_t<F>,
                std::decay_t<Proj>>())
    HPX_HOST_DEVICE HPX_FORCEINLINE FwdIter hpx_invoke(
        sequential_max_element_t<ExPolicy>, FwdIter it, std::size_t const count,
        F const& f, Proj const& proj)
    {
        if constexpr (datapar_min_max_element_applies<ExPolicy, FwdIter,
                          std::decay_t<F>, std::decay_t<Proj>>())
        {
            return datapar_min_max_element<
                datapar_min_max_element_lanes_v<ExPolicy>>::largest(it, count,
                f, hpx::traits::identity_projection_for(proj));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_max_element_t<base_policy_type>::invoke_default(
                it, count, f, proj);
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // minmax_element: ranges of floating point values that aren't ordered
    // take the scalar loop after the kernel.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Policy,
        typename FwdIter, typename Sent, typename F, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_min_max_element_applies<ExPolicy, FwdIter, std::decay_t<F>,
                std::decay_t<Proj>>())
    HPX_HOST_DEVICE HPX_FORCEINLINE util::min_max_result<FwdIter> hpx_invoke(
        sequential_minmax_element_t<ExPolicy>, Policy&& policy, FwdIter first,
        Sent last, F&& f, Proj&& proj)
    {
        if constexpr (datapar_min_max_element_applies<ExPolicy, FwdIter,
                          std::decay_t<F>, std::decay_t<Proj>>())
        {
            auto const count = static_cast<std::size_t>(
                hpx::parallel::detail::distance(first, last));
            if (auto result =
                    datapar_min_max_element<datapar_min_max_element_lanes_v<
                        ExPolicy>>::smallest_and_largest(first, count, f,
                        hpx::traits::identity_projection_for(proj)))
            {
                return *result;
            }
        }

        // the scalar loop itself: dispatched again, the call would come back
        // here for the policies that take the kernel
        using base_policy_type =
            decltype((hpx::execution::experimental::to_non_simd(
                std::declval<ExPolicy>())));
        return sequential_minmax_element_t<base_policy_type>::invoke_default(
            hpx::execution::experimental::to_non_simd(
                HPX_FORWARD(Policy, policy)),
            first, last, HPX_FORWARD(F, f), HPX_FORWARD(Proj, proj));
    }

    // Where the parts take the kernel, an iteration has the kernel's factor
    // (iteration_factors::minmax_element_kernel) instead of that of the
    // element-wise loop (iteration_factors::minmax_element; see
    // parts_iteration_factor).
    template <typename ExPolicy, typename FwdIter, typename F, typename Proj>
        requires(datapar_min_max_element_applies<ExPolicy, FwdIter, F, Proj>())
    struct parts_iteration_factor<sequential_minmax_element_t<ExPolicy>,
        FwdIter, F, Proj>
    {
        using factor = iteration_factors::minmax_element_kernel;
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename F, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_min_max_element_applies<ExPolicy, FwdIter, std::decay_t<F>,
                std::decay_t<Proj>>())
    HPX_HOST_DEVICE HPX_FORCEINLINE util::min_max_result<FwdIter> hpx_invoke(
        sequential_minmax_element_t<ExPolicy>, FwdIter it,
        std::size_t const count, F const& f, Proj const& proj)
    {
        if constexpr (datapar_min_max_element_applies<ExPolicy, FwdIter,
                          std::decay_t<F>, std::decay_t<Proj>>())
        {
            if (auto result =
                    datapar_min_max_element<datapar_min_max_element_lanes_v<
                        ExPolicy>>::smallest_and_largest(it, count, f,
                        hpx::traits::identity_projection_for(proj)))
            {
                return *result;
            }
        }

        // the scalar loop itself (see above)
        using base_policy_type =
            decltype((hpx::execution::experimental::to_non_simd(
                std::declval<ExPolicy>())));
        return sequential_minmax_element_t<base_policy_type>::invoke_default(
            it, count, f, proj);
    }
}    // namespace hpx::parallel::detail

#endif
