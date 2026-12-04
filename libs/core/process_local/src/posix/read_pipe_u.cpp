//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_WINDOWS)
#include <hpx/modules/errors.hpp>
#include <hpx/process_local/read_pipe.hpp>

#include <cerrno>
#include <chrono>
#include <cstddef>
#include <optional>

#include <poll.h>
#include <sys/types.h>
#include <unistd.h>

namespace hpx::process {

    std::optional<std::size_t> read_pipe(pipe_handle source, char* buffer,
        std::size_t size, std::chrono::milliseconds wait)
    {
        pollfd p{source, POLLIN, 0};
        int const ready = ::poll(&p, 1, static_cast<int>(wait.count()));
        if (ready == 0 || (ready == -1 && errno == EINTR))
            return std::nullopt;
        if (ready == -1)
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "process::read_pipe", "poll(2) failed");
        }

        ssize_t n;
        do
        {
            // bounded by the buffer's size
            n = ::read(source, buffer, size);    // flawfinder: ignore
        } while (n == -1 && errno == EINTR);
        if (n < 0)
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "process::read_pipe", "read(2) failed");
        }
        return static_cast<std::size_t>(n);    // 0 at the end
    }
}    // namespace hpx::process

#endif
