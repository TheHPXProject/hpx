//  Copyright (c) 2017-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/datastructures/optional.hpp>
#include <hpx/modules/serialization.hpp>

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <utility>
#endif

namespace hpx::serialization {

    HPX_CXX_CORE_EXPORT template <typename T>
    void save(output_archive& ar, hpx::optional<T> const& o, unsigned)
    {
        bool const valid = bool(o);
        ar << valid;
        if (valid)
        {
            // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
            ar << *o;
        }
    }

    HPX_CXX_CORE_EXPORT template <typename T>
    void load(input_archive& ar, hpx::optional<T>& o, unsigned)
    {
        bool valid = false;
        ar >> valid;
        if (!valid)
        {
            o.reset();
            return;
        }

        T value;
        ar >> value;
        o.emplace(HPX_MOVE(value));
    }

    HPX_SERIALIZATION_SPLIT_FREE_TEMPLATE(
        (template <typename T>), (hpx::optional<T>) )
}    // namespace hpx::serialization

namespace hpx::traits {

    template <typename T>
    struct needs_preprocessing<hpx::optional<T>>
      : std::bool_constant<needs_preprocessing_v<T>>
    {
        static constexpr bool call(hpx::optional<T> const& o) noexcept
        {
            return o.has_value() && needs_preprocessing_for(*o);
        }
    };
}    // namespace hpx::traits
