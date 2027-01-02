// Copyright (c) 2026 Fabian C.
//
// SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

extern int full_registration_count;

namespace {
    struct registration
    {
        registration()
        {
            ++full_registration_count;
        }
    } instance;
}    // namespace
