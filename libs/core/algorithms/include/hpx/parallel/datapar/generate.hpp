//  Copyright (c) 2021 Srinivas Yadav
//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/generate.hpp>
#include <hpx/parallel/datapar/handle_local_exceptions.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/loop.hpp>
#include <hpx/parallel/util/result_types.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    HPX_CXX_CORE_EXPORT template <typename Iterator, typename Packs>
    struct datapar_generate_helper
    {
        using iterator_type = std::decay_t<Iterator>;
        using value_type = std::iterator_traits<iterator_type>::value_type;
        using V = traits::datapar_pack_t<Packs, value_type>;

        template <typename Iter, typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static Iter call(
            Iter first, std::size_t count, F&& f)
        {
            constexpr bool datapar_compatible =
                util::detail::iterator_datapar_compatible_v<Iter,
                    typename Packs::backend>;

            std::size_t len = count;
            if constexpr (datapar_compatible && Packs::lanes != 1)
            {
                for (/* */;
                    len != 0 && !util::detail::is_pack_aligned<V>(first); --len)
                {
                    *first++ = f.template operator()<value_type>();
                }

                constexpr std::size_t size = traits::vector_pack_size_v<V>;
                for (/* */; len >= size; len -= size)
                {
                    auto tmp = f.template operator()<V>();
                    traits::vector_pack_store<V, value_type>::aligned(
                        tmp, first);
                    std::advance(first, size);
                }
            }

            for (/* */; len != 0; --len)
            {
                *first++ = f.template operator()<value_type>();
            }

            return first;
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT struct datapar_generate
    {
        template <typename ExPolicy, typename Iter, typename Sent, typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static Iter call(
            ExPolicy&&, Iter first, Sent last, F&& f)
        {
            using packs = traits::policy_datapar_packs_t<ExPolicy>;

            std::size_t count = hpx::parallel::detail::distance(first, last);
            return datapar_generate_helper<Iter, packs>::call(
                first, count, HPX_FORWARD(F, f));
        }
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Iter hpx_invoke(
        sequential_generate_t, ExPolicy&& policy, Iter first, Sent last, F&& f)
    {
        return datapar_generate::call(
            HPX_FORWARD(ExPolicy, policy), first, last, HPX_FORWARD(F, f));
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT struct datapar_generate_n
    {
        template <typename ExPolicy, typename Iter, typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static Iter call(
            ExPolicy&&, Iter first, std::size_t count, F&& f)
        {
            using packs = traits::policy_datapar_packs_t<ExPolicy>;
            return datapar_generate_helper<Iter, packs>::call(
                first, count, HPX_FORWARD(F, f));
        }
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Iter hpx_invoke(sequential_generate_n_t,
        ExPolicy&& policy, Iter first, std::size_t count, F&& f)
    {
        return datapar_generate_n::call(
            HPX_FORWARD(ExPolicy, policy), first, count, HPX_FORWARD(F, f));
    }
}    // namespace hpx::parallel::detail

#endif
