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
#include <hpx/modules/errors.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#endif

namespace hpx::process::windows {

#if defined(_UNICODE) || defined(UNICODE)
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::wstring search_path(
        const std::wstring& filename, std::wstring path = L"");
#endif

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::string search_path(
        const std::string& filename, std::string path = "");
}    // namespace hpx::process::windows

#endif
