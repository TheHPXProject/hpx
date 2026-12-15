//  Copyright (c) 2021 ETH Zurich
//  Copyright (c) 2022-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/assert.hpp>
#include <hpx/execution/algorithms/detail/sync_wait_domain.hpp>
#include <hpx/modules/allocator_support.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/synchronization.hpp>

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <memory>
#include <mutex>
#include <type_traits>
#include <utility>
#endif

namespace hpx::experimental {

    namespace detail {

        HPX_CXX_CORE_EXPORT enum class async_rw_mutex_access_type {
            read,
            readwrite
        };

        HPX_CXX_CORE_EXPORT template <typename T>
        struct async_rw_mutex_shared_state
        {
            using shared_state_ptr_type =
                std::shared_ptr<async_rw_mutex_shared_state>;

            hpx::optional<T> value;
            shared_state_ptr_type next_state;
            hpx::mutex mtx;
            hpx::detail::small_vector<
                hpx::move_only_function<void(shared_state_ptr_type)>, 1>
                continuations;
            bool ready = false;

            async_rw_mutex_shared_state() = default;

            async_rw_mutex_shared_state(async_rw_mutex_shared_state&&) = delete;
            async_rw_mutex_shared_state& operator=(
                async_rw_mutex_shared_state&&) = delete;

            async_rw_mutex_shared_state(
                async_rw_mutex_shared_state const&) = delete;
            async_rw_mutex_shared_state& operator=(
                async_rw_mutex_shared_state const&) = delete;

            void release() noexcept
            {
                if (HPX_LIKELY(next_state))
                {
                    if (this->exception)
                    {
                        next_state->set_error(this->exception);
                    }
                    else
                    {
                        try
                        {
                            next_state->set_value(HPX_MOVE(value.value()));
                        }
                        catch (...)
                        {
                            this->exception = std::current_exception();
                            next_state->set_error(this->exception);
                        }
                    }

                    auto* next = next_state.get();
                    next->make_ready(HPX_MOVE(next_state));
                }
            }

            ~async_rw_mutex_shared_state()
            {
                // Continuations are only queued while the state is not ready,
                // and a state becomes ready before it can be destroyed (the
                // previous state holds on to it until then).
                HPX_ASSERT(continuations.empty());

                // This state must always have either a value or an exception
                // set by the time it is destructed. If there is no next state
                // the value is destructed with this state.
                HPX_ASSERT(value || exception);

                release();
            }

            std::exception_ptr exception;

            void set_error(std::exception_ptr ep) noexcept
            {
                exception = HPX_MOVE(ep);
            }

            template <typename U>
            void set_value(U&& u)
            {
                HPX_ASSERT(!value);
                value.emplace(HPX_FORWARD(U, u));
            }

            void set_next_state(
                std::shared_ptr<async_rw_mutex_shared_state> state) noexcept
            {
                // The next state should only be set once
                HPX_ASSERT(!next_state);
                next_state = HPX_MOVE(state);
            }

            // Marks this state as ready, i.e. the previous access is done and
            // the value (or exception) has been passed on to this state, and
            // runs the continuations that were waiting for that.
            void make_ready(shared_state_ptr_type self) noexcept
            {
                decltype(continuations) waiting;
                {
                    std::lock_guard<hpx::mutex> l(mtx);
                    HPX_ASSERT(!ready);
                    ready = true;
                    waiting.swap(continuations);
                }
                for (auto& continuation : waiting)
                {
                    continuation(self);
                }
            }

            // Queues the continuation if this state is not ready yet. Returns
            // false (and leaves the continuation untouched) if the state is
            // already ready, in which case the caller runs it directly.
            template <typename F>
            bool add_continuation_if_not_ready(F& continuation)
            {
                std::lock_guard<hpx::mutex> l(mtx);
                if (ready)
                {
                    return false;
                }
                continuations.emplace_back(HPX_MOVE(continuation));
                return true;
            }
        };

        template <>
        struct async_rw_mutex_shared_state<void>
        {
            using shared_state_ptr_type =
                std::shared_ptr<async_rw_mutex_shared_state>;

            shared_state_ptr_type next_state;
            hpx::mutex mtx;
            hpx::detail::small_vector<
                hpx::move_only_function<void(shared_state_ptr_type)>, 1>
                continuations;
            bool ready = false;

            async_rw_mutex_shared_state() = default;

