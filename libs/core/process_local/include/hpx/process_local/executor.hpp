// Copyright (c) 2006, 2007 Julio M. Merino Vidal
// Copyright (c) 2008 Ilya Sokolov, Boris Schaeling
// Copyright (c) 2009 Boris Schaeling
// Copyright (c) 2010 Felipe Tanus, Boris Schaeling
// Copyright (c) 2011, 2012 Jeff Flinn, Boris Schaeling
// Copyright (c) 2016-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_WINDOWS)
#include <hpx/process_local/windows/executor.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using windows::executor;
}    // namespace hpx::process

#else
#include <hpx/process_local/posix/executor.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using posix::executor;
}    // namespace hpx::process

#endif
