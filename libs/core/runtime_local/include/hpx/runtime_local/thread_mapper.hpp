//  Copyright (c) 2012 Maciej Brodowicz
//  Copyright (c) 2020-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/runtime_local/os_thread_type.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <map>
#include <string>
#include <thread>
#include <utility>
#endif

#include <hpx/config/warnings_prefix.hpp>

#if defined(HPX_HAVE_PAPI) && defined(__linux__) && !defined(__ANDROID) &&     \
    !defined(ANDROID)
#include <sys/syscall.h>
#endif

namespace hpx::util {

    ///////////////////////////////////////////////////////////////////////////
    // enumerates active OS threads and maintains their metadata

    HPX_CXX_CORE_EXPORT class thread_mapper;

    namespace detail {

        // type for callback function invoked when thread is unregistered
        using thread_mapper_callback_type = hpx::function<bool(std::uint32_t)>;

        // thread-specific data
        class HPX_CORE_EXPORT os_thread_data
        {
        public:
            os_thread_data() = default;

            /// Construct metadata for the current OS thread.
            /// \param label The thread label.
            /// \param type The runtime thread type.
            os_thread_data(
                std::string label, runtime_local::os_thread_type type);

        protected:
            friend class util::thread_mapper;

        private:
            // label of this thread
            std::string label_;

            // associated thread ID, typically an ID of a kernel thread
            std::thread::id id_;

            // the native_handle() of the associated thread
            std::uint64_t tid_ = 0;

#if defined(HPX_HAVE_PAPI) && defined(__linux__) && !defined(__ANDROID) &&     \
    !defined(ANDROID)
            // the Linux thread id (required by PAPI)
            pid_t linux_tid_ = 0;
#endif

            // callback function invoked when unregistering a thread
            thread_mapper_callback_type cleanup_;

            // type of this OS thread in the context of the runtime
            runtime_local::os_thread_type type_ = os_thread_type::unknown;
        };
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    /// Tracks registered OS threads and their metadata.
    HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT thread_mapper
    {
    public:
        thread_mapper(thread_mapper const&) = delete;
        thread_mapper(thread_mapper&&) = delete;
        thread_mapper& operator=(thread_mapper const&) = delete;
        thread_mapper& operator=(thread_mapper&&) = delete;

        /// Callback invoked when a registered thread is unregistered.
        using callback_type = detail::thread_mapper_callback_type;

        /// Sentinel indicating an invalid thread index.
        static constexpr std::uint32_t invalid_index =
            static_cast<std::uint32_t>(-1);

        /// Sentinel indicating an invalid low-level thread ID.
        static constexpr std::uint64_t invalid_tid =
            static_cast<std::uint64_t>(-1);

        thread_mapper();
        ~thread_mapper();

        ///////////////////////////////////////////////////////////////////////
        /// Registers the calling OS thread with a unique label.
        std::uint32_t register_thread(
            char const* name, runtime_local::os_thread_type type);

        /// Unregisters the calling OS thread.
        bool unregister_thread();

        ///////////////////////////////////////////////////////////////////////
        /// Returns the unique index associated with a registered thread label.
        std::uint32_t get_thread_index(std::string const& label) const;

        /// Looks up both labels under one lock, preferring the first.
        /// Returns the index (or invalid_index) and whether preferred matched.
        std::pair<std::uint32_t, bool> get_preferred_thread_index(
            std::string const& preferred, std::string const& fallback) const;

        /// Returns the number of registered threads.
        std::uint32_t get_thread_count() const;

        ///////////////////////////////////////////////////////////////////////
        /// Registers a callback invoked when the specified thread unregisters.
        bool register_callback(std::uint32_t tix, callback_type const&);

        /// Removes the callback registered for the specified thread.
        bool revoke_callback(std::uint32_t tix);

        /// Returns the standard thread ID for the specified thread.
        std::thread::id get_thread_id(std::uint32_t tix) const;

        /// Returns the low-level native handle for the specified thread.
        std::uint64_t get_thread_native_handle(std::uint32_t tix) const;

#if defined(HPX_HAVE_PAPI) && defined(__linux__) && !defined(__ANDROID) &&     \
    !defined(ANDROID)
        pid_t get_linux_thread_id(std::uint32_t tix) const;
#endif

        /// Returns an owning copy of the specified registered thread's label.
        /// Keep the returned string alive while using a view of its contents.
        std::string get_thread_label(std::uint32_t tix) const;

        /// Returns the type of the specified registered thread.
        runtime_local::os_thread_type get_thread_type(std::uint32_t tix) const;

        /// Enumerates currently registered OS threads using the supplied
        /// function.
        bool enumerate_os_threads(
            hpx::function<bool(os_thread_data const&)> const& f) const;

        /// Returns the data stored for the thread with the given label.
        os_thread_data get_os_thread_data(std::string const& label) const;

    private:
        using mutex_type = hpx::spinlock;

        using thread_map_type = std::map<std::uint32_t, detail::os_thread_data>;
        using label_map_type = std::map<std::string, std::uint32_t>;

        // main lock
        mutable mutex_type mtx_ = mutex_type("thread_mapper");

        // mapping from thread IDs to thread indices
        thread_map_type thread_map_;
        std::uint32_t next_index_ = 0;

        // mapping between HPX thread labels and thread indices
        label_map_type label_map_;
    };
}    // namespace hpx::util

#include <hpx/config/warnings_suffix.hpp>
