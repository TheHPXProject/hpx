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
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#endif

namespace hpx::threads::detail {

    // Holds a thread description without a lock (a sequence lock). Only one
    // thread may store at a time: the thread the description belongs to, or
    // any thread while that thread doesn't run. Any thread may load, a load
    // that overlaps a store is retried.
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

        // Stores the given description, returns the one stored before. Only
        // the single writer may call this.
        thread_description exchange(thread_description const& desc) noexcept
        {
            // nothing else stores, so the fields can't change while being read
            thread_description old_desc;
            read(old_desc);

            store(desc);
            return old_desc;
        }

        // Like exchange, but leaves the stored description alone if it has
        // the same kind and name (or address) already, keeping its tracing
        // handle: for a description whose handle isn't used (the LCO
        // description, set on every suspension, mostly to the same name).
        // Only the single writer may call this.
        thread_description exchange_name(
            thread_description const& desc) noexcept
        {
            thread_description old_desc;
            read(old_desc);

            if (old_desc.data_.type_ != desc.data_.type_ ||
                value_of(old_desc) != value_of(desc))
            {
                store(desc);
            }
            return old_desc;
        }

        // Only the single writer may call this.
        void store(thread_description const& desc) noexcept
        {
            std::uint32_t const seq = seq_.load(std::memory_order_relaxed);
            seq_.store(seq + 1, std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_release);

            type_.store(desc.data_.type_, std::memory_order_relaxed);
            value_.store(value_of(desc), std::memory_order_relaxed);
            handle_.store(desc.desc_tracing_, std::memory_order_relaxed);

            seq_.store(seq + 2, std::memory_order_release);
        }

    private:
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
