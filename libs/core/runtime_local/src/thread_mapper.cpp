//  Copyright (c) 2012 Maciej Brodowicz
//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/runtime_local/os_thread_type.hpp>
#include <hpx/runtime_local/thread_mapper.hpp>

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(HPX_WINDOWS)
#include <windows.h>
#else
#include <pthread.h>
#endif

#if defined(HPX_HAVE_PAPI) && defined(__linux__) && !defined(__ANDROID) &&     \
    !defined(ANDROID)
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace hpx::util {

    namespace detail {

        ///////////////////////////////////////////////////////////////////////
        std::uint64_t get_system_thread_id()
        {
#if defined(HPX_WINDOWS)
            return static_cast<std::uint64_t>(::GetCurrentThreadId());
#else
            return std::uint64_t(::pthread_self());
#endif
        }

        // thread-specific data
        os_thread_data::os_thread_data(
            std::string label, runtime_local::os_thread_type const type)
          : label_(HPX_MOVE(label))
          , id_(std::this_thread::get_id())
          , tid_(get_system_thread_id())
#if defined(HPX_HAVE_PAPI) && defined(__linux__) && !defined(__ANDROID) &&     \
    !defined(ANDROID)
          , linux_tid_(syscall(SYS_gettid))
#endif
          , type_(type)
        {
        }

    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    thread_mapper::thread_mapper() = default;

    thread_mapper::~thread_mapper()
    {
        std::scoped_lock m(mtx_);

        for (auto& [index, tinfo] : thread_map_)
        {
            if (tinfo.cleanup_)
            {
                [[maybe_unused]] auto _ = tinfo.cleanup_(index);
            }
        }
    }

    std::uint32_t thread_mapper::register_thread(
        char const* name, runtime_local::os_thread_type type)
    {
        std::unique_lock m(mtx_);

        auto const tid = detail::get_system_thread_id();
        for (auto const& entry : thread_map_)
        {
            if (entry.second.tid_ == tid)
            {
                m.unlock();

                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "thread_mapper::register_thread",
                    "thread already registered");
            }
        }

        // Callers can retain an index after unregistration, so do not reuse it.
        if (next_index_ == invalid_index)
        {
            m.unlock();
            HPX_THROW_EXCEPTION(hpx::error::out_of_memory,
                "thread_mapper::register_thread", "thread indices exhausted");
        }

        auto const entry =
            thread_map_.try_emplace(next_index_, name, type).first;
        auto const on_error =
            hpx::experimental::scope_fail([&] { thread_map_.erase(entry); });
        label_map_[name] = next_index_;
        return next_index_++;
    }

    bool thread_mapper::unregister_thread()
    {
        std::scoped_lock m(mtx_);

        auto const tid = detail::get_system_thread_id();
        for (auto it = thread_map_.begin(); it != thread_map_.end(); ++it)
        {
            auto& [index, tinfo] = *it;
            if (tinfo.tid_ == tid)
            {
                label_map_.erase(tinfo.label_);
                if (tinfo.cleanup_)
                {
                    [[maybe_unused]] auto _ = tinfo.cleanup_(index);
                }

                thread_map_.erase(it);
                return true;
            }
        }
        return false;
    }

    bool thread_mapper::register_callback(
        std::uint32_t const tix, callback_type const& cb)
    {
        std::scoped_lock m(mtx_);

        auto const it = thread_map_.find(tix);
        if (it == thread_map_.end())
        {
            return false;
        }

        it->second.cleanup_ = cb;
        return true;
    }

    bool thread_mapper::revoke_callback(std::uint32_t const tix)
    {
        std::scoped_lock m(mtx_);

        auto const it = thread_map_.find(tix);
        if (it == thread_map_.end())
        {
            return false;
        }

        it->second.cleanup_.reset();
        return true;
    }

    std::thread::id thread_mapper::get_thread_id(std::uint32_t const tix) const
    {
        std::scoped_lock m(mtx_);

        auto const it = thread_map_.find(tix);
        return it == thread_map_.end() ? std::thread::id{} : it->second.id_;
    }

    std::uint64_t thread_mapper::get_thread_native_handle(
        std::uint32_t const tix) const
    {
        std::scoped_lock m(mtx_);

        auto const it = thread_map_.find(tix);
        return it == thread_map_.end() ? thread_mapper::invalid_tid :
                                         it->second.tid_;
    }

#if defined(HPX_HAVE_PAPI) && defined(__linux__) && !defined(__ANDROID) &&     \
    !defined(ANDROID)
    pid_t thread_mapper::get_linux_thread_id(std::uint32_t tix) const
    {
        std::lock_guard<mutex_type> m(mtx_);

        auto const it = thread_map_.find(tix);
        return it == thread_map_.end() ? -1 : it->second.linux_tid_;
    }
#endif

    std::string thread_mapper::get_thread_label(std::uint32_t const tix) const
    {
        std::scoped_lock m(mtx_);

        auto const it = thread_map_.find(tix);
        return it == thread_map_.end() ? std::string{} : it->second.label_;
    }

    runtime_local::os_thread_type thread_mapper::get_thread_type(
        std::uint32_t const tix) const
    {
        std::scoped_lock m(mtx_);

        auto const it = thread_map_.find(tix);
        return it == thread_map_.end() ?
            runtime_local::os_thread_type::unknown :
            it->second.type_;
    }

    std::uint32_t thread_mapper::get_thread_index(
        std::string const& label) const
    {
        std::scoped_lock m(mtx_);

        auto const it = label_map_.find(label);
        if (it == label_map_.end())
        {
            return invalid_index;
        }
        return it->second;
    }

    std::pair<std::uint32_t, bool> thread_mapper::get_preferred_thread_index(
        std::string const& preferred, std::string const& fallback) const
    {
        std::scoped_lock m(mtx_);

        auto const preferred_it = label_map_.find(preferred);
        if (preferred_it != label_map_.end())
        {
            return {static_cast<std::uint32_t>(preferred_it->second), true};
        }

        auto const fallback_it = label_map_.find(fallback);
        return {fallback_it == label_map_.end() ?
                invalid_index :
                static_cast<std::uint32_t>(fallback_it->second),
            false};
    }

    std::uint32_t thread_mapper::get_thread_count() const
    {
        std::scoped_lock m(mtx_);

        return static_cast<std::uint32_t>(label_map_.size());
    }

    // retrieve all data stored for a given thread
    os_thread_data thread_mapper::get_os_thread_data(
        std::string const& label) const
    {
        std::scoped_lock m(mtx_);

        auto const it = label_map_.find(label);
        if (it == label_map_.end())
        {
            return runtime_local::os_thread_data{.label_ = "",
                .id_ = std::thread::id{},
                .native_handle_ = thread_mapper::invalid_tid,
                .type_ = runtime_local::os_thread_type::unknown};
        }

        auto const thread = thread_map_.find(it->second);
        if (thread == thread_map_.end())
        {
            return runtime_local::os_thread_data{.label_ = "",
                .id_ = std::thread::id{},
                .native_handle_ = thread_mapper::invalid_tid,
                .type_ = runtime_local::os_thread_type::unknown};
        }

        auto const& tinfo = thread->second;
        return runtime_local::os_thread_data{.label_ = tinfo.label_,
            .id_ = tinfo.id_,
            .native_handle_ = tinfo.tid_,
            .type_ = tinfo.type_};
    }

    bool thread_mapper::enumerate_os_threads(
        hpx::function<bool(os_thread_data const&)> const& f) const
    {
        std::vector<os_thread_data> snapshot;
        {
            std::scoped_lock m(mtx_);
            snapshot.reserve(thread_map_.size());
            for (auto const& entry : thread_map_)
            {
                auto const& tinfo = entry.second;
                snapshot.push_back(os_thread_data{.label_ = tinfo.label_,
                    .id_ = tinfo.id_,
                    .native_handle_ = tinfo.tid_,
                    .type_ = tinfo.type_});
            }
        }

        for (auto const& data : snapshot)
        {
            if (!f(data))
            {
                return false;
            }
        }
        return true;
    }
}    // namespace hpx::util
