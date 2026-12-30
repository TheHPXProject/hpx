# Copyright (c) 2026 Arpit Khandelwal
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# CMake toolchain file for cross-compiling HPX to iOS and iOS Simulator.
#
# ~~~
# Usage (iOS Simulator, default):
#   cmake -B build_ios -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/iOS.cmake ...
#
# Usage (iOS device):
#   cmake -B build_ios_device -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/iOS.cmake \
#         -DHPX_IOS_SIMULATOR=OFF ...
# ~~~

set(CMAKE_SYSTEM_NAME iOS)

option(HPX_IOS_SIMULATOR
       "Target the iOS Simulator instead of a physical device" ON
)

if(NOT DEFINED CMAKE_OSX_ARCHITECTURES)
  set(CMAKE_OSX_ARCHITECTURES
      "arm64"
      CACHE STRING "Target iOS architecture"
  )
endif()

if(NOT DEFINED CMAKE_SYSTEM_PROCESSOR)
  set(CMAKE_SYSTEM_PROCESSOR "${CMAKE_OSX_ARCHITECTURES}")
endif()

if(CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
  set(BOOST_CONTEXT_ARCHITECTURE
      "arm64"
      CACHE STRING "Boost.Context architecture"
  )
  set(BOOST_CONTEXT_ABI
      "aapcs"
      CACHE STRING "Boost.Context ABI"
  )
endif()

if(NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
  set(CMAKE_OSX_DEPLOYMENT_TARGET
      "16.4"
      CACHE STRING "Minimum iOS deployment target"
  )
endif()

if(NOT DEFINED CMAKE_OSX_SYSROOT)
  if(HPX_IOS_SIMULATOR)
    set(CMAKE_OSX_SYSROOT
        "iphonesimulator"
        CACHE STRING "iOS SDK"
    )
  else()
    set(CMAKE_OSX_SYSROOT
        "iphoneos"
        CACHE STRING "iOS SDK"
    )
  endif()
endif()

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
