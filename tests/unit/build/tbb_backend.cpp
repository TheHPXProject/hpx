// Copyright (c) 2026 Fabian C.
//
// SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Check the definition from HPX's compile flags, not libstdc++'s default.
static_assert(_GLIBCXX_USE_TBB_PAR_BACKEND == 0);
