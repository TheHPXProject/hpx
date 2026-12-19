# Copyright (c) 2020-2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

if(UNIX)
  add_hpx_executable(
    abort_signal_test INTERNAL_FLAGS
    SOURCES abort_signal.cpp
    EXCLUDE_FROM_ALL
    HPX_PREFIX ${HPX_BUILD_PREFIX}
    FOLDER "Tests/Regressions/Modules/Core/RuntimeLocal"
  )

  add_hpx_regression_test(
    "modules.runtime_local" abort_signal THREADS_PER_LOCALITY 2
  )

  # the handlers of fatal signals must end the process, even if the signal
  # arrives while its thread holds a lock (of the allocator). Without them
  # (HPX_WITH_DISABLED_SIGNAL_EXCEPTION_HANDLERS) the process ends with the
  # signal itself, there is nothing to test.
  if(NOT HPX_WITH_DISABLED_SIGNAL_EXCEPTION_HANDLERS)
    add_hpx_executable(
      fatal_signal_handler_test INTERNAL_FLAGS
      SOURCES fatal_signal_handler.cpp
      EXCLUDE_FROM_ALL
      HPX_PREFIX ${HPX_BUILD_PREFIX}
      FOLDER "Tests/Regressions/Modules/Core/RuntimeLocal"
    )

    add_hpx_regression_test(
      "modules.runtime_local" fatal_signal_handler
      THREADS_PER_LOCALITY 2
      TIMEOUT 120
    )
  endif()
endif()

add_hpx_executable(
  throwing_startup_function_test INTERNAL_FLAGS
  SOURCES throwing_startup_function.cpp
  EXCLUDE_FROM_ALL
  HPX_PREFIX ${HPX_BUILD_PREFIX}
  FOLDER "Tests/Regressions/Modules/Core/RuntimeLocal"
)

add_hpx_regression_test(
  "modules.runtime_local" throwing_startup_function
  THREADS_PER_LOCALITY 2
  TIMEOUT 60
)
