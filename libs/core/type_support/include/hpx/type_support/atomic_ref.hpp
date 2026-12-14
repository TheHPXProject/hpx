//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/assertion.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>
#endif

#if !defined(HPX_HAVE_CXX20_ATOMIC_REF) &&                                     \
    !defined(HPX_HAVE_CXX_ATOMIC_BUILTINS)
#error "hpx::atomic_ref needs std::atomic_ref or the __atomic builtins"
#endif

namespace hpx {

#if defined(HPX_HAVE_CXX20_ATOMIC_REF)

    /// Atomic operations on an object that isn't atomic itself:
    /// std::atomic_ref where the standard library has it.
    HPX_CXX_CORE_EXPORT template <typename T>
    using atomic_ref = std::atomic_ref<T>;

#else

    namespace detail {

        HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr int atomic_ref_order(
            std::memory_order const order) noexcept
        {
            switch (order)
            {
            case std::memory_order_relaxed:
                return __ATOMIC_RELAXED;
            case std::memory_order_consume:
                return __ATOMIC_CONSUME;
            case std::memory_order_acquire:
                return __ATOMIC_ACQUIRE;
            case std::memory_order_release:
                return __ATOMIC_RELEASE;
            case std::memory_order_acq_rel:
                return __ATOMIC_ACQ_REL;
            default:
                return __ATOMIC_SEQ_CST;
            }
        }

        // the failure order of a compare-exchange given one order
        HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr std::memory_order
        atomic_ref_failure_order(std::memory_order const order) noexcept
        {
            if (order == std::memory_order_acq_rel)
            {
                return std::memory_order_acquire;
            }
            if (order == std::memory_order_release)
            {
                return std::memory_order_relaxed;
            }
            return order;
        }
    }    // namespace detail

    /// Atomic operations on an object that isn't atomic itself, for standard
    /// libraries without std::atomic_ref (libc++ before 19): the members of
    /// std::atomic_ref except wait and notify, on the compiler's __atomic
    /// builtins, for trivially copyable types of 1, 2, 4 or 8 bytes. The
    /// object must be aligned to required_alignment (as for std::atomic_ref);
    /// the builtins then compile to lock-free instructions, without calls
    /// into libatomic, and a type for which they wouldn't is rejected.
    HPX_CXX_CORE_EXPORT template <typename T>
    class atomic_ref
    {
        static_assert(std::is_trivially_copyable_v<T>,
            "hpx::atomic_ref needs a trivially copyable type");
        static_assert(sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4 ||
                sizeof(T) == 8,
            "hpx::atomic_ref supports types of 1, 2, 4 or 8 bytes");

    public:
        using value_type = T;

        static constexpr std::size_t required_alignment = sizeof(T) >
                alignof(T) ?
            sizeof(T) :
            alignof(T);

        static constexpr bool is_always_lock_free =
            __atomic_always_lock_free(sizeof(T), nullptr);

        static_assert(is_always_lock_free,
            "hpx::atomic_ref without std::atomic_ref needs a type the "
            "__atomic builtins handle with lock-free instructions");

        explicit atomic_ref(T& obj) noexcept
          : ptr_(std::addressof(obj))
        {
            HPX_ASSERT(
                reinterpret_cast<std::uintptr_t>(ptr_) % required_alignment ==
                0);
        }

        atomic_ref(atomic_ref const&) noexcept = default;
        atomic_ref& operator=(atomic_ref const&) = delete;

        T operator=(T desired) const noexcept
        {
            store(desired);
            return desired;
        }

        operator T() const noexcept
        {
            return load();
        }

        [[nodiscard]] bool is_lock_free() const noexcept
        {
            return __atomic_is_lock_free(sizeof(T), ptr_);
        }

        void store(T desired,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
        {
            __atomic_store(
                ptr_, std::addressof(desired), detail::atomic_ref_order(order));
        }

        [[nodiscard]] T load(std::memory_order const order =
                                 std::memory_order_seq_cst) const noexcept
        {
            T result;
            __atomic_load(
                ptr_, std::addressof(result), detail::atomic_ref_order(order));
            return result;
        }

        T exchange(T desired,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
        {
            T result;
            __atomic_exchange(ptr_, std::addressof(desired),
                std::addressof(result), detail::atomic_ref_order(order));
            return result;
        }

        bool compare_exchange_weak(T& expected, T desired,
            std::memory_order const success,
            std::memory_order const failure) const noexcept
        {
            return __atomic_compare_exchange(ptr_, std::addressof(expected),
                std::addressof(desired), true,
                detail::atomic_ref_order(success),
                detail::atomic_ref_order(failure));
        }

        bool compare_exchange_weak(T& expected, T desired,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
        {
            return compare_exchange_weak(expected, desired, order,
                detail::atomic_ref_failure_order(order));
        }

        bool compare_exchange_strong(T& expected, T desired,
            std::memory_order const success,
            std::memory_order const failure) const noexcept
        {
            return __atomic_compare_exchange(ptr_, std::addressof(expected),
                std::addressof(desired), false,
                detail::atomic_ref_order(success),
                detail::atomic_ref_order(failure));
        }

        bool compare_exchange_strong(T& expected, T desired,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
        {
            return compare_exchange_strong(expected, desired, order,
                detail::atomic_ref_failure_order(order));
        }

        T fetch_add(T arg,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
            requires(std::is_integral_v<T> && !std::is_same_v<T, bool>)
        {
            return __atomic_fetch_add(
                ptr_, arg, detail::atomic_ref_order(order));
        }

        T fetch_sub(T arg,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
            requires(std::is_integral_v<T> && !std::is_same_v<T, bool>)
        {
            return __atomic_fetch_sub(
                ptr_, arg, detail::atomic_ref_order(order));
        }

        T fetch_and(T arg,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
            requires(std::is_integral_v<T> && !std::is_same_v<T, bool>)
        {
            return __atomic_fetch_and(
                ptr_, arg, detail::atomic_ref_order(order));
        }

        T fetch_or(T arg,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
            requires(std::is_integral_v<T> && !std::is_same_v<T, bool>)
        {
            return __atomic_fetch_or(
                ptr_, arg, detail::atomic_ref_order(order));
        }

        T fetch_xor(T arg,
            std::memory_order const order =
                std::memory_order_seq_cst) const noexcept
            requires(std::is_integral_v<T> && !std::is_same_v<T, bool>)
        {
            return __atomic_fetch_xor(
                ptr_, arg, detail::atomic_ref_order(order));
        }

    private:
        // T known to be aligned to required_alignment, so that the builtins
        // compile to lock-free instructions (with T's own alignment, a type
        // like a pair of 4 byte integers would need libatomic's functions)
        using aligned_type [[gnu::aligned(required_alignment)]] = T;

        aligned_type* ptr_;
    };

#endif
}    // namespace hpx
