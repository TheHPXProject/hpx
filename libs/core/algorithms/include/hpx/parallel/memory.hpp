//  Copyright (c) 2007-2017 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

/// See N4071: 1.3/3
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#endif

#include <hpx/parallel/algorithms/destroy.hpp>
#include <hpx/parallel/algorithms/uninitialized_copy.hpp>
#include <hpx/parallel/algorithms/uninitialized_default_construct.hpp>
#include <hpx/parallel/algorithms/uninitialized_fill.hpp>
#include <hpx/parallel/algorithms/uninitialized_move.hpp>
#include <hpx/parallel/algorithms/uninitialized_value_construct.hpp>
