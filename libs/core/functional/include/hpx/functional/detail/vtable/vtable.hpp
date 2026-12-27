//  Copyright (c) 2011 Thomas Heller
//  Copyright (c) 2013-2025 Hartmut Kaiser
//  Copyright (c) 2014-2015 Agustin Berge
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#include <new>
#include <type_traits>
#endif

namespace hpx::util::detail {

    ///////////////////////////////////////////////////////////////////////////
    template <typename T>
    struct construct_vtable
    {
    };

    template <typename VTable, typename T>
    struct vtables
    {
        static constexpr VTable instance =
            VTable(detail::construct_vtable<T>());
    };

    template <typename VTable, typename T>
    constexpr VTable const* get_vtable() noexcept
    {
        static_assert(
            !std::is_reference_v<T>, "T shall have no ref-qualifiers");

        return &vtables<VTable, T>::instance;
    }

    ///////////////////////////////////////////////////////////////////////////
    struct vtable
    {
        template <typename T>
        static T& get(void* obj) noexcept
        {
            return *reinterpret_cast<T*>(obj);
        }

        template <typename T>
        static T const& get(void const* obj) noexcept
        {
            return *reinterpret_cast<T const*>(obj);
        }

        // A target is stored in the small buffer only if it fits, if it is
        // not over-aligned for the buffer (which is aligned like a pointer),
        // and if it can be relocated without throwing (the move operations
        // of the function objects are noexcept). Otherwise it is stored on
        // the heap.
        template <typename T>
        [[nodiscard]] static constexpr bool is_stored_locally(
            std::size_t storage_size) noexcept
        {
            return sizeof(T) <= storage_size && alignof(T) <= alignof(void*) &&
                (std::is_nothrow_move_constructible_v<T> ||
                    hpx::experimental::is_trivially_relocatable_v<T>);
        }

        template <typename T>
        static void* allocate(void* storage, std::size_t storage_size)
        {
            using storage_t = hpx::aligned_storage_t<sizeof(T), alignof(T)>;

            if (!is_stored_locally<T>(storage_size))
            {
                return new storage_t;
            }
            return storage;
        }

        template <typename T>
        static void _deallocate(
            void* obj, std::size_t storage_size, bool destroy) noexcept
        {
            using storage_t = hpx::aligned_storage_t<sizeof(T), alignof(T)>;

            if (destroy)
            {
                std::destroy_at(std::addressof(get<T>(obj)));
            }

            if (!is_stored_locally<T>(storage_size))
            {
                delete static_cast<storage_t*>(obj);
            }
        }
        void (*deallocate)(void*, std::size_t storage_size, bool) noexcept;

        // Moves the target in the small buffer src to the small buffer dst
        // and destroys it in src.
        template <typename T>
        static void _relocate(void* dst, void* src) noexcept
        {
            T& obj = get<T>(src);
            ::new (dst) T(HPX_MOVE(obj));
            std::destroy_at(std::addressof(obj));
        }

        // nullptr if copying the bytes of the small buffer relocates the
        // target (it is trivially relocatable); used only for targets that
        // are stored in the small buffer
        void (*relocate)(void* dst, void* src) noexcept;

        template <typename T>
        explicit constexpr vtable(construct_vtable<T>) noexcept
          : deallocate(&vtable::_deallocate<T>)
          , relocate(get_relocate<T>())
        {
        }

    private:
        using relocate_type = void (*)(void*, void*) noexcept;

        template <typename T>
        static constexpr relocate_type get_relocate() noexcept
        {
            if constexpr (!hpx::experimental::is_trivially_relocatable_v<T> &&
                std::is_nothrow_move_constructible_v<T>)
            {
                return &vtable::_relocate<T>;
            }
            else
            {
                return nullptr;
            }
        }
    };
}    // namespace hpx::util::detail
