//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#include <new>
#include <type_traits>
#endif

namespace hpx::util {

    // An allocator that default-initializes the objects it constructs without
    // arguments instead of value-initializing them: it leaves the memory of a
    // trivial type (such as char) as it is. A std::vector using it doesn't
    // zero the elements resize() adds.
    HPX_CXX_CORE_EXPORT template <typename T,
        typename Allocator = std::allocator<T>>
    class default_init_allocator : public Allocator
    {
        using traits = std::allocator_traits<Allocator>;

    public:
        template <typename U>
        struct rebind
        {
            using other = default_init_allocator<U,
                typename traits::template rebind_alloc<U>>;
        };

        using Allocator::Allocator;

        default_init_allocator() = default;

        template <typename U, typename OtherAllocator>
        // NOLINTNEXTLINE(google-explicit-constructor)
        default_init_allocator(
            default_init_allocator<U, OtherAllocator> const& other) noexcept
          : Allocator(static_cast<OtherAllocator const&>(other))
        {
        }

        // wraps an allocator of the base type, for
        // select_on_container_copy_construction
        explicit default_init_allocator(Allocator const& alloc) noexcept
          : Allocator(alloc)
        {
        }

        // A container copied with this allocator keeps it: the base
        // allocator's choice (std::pmr::polymorphic_allocator chooses a
        // default-constructed one, for instance), wrapped again. The one
        // inherited from the base would return the base type, which the
        // container can't use.
        [[nodiscard]] default_init_allocator
        select_on_container_copy_construction() const
        {
            return default_init_allocator(
                traits::select_on_container_copy_construction(
                    static_cast<Allocator const&>(*this)));
        }

        template <typename U>
        void construct(U* p) noexcept(
            std::is_nothrow_default_constructible_v<U>)
        {
            ::new (static_cast<void*>(p)) U;
        }

        template <typename U, typename... Ts>
        void construct(U* p, Ts&&... ts)
        {
            traits::construct(
                static_cast<Allocator&>(*this), p, HPX_FORWARD(Ts, ts)...);
        }

        // Destroys the element itself, as std::allocator_traits does for an
        // allocator without destroy: the one inherited from the base would be
        // deprecated (std::pmr::polymorphic_allocator's, since C++20) and
        // does nothing else.
        template <typename U>
        void destroy(U* p) noexcept(std::is_nothrow_destructible_v<U>)
        {
            std::destroy_at(p);
        }
    };
}    // namespace hpx::util
