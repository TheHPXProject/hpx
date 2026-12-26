# Copyright (c) 2026 Adhithya Ragavan
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# A component library defines its own HPX_COMPONENT_NAME, which a component that
# registers itself has to ignore.
add_hpx_component(
  component_registers_itself_library INTERNAL_FLAGS
  SOURCES shared_counter.cpp
  HEADERS shared_counter.hpp
  INSTALL_COMPONENT tests
  FOLDER "Tests/Unit/Modules/Full/Components"
  EXCLUDE_FROM_ALL
)
