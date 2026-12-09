//  Copyright (c) 2019 Agustin Berge
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <typeinfo>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::util {

    HPX_CXX_CORE_EXPORT class HPX_ALWAYS_EXPORT bad_lexical_cast
      : public std::bad_cast
    {
    public:
        bad_lexical_cast() noexcept
          : source(&typeid(void))
          , target(&typeid(void))
        {
        }

        [[nodiscard]] char const* what() const noexcept override;

        ~bad_lexical_cast() noexcept override;

        bad_lexical_cast(std::type_info const& source_type_arg,
            std::type_info const& target_type_arg) noexcept
          : source(&source_type_arg)
          , target(&target_type_arg)
        {
        }

        [[nodiscard]] std::type_info const& source_type() const noexcept
        {
            return *source;
        }

        [[nodiscard]] std::type_info const& target_type() const noexcept
        {
            return *target;
        }

    private:
        std::type_info const* source;
        std::type_info const* target;
    };

    namespace detail {

        HPX_CXX_CORE_EXPORT [[noreturn]] HPX_CORE_EXPORT void
        throw_bad_lexical_cast(std::type_info const& source_type,
            std::type_info const& target_type);

        HPX_CXX_CORE_EXPORT template <typename Source, typename Target>
        [[noreturn]] Target throw_bad_lexical_cast()
        {
            detail::throw_bad_lexical_cast(typeid(Source), typeid(Target));
        }
    }    // namespace detail
}    // namespace hpx::util

#include <hpx/config/warnings_suffix.hpp>
