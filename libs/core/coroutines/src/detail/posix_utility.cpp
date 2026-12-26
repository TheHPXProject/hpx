//  Copyright (c) 2005-2026 Hartmut Kaiser
//  Copyright (c)      2011 Bryce Adelstein-Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(__linux) || defined(linux) || defined(__linux__) ||                \
    defined(__FreeBSD__) || defined(__APPLE__)

#include <hpx/coroutines/detail/posix_utility.hpp>

#include <cstddef>

namespace hpx::threads::coroutines::detail::posix {

    ///////////////////////////////////////////////////////////////////////////
    // this global variable is used to control whether guard pages will be used
    // or not
    bool use_guard_pages = true;

    // MADV_FREE (or keep-resident) when recycling mmap'd stacks. See
    // hpx.stacks.unbind_on_reset and #6793. The runtime configuration
    // overrides this on Linux and FreeBSD, where its default is 3: idle
    // workers release the stacks. This value stays 1 for the platforms the
    // setting doesn't reach (macOS on Intel with mmap stacks) and for
    // coroutines used without the runtime, which have no idle worker that
    // would release their stacks in mode 3.
    int unbind_on_reset = 1;
    // Bytes at the top of a recycled stack that are never advised; 0 means
    // one page. See hpx.stacks.keep_resident.
    std::size_t keep_resident = 0;
}    // namespace hpx::threads::coroutines::detail::posix

#endif
