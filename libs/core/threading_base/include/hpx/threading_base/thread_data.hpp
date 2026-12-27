//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c)      2011 Bryce Lelbach
//  Copyright (c) 2008-2009 Chirag Dekate, Anshul Tandon
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/coroutines.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/debugging.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/tracing.hpp>
#include <hpx/threading_base/detail/atomic_thread_description.hpp>
#include <hpx/threading_base/thread_description.hpp>
#include <hpx/threading_base/thread_init_data.hpp>
#include <hpx/threading_base/threading_base_fwd.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <limits>
#include <memory>
#include <mutex>
#include <type_traits>
#include <utility>
#endif

#if defined(HPX_HAVE_THREAD_BACKTRACE_ON_SUSPENSION)
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#endif
#endif

#include <hpx/config/warnings_prefix.hpp>

////////////////////////////////////////////////////////////////////////////////
namespace hpx::threads {

    namespace detail {

        HPX_CXX_CORE_EXPORT using get_locality_id_type =
            std::uint32_t(hpx::error_code&);
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_get_locality_id(
            get_locality_id_type* f);
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::uint32_t get_locality_id(
            hpx::error_code&);

        ///////////////////////////////////////////////////////////////////////
        enum class thread_data_state : std::uint8_t
        {
            none = 0x00,
            requested_interrupt = 0x01,
            enabled_interrupt = 0x02,
            is_stackless = 0x04,
            running_exit_funcs = 0x08,
            ran_exit_funcs = 0x10,
            is_background = 0x20,
        };

        constexpr bool operator&(
            thread_data_state lhs, thread_data_state rhs) noexcept
        {
            using type = std::underlying_type_t<thread_data_state>;
            return static_cast<type>(lhs) & static_cast<type>(rhs);
        }

        constexpr thread_data_state operator|(
            thread_data_state lhs, thread_data_state rhs) noexcept
        {
            using type = std::underlying_type_t<thread_data_state>;
            return static_cast<thread_data_state>(
                static_cast<type>(lhs) | static_cast<type>(rhs));
        }

        constexpr thread_data_state operator~(thread_data_state s) noexcept
        {
            using type = std::underlying_type_t<thread_data_state>;
            return static_cast<thread_data_state>(~static_cast<type>(s));
        }

        constexpr void operator|=(
            thread_data_state& lhs, thread_data_state rhs) noexcept
        {
            using type = std::underlying_type_t<thread_data_state>;
            lhs = static_cast<thread_data_state>(
                static_cast<type>(lhs) | static_cast<type>(rhs));
        }

        constexpr void operator&=(
            thread_data_state& lhs, thread_data_state rhs) noexcept
        {
            using type = std::underlying_type_t<thread_data_state>;
            lhs = static_cast<thread_data_state>(
                static_cast<type>(lhs) & static_cast<type>(rhs));
        }
    }    // namespace detail

