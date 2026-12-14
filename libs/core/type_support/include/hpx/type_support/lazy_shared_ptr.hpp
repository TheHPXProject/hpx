//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>
#endif

namespace hpx::util {

    /// A std::shared_ptr that is constructed only when a pointer is assigned
    /// to it. A class that holds it can be constexpr constructed and
    /// destructed (std::shared_ptr's destructor is not constexpr), also as a
    /// mutable member; the other members are for use at run time only.
    ///
    /// publish may be called by several threads at the same time, and at the
    /// same time as get, shared, and copying from the object. The other
    /// members (moving from the object included) must not be used
    /// concurrently with any member.
    HPX_CXX_CORE_EXPORT template <typename T>
    class lazy_shared_ptr
    {
    public:
        constexpr lazy_shared_ptr() noexcept = default;

        lazy_shared_ptr(lazy_shared_ptr const& rhs) noexcept
        {
            if (rhs.engaged())
            {
                ::new (address()) std::shared_ptr<T>(*rhs.ptr());
                state_ = engaged_state;
            }
        }

        lazy_shared_ptr(lazy_shared_ptr&& rhs) noexcept
        {
            if (rhs.engaged())
            {
                ::new (address()) std::shared_ptr<T>(HPX_MOVE(*rhs.ptr()));
                state_ = engaged_state;
                rhs.reset();
            }
        }

        lazy_shared_ptr& operator=(lazy_shared_ptr const& rhs) noexcept
        {
            if (this != &rhs)
            {
                reset();
                if (rhs.engaged())
                {
                    ::new (address()) std::shared_ptr<T>(*rhs.ptr());
                    state_ = engaged_state;
                }
            }
            return *this;
        }

        lazy_shared_ptr& operator=(lazy_shared_ptr&& rhs) noexcept
        {
            if (this != &rhs)
            {
                reset();
                if (rhs.engaged())
                {
                    ::new (address()) std::shared_ptr<T>(HPX_MOVE(*rhs.ptr()));
                    state_ = engaged_state;
                    rhs.reset();
                }
            }
            return *this;
        }

        // A constant expression never engages it. It may not even read
        // state_ then, if it is a mutable member.
        constexpr ~lazy_shared_ptr()
        {
            if (!std::is_constant_evaluated())
            {
                reset();
            }
        }

        /// Hold \a p from now on.
        void assign(std::shared_ptr<T> p) noexcept
        {
            reset();
            ::new (address()) std::shared_ptr<T>(HPX_MOVE(p));
            state_ = engaged_state;
        }

        /// Hold \a p, unless a pointer is held already: one of the threads
        /// that call publish at the same time wins. Returns the held pointer.
        T* publish(std::shared_ptr<T> p) noexcept
        {
            unsigned char expected = empty_state;
            if (start_publishing(expected))
            {
                ::new (address()) std::shared_ptr<T>(HPX_MOVE(p));
                end_publishing();
            }
            else if (expected == publishing_state)
            {
                // another thread is constructing the pointer: a few cycles
                wait_while_publishing();
            }
            return ptr()->get();
        }

        /// Release the held pointer, if any.
        constexpr void reset() noexcept
        {
            if (state_ == engaged_state)
            {
                std::destroy_at(ptr());
                state_ = empty_state;
            }
        }

        /// The held pointer, nullptr if there is none.
        [[nodiscard]] T* get() const noexcept
        {
            return engaged() ? ptr()->get() : nullptr;
        }

        /// A copy of the held std::shared_ptr, an empty one if there is none.
        [[nodiscard]] std::shared_ptr<T> shared() const noexcept
        {
            return engaged() ? *ptr() : std::shared_ptr<T>();
        }

    private:
        static constexpr unsigned char empty_state = 0;
        static constexpr unsigned char publishing_state = 1;
        static constexpr unsigned char engaged_state = 2;

        // The state, for the members that may run concurrently with publish.
        // Without std::atomic_ref (libc++ before 19) the compiler's atomic
        // builtins do the same.
        unsigned char load_state() const noexcept
        {
#if defined(HPX_HAVE_CXX20_ATOMIC_REF)
            return std::atomic_ref<unsigned char>(
                const_cast<unsigned char&>(state_))
                .load(std::memory_order_acquire);
#else
            return __atomic_load_n(&state_, __ATOMIC_ACQUIRE);
#endif
        }

        // Whether this thread moved the state from \a expected to
        // publishing_state; \a expected receives the state otherwise.
        bool start_publishing(unsigned char& expected) noexcept
        {
#if defined(HPX_HAVE_CXX20_ATOMIC_REF)
            return std::atomic_ref<unsigned char>(state_)
                .compare_exchange_strong(expected, publishing_state,
                    std::memory_order_acquire, std::memory_order_acquire);
#else
            return __atomic_compare_exchange_n(&state_, &expected,
                publishing_state, false, __ATOMIC_ACQUIRE, __ATOMIC_ACQUIRE);
#endif
        }

        void end_publishing() noexcept
        {
#if defined(HPX_HAVE_CXX20_ATOMIC_REF)
            std::atomic_ref<unsigned char>(state_).store(
                engaged_state, std::memory_order_release);
#else
            __atomic_store_n(&state_, engaged_state, __ATOMIC_RELEASE);
#endif
        }

        void wait_while_publishing() const noexcept
        {
            while (load_state() == publishing_state)
            {
                HPX_SMT_PAUSE;
            }
        }

        // Whether a pointer is held; waits for a concurrent publish to
        // finish.
        bool engaged() const noexcept
        {
            unsigned char const state = load_state();
            if (state == publishing_state)
            {
                wait_while_publishing();
                return true;
            }
            return state == engaged_state;
        }

        void* address() noexcept
        {
            return static_cast<void*>(storage_);
        }

        std::shared_ptr<T>* ptr() const noexcept
        {
            return std::launder(reinterpret_cast<std::shared_ptr<T>*>(
                const_cast<unsigned char*>(storage_)));
        }

        // holds a std::shared_ptr<T> if state_ is engaged_state
        alignas(std::shared_ptr<T>) unsigned char storage_[sizeof(
            std::shared_ptr<T>)] = {};
#if defined(HPX_HAVE_CXX20_ATOMIC_REF)
        alignas(std::atomic_ref<
            unsigned char>::required_alignment) unsigned char state_ =
            empty_state;
#else
        unsigned char state_ = empty_state;
#endif
    };
}    // namespace hpx::util
