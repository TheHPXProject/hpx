//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_THREAD_DESCRIPTION)

#include <hpx/modules/tracing.hpp>
#include <hpx/threading_base/thread_description.hpp>

#include <cstdint>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <type_traits>
#endif

namespace hpx::threads::detail {

    // Holds a thread description in a sequence lock: a store claims the
    // sequence number (stores are serialized), a load doesn't write and is
    // retried if it overlaps a store.
    HPX_CXX_CORE_EXPORT class atomic_thread_description
    {
        using data_type = thread_description::data_type;
        using annotation_handle = hpx::tracing::annotation_handle;

    public:
        atomic_thread_description() noexcept
        {
            store(thread_description());
        }

        explicit atomic_thread_description(
            thread_description const& desc) noexcept
        {
            store(desc);
        }

        atomic_thread_description(atomic_thread_description const&) = delete;
        atomic_thread_description(atomic_thread_description&&) = delete;
        atomic_thread_description& operator=(
            atomic_thread_description const&) = delete;
        atomic_thread_description& operator=(
            atomic_thread_description&&) = delete;

        ~atomic_thread_description() = default;

        [[nodiscard]] thread_description load() const noexcept
        {
            thread_description desc;
            while (true)
            {
                std::uint32_t const seq = seq_.load(std::memory_order_acquire);
                if (seq & 1)
                {
                    HPX_SMT_PAUSE;    // a store is in progress
                    continue;
                }

                read(desc);

                std::atomic_thread_fence(std::memory_order_acquire);
                if (seq_.load(std::memory_order_relaxed) == seq)
                {
                    break;
                }
            }
            return desc;
        }

        // Stores the given description, returns the one stored before.
        thread_description exchange(thread_description const& desc) noexcept
        {
            std::uint32_t const seq = begin_store();

            // no other store runs, the fields can't change while being read
            thread_description old_desc;
            read(old_desc);
            write(desc);

            end_store(seq);
            return old_desc;
        }

        // Like exchange, but leaves the stored fields alone if they are equal
        // to the given ones already (mostly the case for the LCO description,
        // set on every suspension).
        thread_description exchange_if_changed(
            thread_description const& desc) noexcept
        {
            std::uint32_t const seq = begin_store();

            thread_description old_desc;
            read(old_desc);
            if (old_desc.data_.type_ != desc.data_.type_ ||
                value_of(old_desc) != value_of(desc) ||
                !same_handle(old_desc.desc_tracing_, desc.desc_tracing_))
            {
                write(desc);
            }

            end_store(seq);
            return old_desc;
        }

        void store(thread_description const& desc) noexcept
        {
            std::uint32_t const seq = begin_store();
            write(desc);
            end_store(seq);
        }

    private:
        // Claims the sequence number for a store (makes it odd), returns the
        // even number it had.
        std::uint32_t begin_store() noexcept
        {
            std::uint32_t seq = seq_.load(std::memory_order_relaxed);
            while ((seq & 1) != 0 ||
                !seq_.compare_exchange_weak(seq, seq + 1,
                    std::memory_order_acquire, std::memory_order_relaxed))
            {
                if ((seq & 1) != 0)
                {
                    HPX_SMT_PAUSE;    // another store is in progress
                    seq = seq_.load(std::memory_order_relaxed);
                }
            }

            // the fields are written after the odd sequence number is visible
            std::atomic_thread_fence(std::memory_order_release);
            return seq;
        }

        void end_store(std::uint32_t const seq) noexcept
        {
            seq_.store(seq + 2, std::memory_order_release);
        }

        void write(thread_description const& desc) noexcept
        {
            type_.store(desc.data_.type_, std::memory_order_relaxed);
            value_.store(value_of(desc), std::memory_order_relaxed);
            handle_.store(desc.desc_tracing_, std::memory_order_relaxed);
        }

        // a template, so only the branch for the tracing backend in use is
        // instantiated
        template <typename Handle>
        static bool same_handle(Handle const& lhs, Handle const& rhs) noexcept
        {
            if constexpr (std::is_empty_v<Handle>)
            {
                return true;
            }
            else
            {
                static_assert(std::has_unique_object_representations_v<Handle>);
                return std::memcmp(&lhs, &rhs, sizeof(Handle)) == 0;
            }
        }

        static std::uintptr_t value_of(thread_description const& desc) noexcept
        {
            auto const& data = desc.data_;
            return data.type_ == data_type::description ?
                reinterpret_cast<std::uintptr_t>(data.desc_) :
                data.addr_;
        }

        void read(thread_description& desc) const noexcept
        {
            auto& data = desc.data_;
            data.type_ = type_.load(std::memory_order_relaxed);

            std::uintptr_t const value = value_.load(std::memory_order_relaxed);
            if (data.type_ == data_type::description)
            {
                data.desc_ = reinterpret_cast<char const*>(value);
            }
            else
            {
                data.addr_ = value;
            }

            desc.desc_tracing_ = handle_.load(std::memory_order_relaxed);
        }

        std::atomic<std::uint32_t> seq_{0};
        std::atomic<data_type> type_{data_type::description};
        std::atomic<std::uintptr_t> value_{0};
        std::atomic<annotation_handle> handle_{};
    };
}    // namespace hpx::threads::detail

#endif    // HPX_HAVE_THREAD_DESCRIPTION
