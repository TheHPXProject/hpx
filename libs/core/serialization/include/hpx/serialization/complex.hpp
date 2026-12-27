//  Copyright (c) 2015 Agustin Berge
//  Copyright (c) 2021-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/serialization/detail/to_size.hpp>
#include <hpx/serialization/serialization_fwd.hpp>
#include <hpx/serialization/traits/is_bitwise_serializable.hpp>
#include <hpx/serialization/traits/is_not_bitwise_serializable.hpp>
#include <hpx/serialization/traits/needs_preprocessing.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <complex>
#include <type_traits>
#endif

namespace hpx::serialization {

    HPX_CXX_CORE_EXPORT template <typename T>
    void serialize(input_archive& ar, std::complex<T>& c, unsigned)
    {
        T real, imag;
        ar >> real >> imag;
        c.real(real);
        c.imag(imag);
    }

    HPX_CXX_CORE_EXPORT template <typename T>
    void serialize(output_archive& ar, std::complex<T> const& c, unsigned)
    {
        ar << c.real() << c.imag();
    }

    namespace detail {

        template <typename T>
        inline constexpr bool needs_full_size_v<std::complex<T>> =
            needs_full_size_v<T>;
    }    // namespace detail
}    // namespace hpx::serialization

namespace hpx::traits {

    template <typename T>
    struct is_bitwise_serializable<std::complex<T>>
      : is_bitwise_serializable<std::remove_const_t<T>>
    {
    };

    template <typename T>
    struct is_not_bitwise_serializable<std::complex<T>>
      : std::integral_constant<bool,
            !is_bitwise_serializable_v<std::complex<T>>>
    {
    };
}    // namespace hpx::traits

namespace hpx::traits {

    template <typename T>
    struct needs_preprocessing<std::complex<T>>
      : std::bool_constant<needs_preprocessing_v<T>>
    {
    };
}    // namespace hpx::traits
