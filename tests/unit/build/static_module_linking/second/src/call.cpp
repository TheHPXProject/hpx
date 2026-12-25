// Copyright (c) 2026 Fabian C.
//
// SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/first/anchor.hpp>
#include <hpx/second/call.hpp>

int full_registration_count = 0;

int call()
{
    return anchor();
}

int full_count()
{
    return full_registration_count;
}