            async_rw_mutex_shared_state(async_rw_mutex_shared_state&&) = delete;
            async_rw_mutex_shared_state& operator=(
                async_rw_mutex_shared_state&&) = delete;

            async_rw_mutex_shared_state(
                async_rw_mutex_shared_state const&) = delete;
            async_rw_mutex_shared_state& operator=(
                async_rw_mutex_shared_state const&) = delete;

            void release() noexcept
            {
                if (HPX_LIKELY(next_state))
                {
                    auto* next = next_state.get();
                    next->make_ready(HPX_MOVE(next_state));
                }
            }

            ~async_rw_mutex_shared_state()
            {
                // Continuations are only queued while the state is not ready,
                // and a state becomes ready before it can be destroyed (the
                // previous state holds on to it until then).
                HPX_ASSERT(continuations.empty());

                release();
            }

            void set_next_state(
                std::shared_ptr<async_rw_mutex_shared_state> state) noexcept
            {
                // The next state should only be set once
                HPX_ASSERT(!next_state);
                next_state = HPX_MOVE(state);
            }

            // See make_ready in the non-void state above.
            void make_ready(shared_state_ptr_type self) noexcept
            {
                decltype(continuations) waiting;
                {
                    std::lock_guard<hpx::mutex> l(mtx);
                    HPX_ASSERT(!ready);
                    ready = true;
                    waiting.swap(continuations);
                }
                for (auto& continuation : waiting)
                {
                    continuation(self);
                }
            }

            // See add_continuation_if_not_ready in the non-void state above.
            template <typename F>
            bool add_continuation_if_not_ready(F& continuation)
            {
                std::lock_guard<hpx::mutex> l(mtx);
                if (ready)
                {
                    return false;
                }
                continuations.emplace_back(HPX_MOVE(continuation));
                return true;
            }
        };

        HPX_CXX_CORE_EXPORT template <typename ReadWriteT, typename ReadT,
            async_rw_mutex_access_type AccessType>
        struct async_rw_mutex_access_wrapper;

        template <typename ReadWriteT, typename ReadT>
        struct async_rw_mutex_access_wrapper<ReadWriteT, ReadT,
            async_rw_mutex_access_type::read>
        {
        private:
            using shared_state_type =
                std::shared_ptr<async_rw_mutex_shared_state<ReadWriteT>>;
            shared_state_type state;

        public:
            async_rw_mutex_access_wrapper() = delete;
            explicit async_rw_mutex_access_wrapper(
                shared_state_type state) noexcept
              : state(HPX_MOVE(state))
            {
            }
            async_rw_mutex_access_wrapper(
                async_rw_mutex_access_wrapper&&) = default;
            async_rw_mutex_access_wrapper& operator=(
                async_rw_mutex_access_wrapper&&) = default;
            async_rw_mutex_access_wrapper(
                async_rw_mutex_access_wrapper const&) = default;
            async_rw_mutex_access_wrapper& operator=(
                async_rw_mutex_access_wrapper const&) = default;

            ReadT& get() const
            {
                HPX_ASSERT(state);
                HPX_ASSERT(state->value);
                // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
                return state->value.value();
            }

            operator ReadT&() const
            {
                return get();
            }
        };

        template <typename ReadWriteT, typename ReadT>
        struct async_rw_mutex_access_wrapper<ReadWriteT, ReadT,
            async_rw_mutex_access_type::readwrite>
        {
        private:
            static_assert(!std::is_void_v<ReadWriteT>,
                "Cannot mix void and non-void type in "
                "async_rw_mutex_access_wrapper wrapper (ReadWriteT is void, "
                "ReadT is non-void)");
            static_assert(!std::is_void_v<ReadT>,
                "Cannot mix void and non-void type in "
                "async_rw_mutex_access_wrapper wrapper (ReadT is void, "
                "ReadWriteT is non-void)");

            using shared_state_type =
                std::shared_ptr<async_rw_mutex_shared_state<ReadWriteT>>;
            shared_state_type state;

        public:
            async_rw_mutex_access_wrapper() = delete;
            explicit async_rw_mutex_access_wrapper(
                shared_state_type state) noexcept
              : state(HPX_MOVE(state))
            {
            }
            async_rw_mutex_access_wrapper(
                async_rw_mutex_access_wrapper&&) = default;
            async_rw_mutex_access_wrapper& operator=(
                async_rw_mutex_access_wrapper&&) = default;
            async_rw_mutex_access_wrapper(
                async_rw_mutex_access_wrapper const&) = delete;
            async_rw_mutex_access_wrapper& operator=(
                async_rw_mutex_access_wrapper const&) = delete;

            ReadWriteT& get()
            {
                HPX_ASSERT(state);
                HPX_ASSERT(state->value);
                // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
                return state->value.value();
            }

            operator ReadWriteT&()
            {
                return get();
            }
        };

