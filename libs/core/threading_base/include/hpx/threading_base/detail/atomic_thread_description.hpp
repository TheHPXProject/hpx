//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_THREAD_DESCRIPTION)

#include <hpx/modules/tracing.hpp>
#include <hpx/modules/type_support.hpp>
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
    // retried if it overlaps a store. The sequence word holds the data type in
    // its low byte, so the type is validated with the number, and the number
    // has 56 bits: a load that stalls can't see it come back to the same value.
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
                std::uint64_t const seq = seq_.load(std::memory_order_acquire);
                if ((seq & store_in_progress) != 0)
                {
                    HPX_SMT_PAUSE;    // a store is in progress
                    continue;
                }

                read(seq, desc);

                hpx::atomic_thread_fence(std::memory_order_acquire);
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
            std::uint64_t const seq = begin_store();

            // no other store runs, the fields can't change while being read
            thread_description old_desc;
            read(seq, old_desc);
            write(desc);

            end_store(seq, desc.data_.type_);
            return old_desc;
        }

        // Like exchange, but leaves the stored fields alone if they are equal
        // to the given ones already (mostly the case for the LCO description,
        // set on every suspension).
        thread_description exchange_if_changed(
            thread_description const& desc) noexcept
        {
            std::uint64_t const seq = begin_store();

            thread_description old_desc;
            read(seq, old_desc);
            if (old_desc.data_.type_ != desc.data_.type_ ||
                value_of(old_desc) != value_of(desc) ||
                !same_handle(old_desc.desc_tracing_, desc.desc_tracing_))
            {
                write(desc);
            }

            end_store(seq, desc.data_.type_);
            return old_desc;
        }

        void store(thread_description const& desc) noexcept
        {
            std::uint64_t const seq = begin_store();
            write(desc);
            end_store(seq, desc.data_.type_);
        }

    private:
        // the low byte of the sequence word is the data type, the sequence
        // number starts above it, its lowest bit is set while a store runs
        static constexpr std::uint64_t type_mask = 0xff;
        static constexpr std::uint64_t store_in_progress = 0x100;
        static_assert(sizeof(data_type) == 1);

        // Claims the sequence number for a store (makes it odd), returns the
        // sequence word it had.
        std::uint64_t begin_store() noexcept
        {
            std::uint64_t seq = seq_.load(std::memory_order_relaxed);
            while ((seq & store_in_progress) != 0 ||
                !seq_.compare_exchange_weak(seq, seq + store_in_progress,
                    std::memory_order_acquire, std::memory_order_relaxed))
            {
                if ((seq & store_in_progress) != 0)
                {
                    HPX_SMT_PAUSE;    // another store is in progress
                    seq = seq_.load(std::memory_order_relaxed);
                }
            }

            // the fields are written after the odd sequence number is visible
            hpx::atomic_thread_fence(std::memory_order_release);
            return seq;
        }

        // Publishes the next even sequence number with the stored data type.
        void end_store(std::uint64_t const seq, data_type const type) noexcept
        {
            seq_.store(((seq & ~type_mask) + 2 * store_in_progress) |
                    static_cast<std::uint64_t>(type),
                std::memory_order_release);
        }

        void write(thread_description const& desc) noexcept
        {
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

        void read(
            std::uint64_t const seq, thread_description& desc) const noexcept
        {
            auto& data = desc.data_;
            data.type_ = static_cast<data_type>(seq & type_mask);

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

        std::atomic<std::uint64_t> seq_{
            static_cast<std::uint64_t>(data_type::description)};
        std::atomic<std::uintptr_t> value_{0};
        std::atomic<annotation_handle> handle_{};
    };
}    // namespace hpx::threads::detail

#endif    // HPX_HAVE_THREAD_DESCRIPTION