    ////////////////////////////////////////////////////////////////////////////
    /// A \a thread is the representation of a HPX thread. It's a first class
    /// object in HPX. In our implementation this is a user level thread running
    /// on top of one of the OS threads spawned by the \a thread-manager.
    ///
    /// A \a thread encapsulates:
    ///  - A thread status word (see the functions \a thread#get_state and
    ///    \a thread#set_state)
    ///  - A function to execute (the thread function)
    ///  - A frame (in this implementation this is a block of memory used as the
    ///    threads stack)
    ///  - A block of registers (not implemented yet)
    ///
    /// Generally, \a threads are not created or executed directly. All
    /// functionality related to the management of \a threads is implemented by
    /// the thread-manager.
    HPX_CXX_CORE_EXPORT class thread_data
      : public detail::thread_data_reference_counting
    {
    public:
        thread_data(thread_data const&) = delete;
        thread_data(thread_data&&) = delete;
        thread_data& operator=(thread_data const&) = delete;
        thread_data& operator=(thread_data&&) = delete;

    public:
        using mutex_type = util::detail::spinlock_no_backoff;

        /// The get_state function queries the state of this thread instance.
        ///
        /// \returns        This function returns the current state of this
        ///                 thread. It will return one of the values as defined
        ///                 by the \a thread_state enumeration.
        ///
        /// \note           This function will seldom be used directly. Most of
        ///                 the time the state of a thread will be retrieved
        ///                 by using the function \a threadmanager#get_state.
        thread_state get_state(std::memory_order const order =
                                   std::memory_order_acquire) const noexcept
        {
            return current_state_.load(order);
        }

        /// The set_state function changes the state of this thread instance.
        ///
        /// \param state    [in] The new state to be set for the thread.
        /// \param state_ex       [in]
        /// \param load_order     [in]
        /// \param exchange_order [in]
        ///
        /// \note           This function will seldom be used directly. Most of
        ///                 the time the state of a thread will have to be
        ///                 changed using the thread-manager. Moreover,
        ///                 changing the thread state using this function does
        ///                 not change its scheduling status. It only sets the
        ///                 thread's status word. To change the thread's
        ///                 scheduling status \a threadmanager#set_state should
        ///                 be used.
        thread_state set_state(thread_schedule_state const state,
            thread_restart_state state_ex = thread_restart_state::unknown,
            std::memory_order const load_order = std::memory_order_acquire,
            std::memory_order const exchange_order =
                std::memory_order_acq_rel) const noexcept
        {
            thread_state prev_state = current_state_.load(load_order);

            for (;;)
            {
                thread_state tmp = prev_state;

                // ABA prevention for state only (not for state_ex)
                std::int64_t tag = tmp.tag();
                if (state != tmp.state())
                    ++tag;

                if (state_ex == thread_restart_state::unknown)
                    state_ex = tmp.state_ex();

                if (HPX_LIKELY(current_state_.compare_exchange_strong(tmp,
                        thread_state(state, state_ex, tag), exchange_order)))
                {
                    return prev_state;
                }

                prev_state = tmp;
            }
        }

        bool set_state_tagged(thread_schedule_state const newstate,
            thread_state const& prev_state, thread_state& new_tagged_state,
            std::memory_order const exchange_order =
                std::memory_order_acq_rel) const noexcept
        {
            new_tagged_state = thread_state(
                newstate, prev_state.state_ex(), prev_state.tag() + 1);

            thread_state tmp = prev_state;
            return current_state_.compare_exchange_strong(
                tmp, new_tagged_state, exchange_order);
        }

        /// The restore_state function changes the state of this thread
        /// instance depending on its current state. It will change the state
        /// atomically only if the current state is still the same as passed
        /// as the second parameter. Otherwise, it won't touch the thread state
        /// of this instance.
        ///
        /// \param new_state [in] The new state to be set for the thread.
        /// \param old_state [in] The old state of the thread which still has to
        ///                 be the current state.
        /// \param load_order    [in]
        /// \param load_exchange [in]
        ///
        /// \note           This function will seldom be used directly. Most of
        ///                 the time the state of a thread will have to be
        ///                 changed using the threadmanager. Moreover,
        ///                 changing the thread state using this function does
        ///                 not change its scheduling status. It only sets the
        ///                 thread's status word. To change the thread's
        ///                 scheduling status \a threadmanager#set_state should
        ///                 be used.
        ///
        /// \returns This function returns \a true if the state has been
        ///          changed successfully
        bool restore_state(thread_state const new_state,
            thread_state const old_state,
            std::memory_order const load_order = std::memory_order_relaxed,
            std::memory_order const load_exchange =
                std::memory_order_acq_rel) const noexcept
        {
            // ignore the state_ex while compare-exchanging
            thread_state const current_state = current_state_.load(load_order);
            thread_restart_state const state_ex = current_state.state_ex();

            // ABA prevention for state only (not for state_ex)
            std::int64_t tag = current_state.tag();
            if (new_state.state() != old_state.state())
                ++tag;

            thread_state old_tmp(old_state.state(), state_ex, old_state.tag());
            thread_state const new_tmp(new_state.state(), state_ex, tag);

            return current_state_.compare_exchange_strong(
                old_tmp, new_tmp, load_exchange);
        }

        bool restore_state(thread_schedule_state const new_state,
            thread_restart_state const state_ex, thread_state old_state,
            std::memory_order const load_exchange =
                std::memory_order_acq_rel) const noexcept
        {
            // ABA prevention for state only (not for state_ex)
            std::int64_t tag = old_state.tag();
            if (new_state != old_state.state())
                ++tag;

            return current_state_.compare_exchange_strong(old_state,
                thread_state(new_state, state_ex, tag), load_exchange);
        }

    protected:
        /// The set_state function changes the extended state of this
        /// thread instance.
        ///
        /// \param new_state [in] The new extended state to be set for the
        ///                 thread.
        /// \param load_order [in]
        /// \param load_exchange [in]
        ///
        /// \note           This function will seldom be used directly. Most of
        ///                 the time the state of a thread will have to be
        ///                 changed using the threadmanager.
        thread_restart_state set_state_ex(thread_restart_state const new_state,
            std::memory_order const load_order = std::memory_order_acquire,
            std::memory_order const load_exchange =
                std::memory_order_acq_rel) const noexcept
        {
            thread_state prev_state = current_state_.load(load_order);

            for (;;)
            {
                thread_state tmp = prev_state;

                if (HPX_LIKELY(current_state_.compare_exchange_strong(tmp,
                        thread_state(tmp.state(), new_state, tmp.tag()),
                        load_exchange)))
                {
                    return prev_state.state_ex();
                }

                prev_state = tmp;
            }
        }

    public:
        /// Return the id of the component this thread is running in
        static constexpr std::uint64_t    // same as naming::address_type
        get_component_id() noexcept
        {
            return 0;
        }

#if !defined(HPX_HAVE_THREAD_DESCRIPTION)
        static constexpr threads::thread_description get_description() noexcept
        {
            return {"<unknown>"};
        }
        static constexpr threads::thread_description set_description(
            threads::thread_description /*value*/) noexcept
        {
            return {"<unknown>"};
        }

        static constexpr threads::thread_description
        get_lco_description() noexcept    //-V524
        {
            return {"<unknown>"};
        }
        static constexpr threads::thread_description set_lco_description(
            threads::thread_description /*value*/) noexcept    //-V524
        {
            return {"<unknown>"};
        }
#else
        // The descriptions are read without a lock.
        threads::thread_description get_description() const noexcept
        {
            return description_.load();
        }
        threads::thread_description set_description(
            threads::thread_description const& value);

        threads::thread_description get_lco_description() const noexcept
        {
            return lco_description_.load();
        }
        threads::thread_description set_lco_description(
            threads::thread_description const& value) noexcept
        {
            return lco_description_.exchange_if_changed(value);
        }
#endif

        static char const* get_safe_description(
            threads::thread_description const& description,
            char const* fallback = "<unknown>") noexcept;

#if defined(HPX_HAVE_TRACY)
    private:
        // Tracy keeps reading a fiber name after this object is reused for
        // another task, so the name lives in a set that is never freed.
        mutable char const* fiber_name_ = nullptr;
        // 1-in-N tracing sample decision, set at ctor/rebind_base only.
        bool emit_lifecycle_ = false;
#endif

    public:
        // With Tracy, this is nullptr until the task first runs while a
        // profiler is connected, and always for stackless tasks, which don't
        // get a fiber.
        char const* get_fiber_name() const noexcept;

#if !defined(HPX_HAVE_THREAD_PARENT_REFERENCE)
        /// Return the locality of the parent thread
        static constexpr std::uint32_t get_parent_locality_id() noexcept
        {
            // this is the same as naming::invalid_locality_id
            return ~static_cast<std::uint32_t>(0);
        }

        /// Return the thread id of the parent thread
        static constexpr thread_id_type get_parent_thread_id() noexcept
        {
            return threads::invalid_thread_id;
        }

        /// Return the phase of the parent thread
        static constexpr std::size_t get_parent_thread_phase() noexcept
        {
            return 0;
        }
#else
        /// Return the locality of the parent thread
        std::uint32_t get_parent_locality_id() const noexcept
        {
            return parent_locality_id_;
        }

        /// Return the thread id of the parent thread
        thread_id_type get_parent_thread_id() const noexcept
        {
            return parent_thread_id_;
        }

        /// Return the phase of the parent thread
        std::size_t get_parent_thread_phase() const noexcept
        {
            return parent_thread_phase_;
        }
#endif

#ifdef HPX_HAVE_THREAD_MINIMAL_DEADLOCK_DETECTION
        void set_marked_state(thread_schedule_state mark) const noexcept
        {
            marked_state_ = mark;
        }
        thread_schedule_state get_marked_state() const noexcept
        {
            return marked_state_;
        }
#endif

#if !defined(HPX_HAVE_THREAD_BACKTRACE_ON_SUSPENSION)

#ifdef HPX_HAVE_THREAD_FULLBACKTRACE_ON_SUSPENSION
        static constexpr char const* get_backtrace() noexcept
        {
            return nullptr;
        }
        static constexpr char const* set_backtrace(char const*) noexcept
        {
            return nullptr;
        }
#else
        static constexpr util::backtrace const* get_backtrace() noexcept
        {
            return nullptr;
        }
        static constexpr util::backtrace const* set_backtrace(
            util::backtrace const*) noexcept
        {
            return nullptr;
        }
#endif

#else    // defined(HPX_HAVE_THREAD_BACKTRACE_ON_SUSPENSION

#ifdef HPX_HAVE_THREAD_FULLBACKTRACE_ON_SUSPENSION
        char const* get_backtrace() const noexcept
        {
            std::scoped_lock<mutex_type> l(mtx_);
            return backtrace_;
        }
        char const* set_backtrace(char const* value) noexcept
        {
            std::scoped_lock<mutex_type> l(mtx_);

            char const* bt = backtrace_;
            backtrace_ = value;
            return bt;
        }
#else
        util::backtrace const* get_backtrace() const noexcept
        {
            std::scoped_lock<mutex_type> l(mtx_);
            return backtrace_;
        }
        util::backtrace const* set_backtrace(
            util::backtrace const* value) noexcept
        {
            std::scoped_lock<mutex_type> l(mtx_);

            util::backtrace const* bt = backtrace_;
            backtrace_ = value;
            return bt;
        }
#endif

        // Generate full backtrace for captured stack
        std::string backtrace()
        {
            std::scoped_lock<mutex_type> l(mtx_);

            std::string bt;
            if (nullptr != backtrace_)
            {
#ifdef HPX_HAVE_THREAD_FULLBACKTRACE_ON_SUSPENSION
                bt = backtrace_;
#else
                bt = backtrace_->trace();
#endif
            }
            return bt;
        }
#endif

        constexpr thread_priority get_priority() const noexcept
        {
            return priority_;
        }
        void set_priority(thread_priority const priority) noexcept
        {
            priority_ = priority;
        }

        // the size of the thread, as given by the hint it was created with
        constexpr threads::task_size get_task_size() const noexcept
        {
            return task_size_;
        }

        bool is_background() const noexcept
        {
            std::scoped_lock<mutex_type> l(mtx_);
            return state_ & state::is_background;
        }
        void set_is_background() noexcept
        {
            std::scoped_lock<mutex_type> l(mtx_);
            state_ |= state::is_background;
        }

        /// True if this task's lifecycle events should be emitted.
        ///
        /// On Tracy, reflects the 1/N sample decision made once at ctor
        /// and \a rebind_base; the read is unlocked because no other
        /// code path ever writes \a emit_lifecycle_ (unlike \a state_
        /// bits, which are mutated concurrently by \a interrupt()). On
        /// other backends, always true (their hooks are constexpr
        /// no-ops).
        ///
        /// \returns \a true if lifecycle events should be emitted for
        ///          this task.
        constexpr bool should_emit_lifecycle() const noexcept
        {
#if defined(HPX_HAVE_TRACY)
            return emit_lifecycle_;
#else
            return true;
#endif
        }

        // handle thread interruption
        bool interruption_requested() const noexcept
        {
            std::scoped_lock<mutex_type> l(mtx_);
            return state_ & state::requested_interrupt;
        }

        bool interruption_enabled() const noexcept
        {
            std::scoped_lock<mutex_type> l(mtx_);
            return state_ & state::enabled_interrupt;
        }

        bool set_interruption_enabled(bool const enable) noexcept
        {
            std::scoped_lock<mutex_type> l(mtx_);

            bool const old_state = state_ & state::enabled_interrupt;
            if (enable)
            {
                state_ |= state::enabled_interrupt;
            }
            else
            {
                state_ &= ~state::enabled_interrupt;
            }
            return old_state;
        }

        void interrupt(bool const flag = true)
        {
            std::unique_lock<mutex_type> l(mtx_);

            if (flag && !(state_ & state::enabled_interrupt))
            {
                l.unlock();

                HPX_THROW_EXCEPTION(hpx::error::thread_not_interruptable,
                    "thread_data::interrupt",
                    "interrupts are disabled for this thread");
            }

            if (flag)
            {
                state_ |= state::requested_interrupt;
            }
            else
            {
                state_ &= ~state::requested_interrupt;
            }
        }

        bool interruption_point(bool throw_on_interrupt = true);

        bool add_thread_exit_callback(function<void()> const& f);
        void run_thread_exit_callbacks();
        void free_thread_exit_callbacks();

        // no need to protect the variables related to scoped children as those
        // are supposed to be accessed by ourselves only
        bool runs_as_child(std::memory_order const mo =
                               std::memory_order_acquire) const noexcept
        {
            return runs_as_child_.load(mo);
        }

        // A pending thread handed to another worker should run there, and not
        // be run directly by a thread waiting for it. The thread is switched
        // to active while the flag is reset, so this can't interleave with
        // execute_thread claiming the thread for running it directly, which
        // does the same switch. Does nothing if the thread isn't pending or
        // doesn't run as a child.
        void stop_running_as_child() noexcept
        {
            // The flag is only set when the thread is created (or reused) and
            // the thread is ours to send, so if it isn't set now it won't be.
            // Most stolen tasks don't run as a child, skip the state switch.
            if (!runs_as_child(std::memory_order_relaxed))
            {
                return;
            }

            thread_state const state = get_state();
            if (state.state() != thread_schedule_state::pending)
            {
                return;
            }

            thread_state active;
            if (!set_state_tagged(thread_schedule_state::active, state, active))
            {
                return;
            }

            runs_as_child_.store(false, std::memory_order_release);

            // only the state_ex can change in the meantime, which
            // restore_state ignores
            while (!restore_state(state, active))
            {
            }
        }

        HPX_FORCEINLINE bool is_stackless() const noexcept
        {
            std::scoped_lock<mutex_type> l(mtx_);
            return state_ & state::is_stackless;
        }

        void destroy_thread() override;

        constexpr policies::scheduler_base* get_scheduler_base() const noexcept
        {
            return scheduler_base_;
        }

        constexpr std::uint16_t get_last_worker_thread_num() const noexcept
        {
            return last_worker_thread_num_;
        }

        void set_last_worker_thread_num(
            std::uint16_t const last_worker_thread_num) noexcept
        {
            last_worker_thread_num_ = last_worker_thread_num;
        }

        constexpr std::ptrdiff_t get_stack_size() const noexcept
        {
            return stacksize_enum_ == thread_stacksize::nostack ?
                (std::numeric_limits<std::ptrdiff_t>::max)() :
                stacksize_;
        }

        thread_stacksize get_stack_size_enum() const noexcept
        {
            return stacksize_enum_;
        }

        template <typename ThreadQueue>
        constexpr ThreadQueue& get_queue() noexcept
        {
            return *static_cast<ThreadQueue*>(queue_);
        }

        /// \brief Execute the thread function
        ///
        /// \returns        This function returns the thread state the thread
        ///                 should be scheduled from this point on. The thread
        ///                 manager will use the returned value to set the
        ///                 thread's scheduling status.
        inline coroutine_type::result_type operator()(
            hpx::execution_base::this_thread::detail::agent_storage*
                agent_storage);

        /// \brief Directly execute the thread function (inline)
        ///
        /// \returns        This function returns the thread state the thread
        ///                 should be scheduled from this point on. The thread
        ///                 manager will use the returned value to set the
        ///                 thread's scheduling status.
        inline coroutine_type::result_type invoke_directly();

        virtual thread_id_type get_thread_id() const
        {
            return thread_id_type{const_cast<thread_data*>(this)};
        }

#if !defined(HPX_HAVE_THREAD_PHASE_INFORMATION)
        virtual std::size_t get_thread_phase() const noexcept
        {
            return 0;
        }
#else
        virtual std::size_t get_thread_phase() const noexcept = 0;
#endif
        virtual std::size_t get_thread_data() const = 0;
        virtual std::size_t set_thread_data(std::size_t data) = 0;

#if defined(HPX_HAVE_LIBCDS)
        virtual std::size_t get_libcds_data() const = 0;
        virtual std::size_t set_libcds_data(std::size_t data) = 0;
        virtual std::size_t get_libcds_hazard_pointer_data() const = 0;
        virtual std::size_t set_libcds_hazard_pointer_data(
            std::size_t data) = 0;
        virtual std::size_t get_libcds_dynamic_hazard_pointer_data() const = 0;
        virtual std::size_t set_libcds_dynamic_hazard_pointer_data(
            std::size_t data) = 0;
#endif

        virtual void init() = 0;

        // whether this thread object's stack waits to be released
        // (hpx.stacks.unbind_on_reset=3); stackless threads have none
        virtual bool stack_dirty() const noexcept
        {
            return false;
        }

        // release a dirty stack; only for a thread object that does not run
        // (a pooled one)
        virtual bool release_stack() noexcept
        {
            return false;
        }

        virtual void rebind(thread_init_data& init_data) = 0;

        hpx::tracing::task_timer_data get_timer_data() const noexcept
        {
            return this->timer_data_;
        }
        void set_timer_data(hpx::tracing::task_timer_data data) noexcept
        {
            this->timer_data_ = HPX_MOVE(data);
        }

        // Construct a new \a thread
        thread_data(thread_init_data& init_data, void* queue,
            std::ptrdiff_t stacksize, bool is_stackless = false,
            thread_id_addref addref = thread_id_addref::yes);

        ~thread_data() override;
        virtual void destroy() noexcept = 0;

    protected:
        void rebind_base(thread_init_data& init_data);

    private:
        mutable mutex_type mtx_;

        std::atomic<bool> runs_as_child_;    // support scoped child execution

        using state = detail::thread_data_state;
        state state_;

        thread_stacksize stacksize_enum_;
        std::int32_t stacksize_;

        std::uint16_t last_worker_thread_num_;
        thread_priority priority_;
        threads::task_size task_size_;

        HPX_NO_UNIQUE_ADDRESS hpx::tracing::task_timer_data timer_data_;

        mutable std::atomic<thread_state> current_state_;

        // Singly linked list (heap-allocated)
        hpx::detail::forward_list<hpx::function<void()>> exit_funcs_;

        // reference to scheduler which created/manages this thread
        policies::scheduler_base* scheduler_base_;

        void* queue_;

        ///////////////////////////////////////////////////////////////////////
        // Debugging/logging information
#ifdef HPX_HAVE_THREAD_DESCRIPTION
        detail::atomic_thread_description description_;
        detail::atomic_thread_description lco_description_;
#endif

#ifdef HPX_HAVE_THREAD_MINIMAL_DEADLOCK_DETECTION
        mutable thread_schedule_state marked_state_;
#endif

#ifdef HPX_HAVE_THREAD_PARENT_REFERENCE
        std::uint32_t parent_locality_id_;
        thread_id_type parent_thread_id_;
        std::size_t parent_thread_phase_;
#endif

#ifdef HPX_HAVE_THREAD_BACKTRACE_ON_SUSPENSION
#ifdef HPX_HAVE_THREAD_FULLBACKTRACE_ON_SUSPENSION
        char const* backtrace_ = nullptr;
#else
        util::backtrace const* backtrace_ = nullptr;
#endif
#endif
    };

