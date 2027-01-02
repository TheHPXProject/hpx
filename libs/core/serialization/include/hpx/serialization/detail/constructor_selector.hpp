//  Copyright (c) 2021-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0.
//  See accompanying file LICENSE_1_0.txt or copy at
//  http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/serialization/detail/non_default_constructible.hpp>
#include <hpx/serialization/serialization_fwd.hpp>
#include <hpx/serialization/serialize.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#include <type_traits>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::serialization::detail {

    HPX_CXX_CORE_EXPORT template <typename T>
    class constructor_selector
    {
    public:
        static T create(input_archive& ar)
        {
            if constexpr (std::is_default_constructible_v<T>)
            {
                T t;
                ar.load(t);
                return t;
            }
            else
            {
                using storage_type =
                    hpx::aligned_storage_t<sizeof(T), alignof(T)>;

                storage_type storage;
                T* t = reinterpret_cast<T*>(&storage);
                load_construct_data(ar, t, 0);

                // destroy the object, also if loading its data throws
                struct destroy
                {
                    void operator()(T* p) const noexcept
                    {
                        std::destroy_at(p);
                    }
                };
                std::unique_ptr<T, destroy> const guard(t);

                ar.load(*t);

                // zero-copy chunks may still have to be received into memory
                // owned by the object, a copy would not see that data
                return HPX_MOVE(*t);
            }
        }
    };
}    // namespace hpx::serialization::detail

#include <hpx/config/warnings_suffix.hpp>
