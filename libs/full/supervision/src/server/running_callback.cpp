//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/threading_base.hpp>

#include <hpx/supervision/server/running_callback.hpp>

#include <mutex>

namespace hpx::supervision::server::detail {

    // Intrusive list of the callbacks currently running, most recent first.
    // Each running_callback is its own node, so linking and unlinking do not
    // allocate. The head and the links are guarded by this mutex.
    namespace {

        hpx::spinlock& running_callbacks_mtx()
        {
            static hpx::spinlock mtx;
            return mtx;
        }

        running_callback*& running_callbacks_head()
        {
            static running_callback* head = nullptr;
            return head;
        }
    }    // namespace

    running_callback::running_callback(naming::gid_type const& agent,
        observer_kind kind, hpx::function_ref<void()> finish) noexcept
      : thread_(threads::get_self_id())
      , agent_(agent)
      , kind_(kind)
      , finish_(finish)
    {
        std::scoped_lock<hpx::spinlock> l(running_callbacks_mtx());
        next_ = running_callbacks_head();
        running_callbacks_head() = this;
    }

    running_callback::~running_callback()
    {
        {
            std::scoped_lock<hpx::spinlock> l(running_callbacks_mtx());
            for (running_callback** link = &running_callbacks_head();
                *link != nullptr; link = &(*link)->next_)
            {
                if (*link == this)
                {
                    *link = next_;
                    break;
                }
            }
        }

        // finished_ is only ever set by this thread
        if (!finished_)
        {
            finish_();
        }
    }

    void finish_running_callback(
        hpx::id_type const& observer_handle, observer_kind kind)
    {
        threads::thread_id_type const self = threads::get_self_id();
        naming::gid_type const agent = observer_handle.get_gid();

        running_callback* found = nullptr;
        {
            std::scoped_lock<hpx::spinlock> l(running_callbacks_mtx());
            for (running_callback* c = running_callbacks_head(); c != nullptr;
                c = c->next_)
            {
                if (c->thread_ == self && c->agent_ == agent &&
                    c->kind_ == kind && !c->finished_)
                {
                    found = c;
                    found->finished_ = true;
                    break;
                }
            }
        }

        if (found != nullptr)
        {
            found->finish_();
        }
    }
}    // namespace hpx::supervision::server::detail
