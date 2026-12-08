//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <cstddef>

namespace hpx::util::hardware {

    /// The page size of the running system, read once.
    ///
    /// This is the page size mmap, mprotect and madvise work with. The
    /// EXEC_PAGESIZE of linux/param.h is not used for it: that is a fixed
    /// value per architecture, 65536 on arm64 also with 4 KiB pages and 4096
    /// on ppc64le also with 64 KiB pages.
    [[nodiscard]] HPX_CORE_EXPORT std::size_t page_size() noexcept;
}    // namespace hpx::util::hardware
