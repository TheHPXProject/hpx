//  Copyright (c) 2026 Mohammad Izaan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/execution/traits/is_execution_policy.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/is_heap.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/util/cancellation_token.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    template <bool Known, typename Comp, typename Proj, typename Vector>
    struct is_heap_datapar_compatible_impl : std::false_type
    {
    };

    // The function object a wrapper (see hpx::traits::wrapped_function_traits)
    // calls, through all wrappers. The kernel compares the packs with it
    // instead of the wrapper: asking whether the wrapper takes packs
    // instantiates its call operator, which fails to compile (instead of
    // failing the requirement) when its return type is deduced, and a
    // wrapper may take single elements only. (The kernel runs only for
    // comparators known to compare with < or >, see is_heap_datapar_compatible
    // below, whose wrappers compare as the function they wrap.)
    template <typename F>
    struct is_heap_innermost_function
    {
        using type = F;

        // (the kernels use the result only within the call they pass f to)
        static constexpr F const& get(F const& f) noexcept
        {
            // NOLINTNEXTLINE(bugprone-return-const-ref-from-parameter)
            return f;
        }
    };

    template <typename F>
        requires(hpx::traits::wrapping_function<F>)
    struct is_heap_innermost_function<F>
    {
        using inner =
            is_heap_innermost_function<hpx::traits::wrapped_function_t<F>>;
        using type = typename inner::type;

        static constexpr type const& get(F const& f) noexcept
        {
            return inner::get(hpx::traits::unwrap_function(f));
        }
    };

    template <typename Comp, typename Proj, typename Vector>
    struct is_heap_datapar_compatible_impl<true, Comp, Proj, Vector>
    {
        static constexpr bool value = requires(
            typename is_heap_innermost_function<std::decay_t<Comp>>::type const&
                comp,
            std::decay_t<Proj>& proj, Vector& v) {
            requires(!std::is_convertible_v<
                std::decay_t<decltype(HPX_INVOKE(
                    comp, HPX_INVOKE(proj, v), HPX_INVOKE(proj, v)))>,
                bool>);
            hpx::parallel::traits::find_first_of(
                HPX_INVOKE(comp, HPX_INVOKE(proj, v), HPX_INVOKE(proj, v)));
        };
    };

    template <typename Comp, typename Proj, typename T>
    inline constexpr bool is_heap_datapar_compatible_types_v =
        datapar_order_v<Comp, T> != datapar_order::none &&
        datapar_identity_v<Proj>;

    template <typename Comp, typename Proj, typename T, typename Vector>
    inline constexpr bool is_heap_datapar_compatible_impl_v =
        is_heap_datapar_compatible_impl<
            is_heap_datapar_compatible_types_v<Comp, Proj, T>, Comp, Proj,
            Vector>::value;

    HPX_CXX_CORE_EXPORT template <typename Comp, typename Proj, typename T,
        typename Vector>
    inline constexpr bool is_heap_datapar_compatible_v =
        is_heap_datapar_compatible_impl_v<Comp, Proj, T, Vector>;

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_is_heap_until
    {
        template <typename Iter, typename Sent, typename Comp, typename Proj>
        static Iter call(Iter first, Sent last, Comp&& comp, Proj&& proj)
        {
            using policy_t = std::decay_t<ExPolicy>;
            constexpr std::size_t lanes =
                hpx::execution::policy_traits<policy_t>::num_lanes;
            using value_type = typename std::iterator_traits<Iter>::value_type;

            constexpr bool can_vectorize_values =
                is_vectorizable_value_type_v<value_type>;

            if constexpr (!can_vectorize_values)
            {
                using base_policy_type =
                    decltype(hpx::execution::experimental::to_non_simd(
                        std::declval<ExPolicy>()));
                return sequential_is_heap_until<base_policy_type>(first, last,
                    HPX_FORWARD(Comp, comp), HPX_FORWARD(Proj, proj));
            }
            else
            {
                using vector_type =
                    traits::vector_pack_type_t<value_type, lanes>;
                constexpr std::size_t num_lanes =
                    traits::vector_pack_size_v<vector_type>;

                constexpr bool can_vectorize = (num_lanes > 1) &&
                    (num_lanes % 2 == 0) &&
                    is_heap_datapar_compatible_v<Comp, Proj, value_type,
                        vector_type>;

                if constexpr (!can_vectorize)
                {
                    using base_policy_type =
                        decltype(hpx::execution::experimental::to_non_simd(
                            std::declval<ExPolicy>()));
                    return sequential_is_heap_until<base_policy_type>(first,
                        last, HPX_FORWARD(Comp, comp), HPX_FORWARD(Proj, proj));
                }
                else
                {
                    constexpr bool has_subtraction_distance =
                        (std::is_same_v<Iter, Sent> &&
                            std::random_access_iterator<Iter>) ||
                        std::sized_sentinel_for<Sent, Iter>;

                    if constexpr (!has_subtraction_distance)
                    {
                        using base_policy_type =
                            decltype(hpx::execution::experimental::to_non_simd(
                                std::declval<ExPolicy>()));
                        return sequential_is_heap_until<base_policy_type>(first,
                            last, HPX_FORWARD(Comp, comp),
                            HPX_FORWARD(Proj, proj));
                    }
                    else
                    {
                        auto count = detail::distance(first, last);
                        if (count <= 1)
                        {
                            std::advance(first, count);
                            return first;
                        }

                        Iter second = first + 1;
                        --count;
                        std::size_t base_idx = 0;
                        Iter it = second;

                        while (count >= static_cast<decltype(count)>(num_lanes))
                        {
                            // the parent of each lane (two lanes share one)
                            Iter const parent_first = first + (base_idx / 2);
                            auto const parent_vec =
                                util::detail::make_vector_pack<vector_type,
                                    value_type>([&](std::size_t e) {
                                    return *(parent_first + e / 2);
                                });

                            auto child_vec =
                                traits::vector_pack_load<vector_type,
                                    value_type>::unaligned(it);

                            auto mask =
                                HPX_INVOKE(is_heap_innermost_function<
                                               std::decay_t<Comp>>::get(comp),
                                    parent_vec, child_vec);
                            int const offset = traits::find_first_of(mask);

                            if (offset != -1)
                            {
                                std::advance(it, offset);
                                return it;
                            }

                            std::advance(it, num_lanes);
                            base_idx += num_lanes;
                            count -= num_lanes;
                        }

                        while (count != 0)
                        {
                            if (HPX_INVOKE(comp, *(first + base_idx / 2), *it))
                            {
                                return it;
                            }

                            ++it;
                            ++base_idx;
                            --count;
                        }

                        return it;
                    }
                }
            }
        }

        template <typename Iter, typename Token, typename Comp, typename Proj>
        static void call(Iter first, std::size_t base_idx, Iter it,
            std::size_t part_size, Token& tok, Comp&& comp, Proj&& proj)
        {
            using policy_t = std::decay_t<ExPolicy>;
            constexpr std::size_t lanes =
                hpx::execution::policy_traits<policy_t>::num_lanes;
            using value_type = typename std::iterator_traits<Iter>::value_type;

            constexpr bool can_vectorize_values =
                is_vectorizable_value_type_v<value_type>;

            if constexpr (!can_vectorize_values)
            {
                using base_policy_type =
                    decltype(hpx::execution::experimental::to_non_simd(
                        std::declval<ExPolicy>()));
                sequential_is_heap_until<base_policy_type>(first, base_idx, it,
                    part_size, tok, HPX_FORWARD(Comp, comp),
                    HPX_FORWARD(Proj, proj));
            }
            else
            {
                using vector_type =
                    traits::vector_pack_type_t<value_type, lanes>;
                constexpr std::size_t num_lanes =
                    traits::vector_pack_size_v<vector_type>;

                constexpr bool can_vectorize = (num_lanes > 1) &&
                    (num_lanes % 2 == 0) &&
                    is_heap_datapar_compatible_v<Comp, Proj, value_type,
                        vector_type>;

                if constexpr (!can_vectorize)
                {
                    using base_policy_type =
                        decltype(hpx::execution::experimental::to_non_simd(
                            std::declval<ExPolicy>()));
                    sequential_is_heap_until<base_policy_type>(first, base_idx,
                        it, part_size, tok, HPX_FORWARD(Comp, comp),
                        HPX_FORWARD(Proj, proj));
                }
                else
                {
                    if ((base_idx & 1) != 0 && part_size != 0)
                    {
                        if (tok.was_cancelled(base_idx))
                        {
                            return;
                        }

                        if (HPX_INVOKE(comp, *(first + base_idx / 2), *it))
                        {
                            tok.cancel(base_idx);
                            return;
                        }

                        ++it;
                        ++base_idx;
                        --part_size;
                    }

                    while (part_size >= num_lanes)
                    {
                        if (tok.was_cancelled(base_idx))
                        {
                            return;
                        }

                        // the parent of each lane (two lanes share one)
                        Iter const parent_first = first + (base_idx / 2);
                        auto const parent_vec =
                            util::detail::make_vector_pack<vector_type,
                                value_type>([&](std::size_t e) {
                                return *(parent_first + e / 2);
                            });

                        auto child_vec = traits::vector_pack_load<vector_type,
                            value_type>::unaligned(it);

                        auto mask = HPX_INVOKE(
                            is_heap_innermost_function<std::decay_t<Comp>>::get(
                                comp),
                            parent_vec, child_vec);
                        int const offset = traits::find_first_of(mask);

                        if (offset != -1)
                        {
                            tok.cancel(
                                base_idx + static_cast<std::size_t>(offset));
                            return;
                        }

                        std::advance(it, num_lanes);
                        base_idx += num_lanes;
                        part_size -= num_lanes;
                    }

                    while (part_size != 0)
                    {
                        if (tok.was_cancelled(base_idx))
                        {
                            return;
                        }

                        if (HPX_INVOKE(comp, *(first + base_idx / 2), *it))
                        {
                            tok.cancel(base_idx);
                            return;
                        }

                        ++it;
                        ++base_idx;
                        --part_size;
                    }
                }
            }
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_is_heap
    {
        template <typename Iter, typename Sent, typename Comp, typename Proj>
        static bool call(Iter first, Sent last, Comp&& comp, Proj&& proj)
        {
            return datapar_is_heap_until<ExPolicy>::call(first, last,
                       HPX_FORWARD(Comp, comp),
                       HPX_FORWARD(Proj, proj)) == last;
        }

        template <typename Iter, typename Token, typename Comp, typename Proj>
        static void call(Iter first, std::size_t base_idx, Iter it,
            std::size_t part_size, Token& tok, Comp&& comp, Proj&& proj)
        {
            datapar_is_heap_until<ExPolicy>::call(first, base_idx, it,
                part_size, tok, HPX_FORWARD(Comp, comp),
                HPX_FORWARD(Proj, proj));
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename Comp, typename Proj = hpx::identity>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    constexpr Iter hpx_invoke(sequential_is_heap_until_t<ExPolicy>, Iter first,
        Sent last, Comp&& comp, Proj&& proj = Proj())
    {
        constexpr bool is_contiguous =
            std::contiguous_iterator<std::decay_t<Iter>> ||
            hpx::traits::is_contiguous_iterator_v<std::decay_t<Iter>>;

        constexpr bool is_datapar_compatible =
            hpx::parallel::util::detail::iterator_datapar_compatible_v<Iter>;

        if constexpr (is_contiguous && is_datapar_compatible)
        {
            return datapar_is_heap_until<ExPolicy>::call(
                first, last, HPX_FORWARD(Comp, comp), HPX_FORWARD(Proj, proj));
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            return sequential_is_heap_until<base_policy_type>(
                first, last, HPX_FORWARD(Comp, comp), HPX_FORWARD(Proj, proj));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Token, typename Comp, typename Proj = hpx::identity>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    constexpr void hpx_invoke(sequential_is_heap_until_t<ExPolicy>, Iter first,
        std::size_t base_idx, Iter it, std::size_t part_size, Token& tok,
        Comp&& comp, Proj&& proj = Proj())
    {
        constexpr bool is_contiguous =
            std::contiguous_iterator<std::decay_t<Iter>> ||
            hpx::traits::is_contiguous_iterator_v<std::decay_t<Iter>>;

        constexpr bool is_datapar_compatible =
            hpx::parallel::util::detail::iterator_datapar_compatible_v<Iter>;

        if constexpr (is_contiguous && is_datapar_compatible)
        {
            datapar_is_heap_until<ExPolicy>::call(first, base_idx, it,
                part_size, tok, HPX_FORWARD(Comp, comp),
                HPX_FORWARD(Proj, proj));
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            sequential_is_heap_until<base_policy_type>(first, base_idx, it,
                part_size, tok, HPX_FORWARD(Comp, comp),
                HPX_FORWARD(Proj, proj));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename Comp, typename Proj = hpx::identity>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    constexpr bool hpx_invoke(sequential_is_heap_t<ExPolicy>, Iter first,
        Sent last, Comp&& comp, Proj&& proj = Proj())
    {
        constexpr bool is_contiguous =
            std::contiguous_iterator<std::decay_t<Iter>> ||
            hpx::traits::is_contiguous_iterator_v<std::decay_t<Iter>>;

        constexpr bool is_datapar_compatible =
            hpx::parallel::util::detail::iterator_datapar_compatible_v<Iter>;

        if constexpr (is_contiguous && is_datapar_compatible)
        {
            return datapar_is_heap<ExPolicy>::call(
                first, last, HPX_FORWARD(Comp, comp), HPX_FORWARD(Proj, proj));
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            return sequential_is_heap<base_policy_type>(
                first, last, HPX_FORWARD(Comp, comp), HPX_FORWARD(Proj, proj));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Token, typename Comp, typename Proj = hpx::identity>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    constexpr void hpx_invoke(sequential_is_heap_t<ExPolicy>, Iter first,
        std::size_t base_idx, Iter it, std::size_t part_size, Token& tok,
        Comp&& comp, Proj&& proj = Proj())
    {
        constexpr bool is_contiguous =
            std::contiguous_iterator<std::decay_t<Iter>> ||
            hpx::traits::is_contiguous_iterator_v<std::decay_t<Iter>>;

        constexpr bool is_datapar_compatible =
            hpx::parallel::util::detail::iterator_datapar_compatible_v<Iter>;

        if constexpr (is_contiguous && is_datapar_compatible)
        {
            datapar_is_heap<ExPolicy>::call(first, base_idx, it, part_size, tok,
                HPX_FORWARD(Comp, comp), HPX_FORWARD(Proj, proj));
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            sequential_is_heap<base_policy_type>(first, base_idx, it, part_size,
                tok, HPX_FORWARD(Comp, comp), HPX_FORWARD(Proj, proj));
        }
    }

}    // namespace hpx::parallel::detail

#endif
