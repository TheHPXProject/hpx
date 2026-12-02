//  Copyright (c) 2016-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/async_combinators.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_local.hpp>

#include <hpx/components/process/child.hpp>
#include <hpx/components/process/server/child.hpp>

#include <hpx/modules/process_local.hpp>

#include <functional>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
HPX_REGISTER_ACTION(hpx::components::process::server::child::terminate_action,
    hpx_components_process_server_child_terminate_action)

HPX_REGISTER_ACTION(
    hpx::components::process::server::child::wait_for_exit_action,
    hpx_components_process_server_child_wait_for_exit)

namespace hpx::components::process::server {

    hpx::shared_future<void> child::all_forwarded(
        std::vector<hpx::future<void>>&& forwardings)
    {
        return hpx::when_all(HPX_MOVE(forwardings))
            .then(hpx::launch::sync,
                [](hpx::future<std::vector<hpx::future<void>>> all) {
                    std::vector<hpx::future<void>> ended = all.get();
                    for (auto& forwarding : ended)
                    {
                        // the first error is reported
                        if (forwarding.has_exception())
                            forwarding.get();
                    }
                })
            .share();
    }

    void child::terminate()
    {
        // a child whose exit was collected is gone (on POSIX systems its pid
        // may already be another process's)
        if (!exited_)
            hpx::process::terminate(child_);
    }

    int child::wait_for_exit()
    {
        int const exit_code = hpx::run_as_os_thread([this]() {
            int const code = hpx::process::wait_for_exit(child_);
            exited_ = true;
            return code;
        }).get();

        // all of the child's redirected output has been written once its
        // forwardings have ended (at the end of their pipes)
        forwarded_.get();

        return exit_code;
    }
}    // namespace hpx::components::process::server
