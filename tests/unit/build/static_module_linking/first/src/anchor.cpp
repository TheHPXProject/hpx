// Copyright (c) 2026 Fabian C.
//
// SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/first/anchor.hpp>

int registration_count = 0;

int anchor()
{
    return registration_count;
}
