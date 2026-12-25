//  Copyright (c) 2016-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/serialization/serialization_fwd.hpp>

#include <hpx/config.hpp>
#include <hpx/serialization/traits/needs_preprocessing.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <bitset>
#endif
#include <climits>
#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <type_traits>
#endif

namespace hpx::serialization {

    HPX_CXX_CORE_EXPORT template <std::size_t N>
    void serialize(input_archive& ar, std::bitset<N>& d, unsigned)
    {
        if constexpr (N <= CHAR_BIT * sizeof(std::uint64_t))
        {
            std::uint64_t bits;
            ar >> bits;
            d = std::bitset<N>(bits);
        }
        else
        {
            std::string bits;
            ar >> bits;
            d = std::bitset<N>(bits);
        }
    }

    HPX_CXX_CORE_EXPORT template <std::size_t N>
    void serialize(output_archive& ar, std::bitset<N> const& bs, unsigned)
    {
        if constexpr (N <= CHAR_BIT * sizeof(std::uint64_t))
        {
            std::uint64_t const bits = bs.to_ullong();
            ar << bits;
        }
        else
        {
            std::string const bits = bs.to_string();
            ar << bits;
        }
    }
}    // namespace hpx::serialization

namespace hpx::traits {

    template <std::size_t N>
    struct needs_preprocessing<std::bitset<N>> : std::false_type
    {
    };
}    // namespace hpx::traits