        // The void wrappers for read and readwrite are identical, but must be
        // specialized separately to avoid ambiguity with the non-void
        // specializations above.
        template <>
        struct async_rw_mutex_access_wrapper<void, void,
            async_rw_mutex_access_type::read>
        {
        private:
            using shared_state_type =
                std::shared_ptr<async_rw_mutex_shared_state<void>>;
            shared_state_type state;

        public:
            async_rw_mutex_access_wrapper() = delete;
            explicit async_rw_mutex_access_wrapper(
                shared_state_type state) noexcept
              : state(HPX_MOVE(state))
            {
            }
            async_rw_mutex_access_wrapper(
                async_rw_mutex_access_wrapper&&) = default;
            async_rw_mutex_access_wrapper& operator=(
                async_rw_mutex_access_wrapper&&) = default;
            async_rw_mutex_access_wrapper(
                async_rw_mutex_access_wrapper const&) = default;
            async_rw_mutex_access_wrapper& operator=(
                async_rw_mutex_access_wrapper const&) = default;
        };

        template <>
        struct async_rw_mutex_access_wrapper<void, void,
            async_rw_mutex_access_type::readwrite>
        {
        private:
            using shared_state_type =
                std::shared_ptr<async_rw_mutex_shared_state<void>>;
            shared_state_type state;

        public:
            async_rw_mutex_access_wrapper() = delete;
            explicit async_rw_mutex_access_wrapper(
                shared_state_type state) noexcept
              : state(HPX_MOVE(state))
            {
            }
            async_rw_mutex_access_wrapper(
                async_rw_mutex_access_wrapper&&) = default;
            async_rw_mutex_access_wrapper& operator=(
                async_rw_mutex_access_wrapper&&) = default;
            async_rw_mutex_access_wrapper(
                async_rw_mutex_access_wrapper const&) = delete;
            async_rw_mutex_access_wrapper& operator=(
                async_rw_mutex_access_wrapper const&) = delete;
        };
    }    // namespace detail

    /// Read-write mutex where access is granted to a value through senders.
    ///
    /// The wrapped value is accessed through read and readwrite, both of which
    /// return senders which call set_value on a connected receiver when the
    /// wrapped value is safe to read or write. The senders send the value
    /// through a wrapper type which is implicitly convertible to a reference of
    /// the wrapped value. Read-only senders send wrappers that are convertible
    /// to const references.
    ///
    /// A read-write sender gives exclusive access to the wrapped value, while a
    /// read-only sender gives shared (with other read-only senders) access to
    /// the value.
    ///
    /// A void mutex acts as a mutex around some user-managed resource, i.e. the
    /// void mutex does not manage any value and the types sent by the senders
    /// are not convertible. The types sent are copyable and release access to
    /// the protected resource when released.
    ///
    /// The order in which senders call set_value is determined by the order in
    /// which the senders are retrieved from the mutex. Connecting and starting
    /// the senders is thread-safe.
    ///
    /// Retrieving senders from the mutex is not thread-safe.
    ///
    /// The mutex is movable and non-copyable.
    HPX_CXX_CORE_EXPORT template <typename ReadWriteT = void,
        typename ReadT = ReadWriteT,
        typename Allocator = hpx::util::internal_allocator<>>
    class async_rw_mutex;

    // Implementation details:
    //
    // The async_rw_mutex protects access to a given resource using a chain of
    // reference counted shared states, one per access (consecutive read-only
    // accesses share one state). Each shared state holds on to the state of
    // the next access. When a shared state goes out of scope it passes the
    // value on to the next state and marks that state as ready, which runs
    // the continuations waiting on it.
    //
    // A sender only holds on to the shared state of its own access. When the
    // sender is started it adds a continuation to that state, or runs it right
    // away if the state is already ready. The continuation passes a wrapper
    // holding the shared state to set_value. Once the receiver has let the
    // wrapper go out of scope (and all other references to the shared state
    // are out of scope), the next state is made ready.
    //
    // When read-only access follows a previous read-only access the shared
    // state is reused between all consecutive read-only accesses, such that
    // multiple read-only accesses can run concurrently, and the next access
    // (which must be read-write) is triggered once all instances of that
    // shared state have gone out of scope.
    //
    // The mutex itself only keeps the state of the latest access. It does not
    // keep earlier states alive, so an access can run without a later access
    // being requested. A sender that is dropped without being started simply
    // releases its reference.
    //
    // The protected value is moved from state to state and is released when the
    // last shared state is destroyed.

