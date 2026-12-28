//  Copyright (c) 2017-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file scoped_annotation.hpp
/// \page hpx::scoped_annotation
/// \headerfile hpx/functional.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
#include <hpx/modules/tracing.hpp>
#include <hpx/threading_base/thread_data.hpp>
#include <hpx/threading_base/thread_description.hpp>
#include <hpx/threading_base/thread_helpers.hpp>
#endif

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <type_traits>
#endif

namespace hpx {

    namespace detail {

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT char const*
        store_function_annotation(std::string name);
    }    // namespace detail

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
    ///////////////////////////////////////////////////////////////////////////
#if defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT struct [[nodiscard]] scoped_annotation
    {
        scoped_annotation(scoped_annotation const&) = delete;
        scoped_annotation(scoped_annotation&&) = delete;
        scoped_annotation& operator=(scoped_annotation const&) = delete;
        scoped_annotation& operator=(scoped_annotation&&) = delete;

        explicit constexpr scoped_annotation(char const*) noexcept {}

        template <typename F>
        explicit HPX_HOST_DEVICE constexpr scoped_annotation(F&&) noexcept
        {
        }

        // add empty (but non-trivial) destructor to silence warnings
        HPX_HOST_DEVICE ~scoped_annotation() {}
    };
#elif defined(HPX_HAVE_THREAD_DESCRIPTION)
    HPX_CXX_CORE_EXPORT struct [[nodiscard]] scoped_annotation
    {
        scoped_annotation(scoped_annotation const&) = delete;
        scoped_annotation(scoped_annotation&&) = delete;
        scoped_annotation& operator=(scoped_annotation const&) = delete;
        scoped_annotation& operator=(scoped_annotation&&) = delete;

        explicit scoped_annotation(char const* name)
        {
            auto const* self = hpx::threads::get_self_ptr();
            if (self != nullptr)
            {
                thrd_ = threads::get_thread_id_data(self->get_thread_id());
                desc_ = thrd_->set_description(name);

#if defined(HPX_HAVE_TRACING)
                if (auto timer_data = threads::get_self_timer_data();
                    timer_data.valid())
                {
                    hpx::tracing::update_task_timer(timer_data, name);
                    threads::set_self_timer_data(HPX_MOVE(timer_data));
                }
#endif
            }
        }

        explicit scoped_annotation(std::string name)
        {
            auto const* self = hpx::threads::get_self_ptr();
            if (self != nullptr)
            {
                char const* name_c_str =
                    detail::store_function_annotation(HPX_MOVE(name));
                thrd_ = threads::get_thread_id_data(self->get_thread_id());
                desc_ = thrd_->set_description(name_c_str);

#if defined(HPX_HAVE_TRACING)
                if (auto timer_data = threads::get_self_timer_data();
                    timer_data.valid())
                {
                    hpx::tracing::update_task_timer(timer_data, name_c_str);
                    threads::set_self_timer_data(HPX_MOVE(timer_data));
                }
#endif
            }
        }

        template <typename F,
            typename =
                std::enable_if_t<!std::is_same_v<std::decay_t<F>, std::string>>>
        explicit scoped_annotation(F&& f)
        {
#if !defined(HPX_HAVE_THREAD_DESCRIPTION_FULL)
            // A function without a name of its own would be described by the
            // current description: nothing would change. Done for every
            // continuation, so it's skipped. An explicit description and an
            // action (named by its own overload) are set.
            if constexpr (!std::is_same_v<std::decay_t<F>,
                              hpx::threads::thread_description> &&
                !traits::is_action_v<std::decay_t<F>>)
            {
                if (traits::get_function_annotation<std::decay_t<F>>::call(f) ==
                    nullptr)
                {
                    return;
                }
            }
#endif
            auto const* self = hpx::threads::get_self_ptr();
            if (self != nullptr)
            {
                hpx::threads::thread_description const desc(f);
                thrd_ = threads::get_thread_id_data(self->get_thread_id());
                desc_ = thrd_->set_description(desc);

#if defined(HPX_HAVE_TRACING)
                // the timer is named after the new description (desc_ holds
                // the one before). A description by address has no name.
                if (char const* name =
                        threads::detail::get_description_or(desc, nullptr);
                    name != nullptr)
                {
                    if (auto timer_data = threads::get_self_timer_data();
                        timer_data.valid())
                    {
                        hpx::tracing::update_task_timer(timer_data, name);
                        threads::set_self_timer_data(HPX_MOVE(timer_data));
                    }
                }
#endif
            }
        }

        ~scoped_annotation()
        {
            // the description is given back only on the thread it was taken
            // from: a guard can be destroyed on another thread (in a coroutine
            // frame resumed elsewhere), when the thread that created it may
            // have ended and its data may have been reused
            if (thrd_ == nullptr)
            {
                return;
            }

            auto const* self = hpx::threads::get_self_ptr();
            if (self != nullptr &&
                threads::get_thread_id_data(self->get_thread_id()) == thrd_)
            {
                thrd_->set_description(desc_);

#if defined(HPX_HAVE_TRACING)
                // the timer gets its name back as well: a thread that lives
                // on (a fork-join executor's worker) would otherwise report
                // the code after this scope under this scope's name. A
                // description by address has no name to give back.
                if (char const* name =
                        threads::detail::get_description_or(desc_, nullptr);
                    name != nullptr)
                {
                    if (auto timer_data = threads::get_self_timer_data();
                        timer_data.valid())
                    {
                        hpx::tracing::update_task_timer(timer_data, name);
                        threads::set_self_timer_data(HPX_MOVE(timer_data));
                    }
                }
#endif
            }
        }

        // the thread whose description was changed, if any (only compared,
        // the destructor writes to the current thread)
        threads::thread_data* thrd_ = nullptr;
        hpx::threads::thread_description desc_;
    };
#else
    HPX_CXX_CORE_EXPORT struct [[nodiscard]] scoped_annotation
    {
        scoped_annotation(scoped_annotation const&) = delete;
        scoped_annotation(scoped_annotation&&) = delete;
        scoped_annotation& operator=(scoped_annotation const&) = delete;
        scoped_annotation& operator=(scoped_annotation&&) = delete;

        explicit scoped_annotation(char const* name)
        {
            auto const* self = hpx::threads::get_self_ptr();
            if (self != nullptr)
            {
                desc_ = threads::get_thread_id_data(self->get_thread_id())
                            ->set_description(name);

#if defined(HPX_HAVE_TRACING)
                if (auto timer_data = threads::get_self_timer_data();
                    timer_data.valid())
                {
                    hpx::tracing::update_task_timer(timer_data, name);
                    threads::set_self_timer_data(HPX_MOVE(timer_data));
                }
#endif
            }
        }

        explicit scoped_annotation(std::string name)
        {
            auto const* self = hpx::threads::get_self_ptr();
            if (self != nullptr)
            {
                char const* name_c_str =
                    detail::store_function_annotation(HPX_MOVE(name));
                desc_ = threads::get_thread_id_data(self->get_thread_id())
                            ->set_description(name_c_str);

#if defined(HPX_HAVE_TRACING)
                if (auto timer_data = threads::get_self_timer_data();
                    timer_data.valid())
                {
                    hpx::tracing::update_task_timer(timer_data, name_c_str);
                    threads::set_self_timer_data(HPX_MOVE(timer_data));
                }
#endif
            }
        }

        template <typename F,
            typename =
                std::enable_if_t<!std::is_same_v<std::decay_t<F>, std::string>>>
        explicit scoped_annotation(F&& f)
        {
            auto const* self = hpx::threads::get_self_ptr();
            if (self != nullptr)
            {
                desc_ =
                    threads::get_thread_id_data(self->get_thread_id())
                        ->set_description(hpx::threads::thread_description(f));
            }
        }

        ~scoped_annotation()
        {
            auto const* self = hpx::threads::get_self_ptr();
            if (self != nullptr)
            {
                threads::get_thread_id_data(self->get_thread_id())
                    ->set_description(desc_);
            }
        }

        hpx::threads::thread_description desc_;
    };
#endif

#else
    /// \brief scoped_annotation associates a \c name with a section of code
    ///        (scope). It can be used to visualize code execution in profiling
    ///        tools like \a Intel \a VTune, \a Apex \a Profiler, etc. That
    ///        allows analyzing performance to figure out which part(s) of code
    ///        is (are) responsible for performance degradation, etc.
    HPX_CXX_CORE_EXPORT struct [[nodiscard]] scoped_annotation
    {
        scoped_annotation(scoped_annotation const&) = delete;
        scoped_annotation(scoped_annotation&&) = delete;
        scoped_annotation& operator=(scoped_annotation const&) = delete;
        scoped_annotation& operator=(scoped_annotation&&) = delete;

        explicit constexpr scoped_annotation(char const* /*name*/) noexcept {}

        template <typename F>
        explicit HPX_HOST_DEVICE constexpr scoped_annotation(F&& /*f*/) noexcept
        {
        }

        // add empty (but non-trivial) destructor to silence warnings
        HPX_HOST_DEVICE ~scoped_annotation() {}
    };
#endif
}    // namespace hpx
