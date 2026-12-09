//  Copyright (c) 2020 Hartmut Kaiser
//  Copyright (c) 2021 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/algorithms/traits/pointer_category.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>

#include <cstddef>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <array>
#include <bit>
#include <iterator>
#include <memory>
#include <type_traits>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // Whether fill may store the value with memset where all its bytes are
    // the same (see hpx::traits::pointer_fill_category).
    HPX_CXX_CORE_EXPORT template <typename Iter, typename T>
    inline constexpr bool fill_memset_category_v =
        std::is_same_v<hpx::traits::pointer_fill_category_t<Iter, T>,
            hpx::traits::trivially_copyable_pointer_tag>;

    // The byte memset stores for the value, converted to the element type of
    // Iter, where the iterator and the types allow it (see
    // fill_memset_category_v) and all bytes of the converted value are the
    // same, as for any value of a 1-byte type and for zero; -1 otherwise.
    HPX_CXX_CORE_EXPORT template <typename Iter, typename T>
    constexpr int fill_memset_byte([[maybe_unused]] T const& value) noexcept
    {
        if constexpr (fill_memset_category_v<Iter, T>)
        {
            using value_type = std::iter_value_t<Iter>;
            auto const bytes =
                std::bit_cast<std::array<unsigned char, sizeof(value_type)>>(
                    static_cast<value_type>(value));
            if (!std::ranges::all_of(
                    bytes, [&](unsigned char b) { return b == bytes[0]; }))
            {
                return -1;
            }
            return bytes[0];
        }
        else
        {
            return -1;
        }
    }

    // Stores count copies of the value, converted to the element type, at
    // first with memset where it can (see fill_memset_byte); returns whether
    // it did. The sequential fill and fill_n and their datapar kernels try
    // this first.
    HPX_CXX_CORE_EXPORT template <typename Iter, typename T>
    constexpr bool fill_n_memset([[maybe_unused]] Iter first,
        [[maybe_unused]] std::size_t count,
        [[maybe_unused]] T const& value) noexcept
    {
        if constexpr (fill_memset_category_v<Iter, T>)
        {
            // nothing to store, and the value is not converted (it may not
            // fit into the element type)
            if (count == 0)
            {
                return true;
            }

            int const byte = fill_memset_byte<Iter>(value);
            if (byte < 0)
            {
                return false;
            }

            std::memset(std::addressof(*first), byte,
                count * sizeof(std::iter_value_t<Iter>));
            return true;
        }
        else
        {
            return false;
        }
    }

    // The same for the range [first, last), which memset can fill only if
    // its size is known. (Not noexcept: the subtraction of a sentinel may
    // throw. It is done only where memset may store the value.)
    HPX_CXX_CORE_EXPORT template <typename Iter, typename Sent, typename T>
    constexpr bool fill_memset([[maybe_unused]] Iter first,
        [[maybe_unused]] Sent last, [[maybe_unused]] T const& value)
    {
        if constexpr (fill_memset_category_v<Iter, T> &&
            std::sized_sentinel_for<Sent, Iter>)
        {
            return fill_n_memset(
                first, static_cast<std::size_t>(last - first), value);
        }
        else
        {
            return false;
        }
    }

    HPX_CXX_CORE_EXPORT template <typename Iter, typename Sent, typename T>
    constexpr Iter sequential_fill_helper(Iter first, Sent last, T const& value)
    {
        if (fill_memset(first, last, value))
        {
            return std::ranges::next(first, last);
        }

        for (; first != last; ++first)
        {
            *first = value;
        }
        return first;
    }

    // The dispatch points are templates on the kind of the policy only (see
    // policy_kind_t): the datapar overloads (see datapar/fill.hpp) ask it
    // whether it is a vectorpack policy and for its lane count.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_fill_t final
      : hpx::detail::tag_dispatch<sequential_fill_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename Iter, typename Sent, typename T>
        static constexpr Iter invoke_default(
            Iter first, Sent last, T const& value)
        {
            return sequential_fill_helper(first, last, value);
        }
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_fill_t<policy_kind_t<ExPolicy>>
        sequential_fill = sequential_fill_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename T>
    HPX_HOST_DEVICE HPX_FORCEINLINE Iter sequential_fill(
        Iter first, Sent last, T const& value)
    {
        return sequential_fill_t<policy_kind_t<ExPolicy>>{}(first, last, value);
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Iter, typename T>
    constexpr Iter sequential_fill_n_helper(
        Iter first, std::size_t count, T const& value)
    {
        if (fill_n_memset(first, count, value))
        {
            return std::next(
                first, static_cast<std::iter_difference_t<Iter>>(count));
        }

        if constexpr (std::is_volatile_v<T>)
        {
            // element-wise (MSVC's std::fill_n passes the value to memcmp,
            // which doesn't take a pointer to volatile)
            for (; count != 0; --count, ++first)
            {
                *first = value;
            }
            return first;
        }
        else
        {
            return std::fill_n(first, count, value);
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_fill_n_t final
      : hpx::detail::tag_dispatch<sequential_fill_n_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename Iter, typename T>
        static constexpr Iter invoke_default(
            Iter first, std::size_t count, T const& value)
        {
            return sequential_fill_n_helper(first, count, value);
        }
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_fill_n_t<policy_kind_t<ExPolicy>>
        sequential_fill_n = sequential_fill_n_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename T>
    HPX_HOST_DEVICE HPX_FORCEINLINE Iter sequential_fill_n(
        Iter first, std::size_t count, T const& value)
    {
        return sequential_fill_n_t<policy_kind_t<ExPolicy>>{}(
            first, count, value);
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    // The loop body of the parallel fill and fill_n: stores the value into a
    // part as the sequential fill_n does for the policy (memset, a datapar
    // kernel or the element-wise loop). A type of its own, so that the
    // number of elements a call handles can be given for the datapar kernel
    // (see datapar/fill.hpp). The value is kept decayed, so that a string
    // literal is stored as a pointer, as std::fill does.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename T>
    struct fill_n_iteration
    {
        std::decay_t<T const&> value_;

        template <typename Iter>
        Iter operator()(Iter part_begin, std::size_t part_size) const
        {
            return sequential_fill_n<ExPolicy>(part_begin, part_size, value_);
        }
    };
}    // namespace hpx::parallel::detail
