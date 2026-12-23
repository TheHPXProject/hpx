# Copyright (c) 2019 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

add_hpx_executable(
  papi_thread_label_test INTERNAL_FLAGS
  SOURCES papi_thread_label.cpp
  COMPONENT_DEPENDENCIES papi_counters
  EXCLUDE_FROM_ALL ${HPX_WITH_CXX_MODULES_OPTION}
  HPX_PREFIX ${HPX_BUILD_PREFIX}
  FOLDER "Tests/Unit/Components/Counters/Papi"
)
target_link_libraries(papi_thread_label_test PRIVATE Papi::papi)
add_hpx_unit_test(
  "components.papi_counters" papi_thread_label THREADS_PER_LOCALITY 2
)