    template <typename Allocator>
    class async_rw_mutex<void, void, Allocator>
    {
    private:
        template <detail::async_rw_mutex_access_type AccessType>
        struct sender;

        using shared_state_type = detail::async_rw_mutex_shared_state<void>;
        using shared_state_ptr_type = std::shared_ptr<shared_state_type>;

    public:
        using read_type = void;
        using readwrite_type = void;

        using read_access_type =
            detail::async_rw_mutex_access_wrapper<readwrite_type, read_type,
                detail::async_rw_mutex_access_type::read>;
        using readwrite_access_type =
            detail::async_rw_mutex_access_wrapper<readwrite_type, read_type,
                detail::async_rw_mutex_access_type::readwrite>;

        using allocator_type = Allocator;

        explicit async_rw_mutex(allocator_type const& alloc = {})
          : alloc(alloc)
        {
        }
        async_rw_mutex(async_rw_mutex&&) = default;
        async_rw_mutex& operator=(async_rw_mutex&&) = default;
        async_rw_mutex(async_rw_mutex const&) = delete;
        async_rw_mutex& operator=(async_rw_mutex const&) = delete;

        sender<detail::async_rw_mutex_access_type::read> read()
        {
            // Consecutive read accesses share the same state, so a new state
            // is only needed after a read-write access.
            if (prev_access == detail::async_rw_mutex_access_type::readwrite)
            {
                new_state();
                prev_access = detail::async_rw_mutex_access_type::read;
            }
            return {state};
        }

        sender<detail::async_rw_mutex_access_type::readwrite> readwrite()
        {
            new_state();
            prev_access = detail::async_rw_mutex_access_type::readwrite;
            return {state};
        }

    private:
        // Creates the state for the next access. The previous state makes it
        // ready once the previous access is done. The mutex does not keep the
        // previous state alive, only the senders and accesses using it do.
        void new_state()
        {
            auto prev_state = HPX_MOVE(state);
            state =
                std::allocate_shared<shared_state_type, allocator_type>(alloc);

            // Only the first access has no previous shared state, so it is
            // ready right away.
            if (HPX_LIKELY(prev_state))
            {
                prev_state->set_next_state(state);
            }
            else
            {
                state->make_ready(nullptr);
            }
        }

        template <detail::async_rw_mutex_access_type AccessType>
        struct sender
        {
            shared_state_ptr_type state;

            using access_type =
                detail::async_rw_mutex_access_wrapper<readwrite_type, read_type,
                    AccessType>;
            using sender_concept = hpx::execution::experimental::sender_t;

            template <typename Self, typename... Env>
            static consteval auto get_completion_signatures() noexcept
                -> hpx::execution::experimental::completion_signatures<
                    hpx::execution::experimental::set_value_t(access_type),
                    hpx::execution::experimental::set_error_t(
                        std::exception_ptr)>
            {
                return {};
            }

            // Sender environment that advertises the HPX-aware sync_wait
            // domain via get_completion_domain<set_value_t>. Without this,
            // stdexec::sync_wait routes through default_domain, whose
            // run_loop OS-blocks the calling thread. Because async_rw_mutex
            // continuations are dispatched on HPX worker threads, OS-blocking
            // the caller deadlocks at low worker counts (--hpx:threads=1).
            struct env_t
            {
                template <typename CPO>
                static constexpr auto query(
                    hpx::execution::experimental::get_completion_domain_t<
                        CPO>) noexcept
                    -> hpx::execution::experimental::detail::sync_wait_domain
                {
                    return {};
                }
            };

            static constexpr env_t get_env() noexcept
            {
                return {};
            }

            template <typename R>
            struct operation_state
            {
                std::decay_t<R> r;
                shared_state_ptr_type state;

                template <typename R_>
                operation_state(R_&& r, shared_state_ptr_type state)
                  : r(HPX_FORWARD(R_, r))
                  , state(HPX_MOVE(state))
                {
                }

