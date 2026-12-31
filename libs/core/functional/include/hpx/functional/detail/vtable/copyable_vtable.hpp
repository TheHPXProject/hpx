//  Copyright (c) 2011 Thomas Heller
//  Copyright (c) 2013-2025 Hartmut Kaiser
//  Copyright (c) 2014-2015 Agustin Berge
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/functional/detail/vtable/vtable.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#endif

namespace hpx::util::detail {

    struct copyable_vtable
    {
        template <typename T>
        static void* _copy(void* storage, std::size_t storage_size,
            void const* src, bool destroy)
        {
            if (destroy)
            {
                // reuse the storage of the destroyed target
                std::destroy_at(std::addressof(vtable::get<T>(storage)));
                // NOLINTNEXTLINE(bugprone-multi-level-implicit-pointer-conversion)
                return ::new (storage) T(vtable::get<T>(src));
            }

            // frees the heap buffer if the copy constructor throws
            return vtable::construct<T>(
                storage, storage_size, vtable::get<T>(src));
        }
        void* (*copy)(void*, std::size_t, void const*, bool) = nullptr;

        explicit constexpr copyable_vtable(std::nullptr_t) noexcept {}

        template <typename T>
        explicit constexpr copyable_vtable(construct_vtable<T>) noexcept
          : copy(&copyable_vtable::_copy<T>)
        {
        }
    };
}    // namespace hpx::util::detail
