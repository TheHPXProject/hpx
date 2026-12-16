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

#include <algorithm>
#include <mutex>
#include <vector>

namespace hpx::supervision::server::detail {

    namespace {

        hpx::spinlock& running_callbacks_mtx()
        {
            static hpx::spinlock mtx;
            return mtx;
        }

        std::vector<running_callback*>& running_callbacks()
        {
            static std::vector<running_callback*> callbacks;
            return callbacks;
        }
    }    // namespace

    running_callback::running_callback(
        naming::gid_type const& agent, hpx::function_ref<void()> finish)
      : thread_(threads::get_self_id())
      , agent_(agent)
      , finish_(finish)
    {
        std::scoped_lock<hpx::spinlock> l(running_callbacks_mtx());
        running_callbacks().push_back(this);
    }

    running_callback::~running_callback()
    {
        {
            std::scoped_lock<hpx::spinlock> l(running_callbacks_mtx());
            std::erase(running_callbacks(), this);
        }

        // finished_ is only ever set by this thread
        if (!finished_)
        {
            finish_();
        }
    }

    void finish_running_callback(hpx::id_type const& observer_handle)
    {
        threads::thread_id_type const self = threads::get_self_id();
        naming::gid_type const agent = observer_handle.get_gid();

        running_callback* found = nullptr;
        {
            std::scoped_lock<hpx::spinlock> l(running_callbacks_mtx());
            auto& callbacks = running_callbacks();
            auto const it = std::find_if(
                callbacks.rbegin(), callbacks.rend(), [&](auto const* c) {
                    return c->thread_ == self && c->agent_ == agent &&
                        !c->finished_;
                });
            if (it != callbacks.rend())
            {
                found = *it;
                found->finished_ = true;
            }
        }

        if (found != nullptr)
        {
            found->finish_();
        }
    }
}    // namespace hpx::supervision::server::detail
