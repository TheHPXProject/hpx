//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#include <new>
#endif

namespace hpx::serialization::detail {

    // Holds the container of an archive in the archive itself: creating an
    // archive doesn't allocate it. Base is the erased container the archive
    // uses, StorageSize the size of the largest container it creates.
    HPX_CXX_CORE_EXPORT template <typename Base, std::size_t StorageSize>
    class container_holder
    {
    public:
        container_holder() = default;
        container_holder(container_holder const&) = delete;
        container_holder(container_holder&&) = delete;
        container_holder& operator=(container_holder const&) = delete;
        container_holder& operator=(container_holder&&) = delete;

        ~container_holder()
        {
            if (container_ != nullptr)
            {
                std::destroy_at(container_);
            }
        }

        template <typename T, typename... Ts>
        void emplace(Ts&&... ts)
        {
            static_assert(sizeof(T) <= StorageSize &&
                    alignof(T) <= alignof(std::max_align_t),
                "the container doesn't fit into the archive");

            HPX_ASSERT(container_ == nullptr);
            container_ =
                ::new (static_cast<void*>(storage_)) T(HPX_FORWARD(Ts, ts)...);
        }

        [[nodiscard]] Base* operator->() const noexcept
        {
            return container_;
        }

    private:
        alignas(std::max_align_t) std::byte storage_[StorageSize];
        Base* container_ = nullptr;
    };
}    // namespace hpx::serialization::detail
