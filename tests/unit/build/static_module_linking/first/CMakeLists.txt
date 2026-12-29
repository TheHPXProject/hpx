# Copyright (c) 2026 Fabian C.
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

add_hpx_module(
  core first
  HEADERS hpx/first/anchor.hpp
  SOURCES anchor.cpp registration.cpp
  GLOBAL_HEADER_GEN OFF
)