    HPX_CXX_CORE_EXPORT HPX_FORCEINLINE constexpr thread_data*
    get_thread_id_data(thread_id_ref_type const& tid) noexcept
    {
        return static_cast<thread_data*>(tid.get().get());
    }

    HPX_CXX_CORE_EXPORT HPX_FORCEINLINE constexpr thread_data*
    get_thread_id_data(thread_id_type const& tid) noexcept
    {
        return static_cast<thread_data*>(tid.get());
    }

#if defined(HPX_HAVE_TRACY)
    // tracy implementation
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT tracing::region_init_data
    get_region_init_data(thread_data const* thrdptr);

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT tracing::fiber_region_init_data
    get_fiber_region_init_data(thread_data const* thrdptr);
#elif defined(HPX_HAVE_ITTNOTIFY) && HPX_HAVE_ITTNOTIFY != 0
    // ITTNotify implementation
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT tracing::region_init_data
    get_region_init_data(thread_data const* thrdptr);

    HPX_CXX_CORE_EXPORT constexpr tracing::fiber_region_init_data
    get_fiber_region_init_data(thread_data const*) noexcept
    {
        return {};
    }
#else
    HPX_CXX_CORE_EXPORT constexpr tracing::region_init_data
    get_region_init_data(thread_data const*) noexcept
    {
        return {};
    }

