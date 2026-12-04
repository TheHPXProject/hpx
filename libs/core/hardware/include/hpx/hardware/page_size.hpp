//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <cstddef>

#if defined(HPX_HAVE_UNISTD_H)
#include <unistd.h>
#endif

namespace hpx::util::hardware {

    // The page size mmap, mprotect and madvise work with, read once. The
    // EXEC_PAGESIZE of linux/param.h is a fixed value per architecture: 65536
    // on arm64 also with 4 KiB pages, 4096 on ppc64le also with 64 KiB pages.
    [[nodiscard]] inline std::size_t page_size() noexcept
    {
        static std::size_t const size = [] {
#if defined(HPX_HAVE_UNISTD_H) && defined(_SC_PAGESIZE)
            long const result = ::sysconf(_SC_PAGESIZE);
            if (result > 0)
                return static_cast<std::size_t>(result);
#endif
            return static_cast<std::size_t>(4096);
        }();
        return size;
    }
}    // namespace hpx::util::hardware
