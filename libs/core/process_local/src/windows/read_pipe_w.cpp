//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_WINDOWS)
#include <hpx/modules/errors.hpp>
#include <hpx/process_local/read_pipe.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <limits>
#include <optional>
#include <thread>

#include <windows.h>

namespace hpx::process {

    // An anonymous pipe can't be waited on, so it is looked at every 10 ms.
    std::optional<std::size_t> read_pipe(pipe_handle source, char* buffer,
        std::size_t size, std::chrono::milliseconds wait)
    {
        // as on POSIX systems, where poll(2) takes an int: no wait for a
        // negative time, at most INT_MAX ms (and the deadline can't
        // overflow either way)
        std::chrono::milliseconds const longest(
            (std::numeric_limits<int>::max)());
        wait = std::clamp(wait, std::chrono::milliseconds(0), longest);
        auto const deadline = std::chrono::steady_clock::now() + wait;
        DWORD available = 0;
        while (true)
        {
            if (!::PeekNamedPipe(
                    source, nullptr, 0, nullptr, &available, nullptr))
            {
                if (::GetLastError() == ERROR_BROKEN_PIPE)
                    return 0;    // the writers are gone
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "process::read_pipe", "PeekNamedPipe() failed");
            }
            if (available != 0)
                break;

            auto const now = std::chrono::steady_clock::now();
            if (now >= deadline)
                return std::nullopt;
            std::this_thread::sleep_for((std::min) (deadline - now,
                std::chrono::steady_clock::duration(
                    std::chrono::milliseconds(10))));
        }

        DWORD n = 0;
        // what is there, which doesn't wait for more
        DWORD const wanted = static_cast<DWORD>(
            (std::min) (static_cast<std::size_t>(available), size));
        if (!::ReadFile(source, buffer, wanted, &n, nullptr))
        {
            if (::GetLastError() == ERROR_BROKEN_PIPE)
                return 0;
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "process::read_pipe", "ReadFile() failed");
        }
        return static_cast<std::size_t>(n);
    }
}    // namespace hpx::process

#endif