                operation_state(operation_state&&) = delete;
                operation_state& operator=(operation_state&&) = delete;
                operation_state(operation_state const&) = delete;
                operation_state& operator=(operation_state const&) = delete;

                void start() & noexcept
                {
                    HPX_ASSERT_MSG(state,
                        "async_rw_lock::sender::operation_state state is "
                        "empty, was the sender already started?");

                    auto continuation =
                        [r = HPX_MOVE(r)](shared_state_ptr_type state) mutable {
                            try
                            {
                                hpx::execution::experimental::set_value(
                                    HPX_MOVE(r), access_type{HPX_MOVE(state)});
                            }
                            catch (...)
                            {
                                hpx::execution::experimental::set_error(
                                    HPX_MOVE(r), std::current_exception());
                            }
                        };

                    // The continuation may run on another thread as soon as it
                    // is queued, and that may end the lifetime of this
                    // operation state, so we don't touch any members after
                    // queueing it.
                    auto s = HPX_MOVE(state);
                    if (!s->add_continuation_if_not_ready(continuation))
                    {
                        // The previous access is already done (or there was
                        // none). We can trigger the continuation right away.
                        continuation(HPX_MOVE(s));
                    }
                }
            };

            template <typename R>
            auto connect(R&& r) &&
            {
                return operation_state<R>{HPX_FORWARD(R, r), HPX_MOVE(state)};
            }
        };

        allocator_type alloc;

        detail::async_rw_mutex_access_type prev_access =
            detail::async_rw_mutex_access_type::readwrite;

        shared_state_ptr_type state;
    };

    HPX_CXX_CORE_EXPORT template <typename ReadWriteT, typename ReadT,
        typename Allocator>
    class async_rw_mutex
    {
    private:
        static_assert(!std::is_void_v<ReadWriteT>,
            "Cannot mix void and non-void type in async_rw_mutex (ReadWriteT "
            "is void, ReadT is non-void)");
        static_assert(!std::is_void_v<ReadT>,
            "Cannot mix void and non-void type in async_rw_mutex (ReadT is "
            "void, ReadWriteT is non-void)");

        template <detail::async_rw_mutex_access_type AccessType>
        struct sender;

    public:
        using read_type = std::decay_t<ReadT> const;
        using readwrite_type = std::decay_t<ReadWriteT>;
        using value_type = readwrite_type;

        using read_access_type =
            detail::async_rw_mutex_access_wrapper<readwrite_type, read_type,
                detail::async_rw_mutex_access_type::read>;
        using readwrite_access_type =
            detail::async_rw_mutex_access_wrapper<readwrite_type, read_type,
                detail::async_rw_mutex_access_type::readwrite>;

        using allocator_type = Allocator;

        async_rw_mutex() = delete;
        template <typename U,
            typename = std::enable_if_t<
                !std::is_same_v<std::decay_t<U>, async_rw_mutex>>>
        explicit async_rw_mutex(U&& u, allocator_type const& alloc = {})
          : value(HPX_FORWARD(U, u))
          , alloc(alloc)
        {
        }
        async_rw_mutex(async_rw_mutex&&) = default;
        async_rw_mutex& operator=(async_rw_mutex&&) = default;
        async_rw_mutex(async_rw_mutex const&) = delete;
        async_rw_mutex& operator=(async_rw_mutex const&) = delete;

        sender<detail::async_rw_mutex_access_type::read> read()
        {
            // Consecutive read accesses share the same state, so a new state
            // is only needed after a read-write access.
            if (prev_access == detail::async_rw_mutex_access_type::readwrite)
            {
                new_state();
                prev_access = detail::async_rw_mutex_access_type::read;
            }
            return {state};
        }

        sender<detail::async_rw_mutex_access_type::readwrite> readwrite()
        {
            new_state();
            prev_access = detail::async_rw_mutex_access_type::readwrite;
            return {state};
        }

    private:
        // Creates the state for the next access. The previous state passes the
        // value on and makes the new state ready once the previous access is
        // done. The mutex does not keep the previous state alive, only the
        // senders and accesses using it do.
        void new_state()
        {
            auto prev_state = HPX_MOVE(state);
            state =
                std::allocate_shared<shared_state_type, allocator_type>(alloc);

            // Only the first access has no previous shared state. It gets the
            // value directly and is ready right away.
            if (HPX_LIKELY(prev_state))    //-V1051
            {
                prev_state->set_next_state(state);
            }
            else
            {
                move_value_to_first_state();
                state->make_ready(nullptr);
            }
        }

