//  Copyright (c) 2019 Jan Melech
//  Copyright (c) 2022-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if !defined(HPX_HAVE_CXX26_REFLECTION)

#include <hpx/serialization/brace_initializable_fwd.hpp>
#include <hpx/serialization/detail/struct_members.hpp>
#include <hpx/serialization/serialization_fwd.hpp>
#include <hpx/serialization/std_tuple.hpp>
#include <hpx/serialization/traits/brace_initializable_traits.hpp>

#include <cstddef>

namespace hpx::serialization {

    HPX_CXX_CORE_EXPORT template <typename Archive, typename T>
    void serialize_struct(Archive& archive, T& t, unsigned int const version,
        hpx::traits::detail::size<0>)
    {
        serialize(archive, t, version);
    }

    HPX_CXX_CORE_EXPORT template <typename Archive, typename T, std::size_t N>
    void serialize_struct(Archive& archive, T& t, unsigned int const version,
        hpx::traits::detail::size<N> arity)
    {
        detail::struct_members(
            t, arity, [&](auto&& data) { serialize(archive, data, version); });
    }

    HPX_CXX_CORE_EXPORT template <typename Archive, typename T>
    void serialize_struct(Archive& ar, T& t, unsigned int const version)
    {
        serialize_struct(ar, t, version, hpx::traits::detail::arity<T>());
    }
}    // namespace hpx::serialization

#endif