    HPX_CXX_CORE_EXPORT constexpr tracing::fiber_region_init_data
    get_fiber_region_init_data(thread_data const*) noexcept
    {
        return {};
    }
#endif
}    // namespace hpx::threads

#include <hpx/config/warnings_suffix.hpp>

#include <hpx/threading_base/thread_data_stackful.hpp>
#include <hpx/threading_base/thread_data_stackless.hpp>

namespace hpx::threads {

    HPX_FORCEINLINE coroutine_type::result_type thread_data::operator()(
        hpx::execution_base::this_thread::detail::agent_storage* agent_storage)
    {
        // once a thread has started it can't be run directly anymore
        runs_as_child_.store(false, std::memory_order_release);

        if (is_stackless())
        {
            HPX_ASSERT(dynamic_cast<thread_data_stackless*>(this) != nullptr);
            return static_cast<thread_data_stackless*>(this)->call();
        }

        HPX_ASSERT(dynamic_cast<thread_data_stackful*>(this) != nullptr);
        return static_cast<thread_data_stackful*>(this)->call(agent_storage);
    }

    HPX_FORCEINLINE coroutine_type::result_type thread_data::invoke_directly()
    {
        HPX_ASSERT(runs_as_child(std::memory_order_relaxed));

        if (is_stackless())
        {
            HPX_ASSERT(dynamic_cast<thread_data_stackless*>(this) != nullptr);
            return static_cast<thread_data_stackless*>(this)->call();
        }

        HPX_ASSERT(dynamic_cast<thread_data_stackful*>(this) != nullptr);
        return static_cast<thread_data_stackful*>(this)->call_directly();
    }
}    // namespace hpx::threads
