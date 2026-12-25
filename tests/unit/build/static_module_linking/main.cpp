// Copyright (c) 2026 Fabian C.
//
// SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/second/call.hpp>

#include <cstdio>

int main()
{
    int const core = call();
    int const full = full_count();
    std::printf("core registration_count = %d, full registration_count = %d\n",
        core, full);
    return core == 1 && full == 1 ? 0 : 1;
}
