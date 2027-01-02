//  Copyright (c) 2027 Agustin Berge
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/runtime.hpp>

#include <atomic>
#include <chrono>

// Components are destroyed asynchronously, possibly on another thread. Wait
// until the given destructors have run, but give up after a while, the checks
// of the caller report what is missing.
template <typename... Flags>
void wait_for_destructors(Flags const&... flags)
{
    for (int i = 0; i != 10000 && !(flags.load() && ...); ++i)
    {
        hpx::agas::garbage_collect();
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
