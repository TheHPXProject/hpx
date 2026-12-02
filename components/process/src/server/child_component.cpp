//  Copyright (c) 2016-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/runtime_local.hpp>

#include <hpx/components/process/child.hpp>
#include <hpx/components/process/server/child.hpp>

#include <hpx/modules/process_local.hpp>

#include <exception>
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
        // forwardings have ended (at the end of their pipes): each is waited
        // for, also after another one failed, and the first error is
        // reported then
        std::vector<hpx::future<void>> forwardings = HPX_MOVE(forwarding_);
        forwarding_.clear();

        std::exception_ptr first_error;
        for (auto& forwarding : forwardings)
        {
            try
            {
                forwarding.get();
            }
            catch (...)
            {
                if (!first_error)
                    first_error = std::current_exception();
            }
        }
        if (first_error)
            std::rethrow_exception(first_error);

        return exit_code;
    }
}    // namespace hpx::components::process::server
