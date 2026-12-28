//  Copyright (c) 2007-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/serialization/macros.hpp>
#include <hpx/serialization/serialization_fwd.hpp>
#include <hpx/serialization/traits/needs_preprocessing.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <functional>
#include <type_traits>
#endif

namespace hpx::util {

    HPX_CXX_CORE_EXPORT enum class exception_type {
        // unknown exception
        unknown_exception = 0,

        // standard exceptions
        std_runtime_error = 1,
        std_invalid_argument = 2,
        std_out_of_range = 3,
        std_logic_error = 4,
        std_bad_alloc = 5,
        std_bad_cast = 6,
        std_bad_typeid = 7,
        std_bad_exception = 8,
        std_exception = 9,

        // boost::system::system_error
        boost_system_error = 10,

        // hpx::exception
        hpx_exception = 11,
        hpx_thread_interrupted_exception = 12,

#if ASIO_HAS_BOOST_THROW_EXCEPTION != 0
        // boost exceptions
        boost_exception = 13,
#endif

        std_system_error = 14
    };
}    // namespace hpx::util

///////////////////////////////////////////////////////////////////////////////
namespace hpx::serialization {

    namespace detail {

        HPX_CXX_CORE_EXPORT using save_custom_exception_handler_type =
            std::function<void(hpx::serialization::output_archive&,
                std::exception_ptr const&, unsigned int)>;
        HPX_CXX_CORE_EXPORT using load_custom_exception_handler_type =
            std::function<void(hpx::serialization::input_archive&,
                std::exception_ptr&, unsigned int)>;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void
        set_save_custom_exception_handler(save_custom_exception_handler_type f);
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void
        set_load_custom_exception_handler(load_custom_exception_handler_type f);
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Archive>
    HPX_CORE_EXPORT void save(
        Archive& ar, std::exception_ptr const& e, unsigned int);

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Archive>
    HPX_CORE_EXPORT void load(Archive& ar, std::exception_ptr& e, unsigned int);

    HPX_SERIALIZATION_SPLIT_FREE(HPX_CXX_CORE_EXPORT, std::exception_ptr)
}    // namespace hpx::serialization

namespace hpx::traits {

    // the handler the runtime installs (save_custom_exception) writes the
    // exception's type, message and location: strings and numbers. A handler
    // of one's own that saves an id_type makes the optimistic save give up,
    // and the parcel takes both passes.
    template <>
    struct needs_preprocessing<std::exception_ptr> : std::false_type
    {
    };
}    // namespace hpx::traits
