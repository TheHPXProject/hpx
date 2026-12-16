//  Copyright (c) 2026 Khushvendra Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/lock_registration.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/threading_base.hpp>

#include <hpx/supervision/server/running_callback.hpp>

#include <cstdint>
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

        std::uint64_t& last_delivery()
        {
            static std::uint64_t last = 0;
            return last;
        }
    }    // namespace

    running_callback::running_callback(naming::gid_type const& agent,
        hpx::function_ref<void()> finish) noexcept
      : delivery_(0)
      , thread_(threads::get_self_id())
      , agent_(agent)
      , finish_(finish)
    {
        std::scoped_lock<hpx::spinlock> l(running_callbacks_mtx());
        delivery_ = ++last_delivery();
        next_ = running_callbacks_head();
        running_callbacks_head() = this;
    }

    running_callback::~running_callback()
    {
        bool finished = false;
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

            // finish_running_callback() sets finished_ while holding the
            // mutex, possibly on another thread
            finished = finished_;
        }

        if (!finished)
        {
            finish_();
        }
    }

    std::uint64_t running_delivery(hpx::id_type const& observer_handle)
    {
        threads::thread_id_type const self = threads::get_self_id();
        if (self == threads::invalid_thread_id)
        {
            return 0;    // not called on an HPX thread
        }
        naming::gid_type const agent = observer_handle.get_gid();

        std::scoped_lock<hpx::spinlock> l(running_callbacks_mtx());
        for (running_callback const* c = running_callbacks_head(); c != nullptr;
            c = c->next_)
        {
            if (c->thread_ == self && c->agent_ == agent && !c->finished_)
            {
                return c->delivery_;
            }
        }
        return 0;
    }

    void finish_running_callback(std::uint64_t const delivery)
    {
        if (delivery == 0)
        {
            return;
        }

        // The callback may run on another thread and return at any time.
        // Finishing its delivery while holding the mutex keeps its
        // running_callback from being unlinked and destroyed meanwhile.
        using unique_lock = std::unique_lock<hpx::spinlock>;
        unique_lock l(running_callbacks_mtx());
        util::ignore_while_checking<unique_lock> il(&l);

        for (running_callback* c = running_callbacks_head(); c != nullptr;
            c = c->next_)
        {
            if (c->delivery_ == delivery)
            {
                if (!c->finished_)
                {
                    c->finished_ = true;
                    c->finish_();
                }
                return;
            }
        }
    }
}    // namespace hpx::supervision::server::detail
