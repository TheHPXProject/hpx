//  Copyright (c) 2014 Thomas Heller
//  Copyright (c) 2022-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/serialization/basic_archive.hpp>
#include <hpx/serialization/detail/to_size.hpp>
#include <hpx/serialization/serialization_fwd.hpp>
#include <hpx/serialization/traits/needs_preprocessing.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <type_traits>
#endif

namespace hpx::serialization {

    // load string
    HPX_CXX_CORE_EXPORT template <typename Char, typename CharTraits,
        typename Allocator>
    void serialize(input_archive& ar,
        std::basic_string<Char, CharTraits, Allocator>& s, unsigned)
    {
        std::uint64_t size = 0;
        ar >> size;    //-V128

        std::size_t const count = detail::to_size(size);

        // the characters are never sent as a zero-copy chunk
        if (count > bytes_left(ar) / sizeof(Char))
        {
            HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                "hpx::serialization::serialize",
                "archive data binary stream is too short for a string of {} "
                "characters",
                count);
        }

        s.clear();
        if (s.size() < count)
            s.resize(count);

        load_binary(ar, detail::array_of_fundamental_type_v<Char>, &s[0],
            count * sizeof(Char));
    }

    // save string
    HPX_CXX_CORE_EXPORT template <typename Char, typename CharTraits,
        typename Allocator>
    void serialize(output_archive& ar,
        std::basic_string<Char, CharTraits, Allocator> const& s, unsigned)
    {
        std::uint64_t const size = s.size();
        ar << size;
        save_binary(ar, detail::array_of_fundamental_type_v<Char>, s.data(),
            s.size() * sizeof(Char));
    }
}    // namespace hpx::serialization

namespace hpx::traits {

    template <typename Char, typename Traits, typename Allocator>
    struct needs_preprocessing<std::basic_string<Char, Traits, Allocator>>
      : std::false_type
    {
    };
}    // namespace hpx::traits