        // The first access moves the value into its shared state. If that
        // throws, the state is dropped (with the exception, as a shared state
        // must hold a value or an exception when it is destroyed) and the
        // mutex is left as before the access, so that it can be destroyed or
        // accessed again.
        void move_value_to_first_state()
        {
            try
            {
                state->set_value(HPX_MOVE(value));
            }
            catch (...)
            {
                state->set_error(std::current_exception());
                state.reset();
                prev_access = detail::async_rw_mutex_access_type::readwrite;
                throw;
            }
        }

        using shared_state_type =
            detail::async_rw_mutex_shared_state<value_type>;
        using shared_state_ptr_type = std::shared_ptr<shared_state_type>;

        template <detail::async_rw_mutex_access_type AccessType>
        struct sender
        {
            shared_state_ptr_type state;

            using access_type =
                detail::async_rw_mutex_access_wrapper<readwrite_type, read_type,
                    AccessType>;

            using sender_concept = hpx::execution::experimental::sender_t;

            template <typename Self, typename... Env>
            static consteval auto get_completion_signatures() noexcept
                -> hpx::execution::experimental::completion_signatures<
                    hpx::execution::experimental::set_value_t(access_type),
                    hpx::execution::experimental::set_error_t(
                        std::exception_ptr)>
            {
                return {};
            }

            // Sender environment that advertises the HPX-aware sync_wait
            // domain via get_completion_domain<set_value_t>. Without this,
            // stdexec::sync_wait routes through default_domain, whose
            // run_loop OS-blocks the calling thread. Because async_rw_mutex
            // continuations are dispatched on HPX worker threads, OS-blocking
            // the caller deadlocks at low worker counts (--hpx:threads=1).
            struct env_t
            {
                template <typename CPO>
                static constexpr auto query(
                    hpx::execution::experimental::get_completion_domain_t<
                        CPO>) noexcept
                    -> hpx::execution::experimental::detail::sync_wait_domain
                {
                    return {};
                }
            };

            constexpr env_t get_env() const noexcept
            {
                return {};
            }

            template <typename R>
            struct operation_state
            {
                std::decay_t<R> r;
                shared_state_ptr_type state;

                template <typename R_>
                operation_state(R_&& r, shared_state_ptr_type state)
                  : r(HPX_FORWARD(R_, r))
                  , state(HPX_MOVE(state))
                {
                }

                operation_state(operation_state&&) = delete;
                operation_state& operator=(operation_state&&) = delete;
                operation_state(operation_state const&) = delete;
                operation_state& operator=(operation_state const&) = delete;

                void start() & noexcept
                {
                    HPX_ASSERT_MSG(state,
                        "async_rw_lock::sender::operation_state state is "
                        "empty, was the sender already started?");

                    auto continuation =
                        [r = HPX_MOVE(r)](shared_state_ptr_type state) mutable {
                            // If the previous release() failed to move the
                            // value, it stored an exception on the state.
                            // Forward it to the receiver instead of trying
                            // to construct a (valueless) access wrapper.
                            if (state && state->exception)
                            {
                                hpx::execution::experimental::set_error(
                                    HPX_MOVE(r), state->exception);
                                return;
                            }
                            try
                            {
                                hpx::execution::experimental::set_value(
                                    HPX_MOVE(r), access_type{HPX_MOVE(state)});
                            }
                            catch (...)
                            {
                                hpx::execution::experimental::set_error(
                                    HPX_MOVE(r), std::current_exception());
                            }
                        };

                    // The continuation may run on another thread as soon as it
                    // is queued, and that may end the lifetime of this
                    // operation state, so we don't touch any members after
                    // queueing it.
                    auto s = HPX_MOVE(state);
                    if (!s->add_continuation_if_not_ready(continuation))
                    {
                        // The previous access is already done (or there was
                        // none). We can trigger the continuation right away.
                        continuation(HPX_MOVE(s));
                    }
                }
            };

            template <typename R>
            auto connect(R&& r) &&
            {
                return operation_state<R>{HPX_FORWARD(R, r), HPX_MOVE(state)};
            }
        };

        value_type value;
        allocator_type alloc;

        detail::async_rw_mutex_access_type prev_access =
            detail::async_rw_mutex_access_type::readwrite;

        shared_state_ptr_type state;
    };
}    // namespace hpx::experimental
