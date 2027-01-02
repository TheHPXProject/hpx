# Copyright (c) 2026 Fabian C.
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

add_hpx_module(
  full second
  HEADERS hpx/second/call.hpp
  SOURCES call.cpp registration.cpp
  MODULE_DEPENDENCIES hpx_first
  GLOBAL_HEADER_GEN OFF
)
