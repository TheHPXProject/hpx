# Copyright (c) 2026 Arpit Khandelwal
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

cmake_minimum_required(VERSION 3.22)
project(HPXiOSDemo LANGUAGES CXX OBJCXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(HPX REQUIRED)

add_executable(HPXiOSDemo MACOSX_BUNDLE main.mm)

target_link_libraries(
  HPXiOSDemo PRIVATE HPX::hpx "-framework UIKit" "-framework Foundation"
                     "-framework CoreGraphics"
)

set_target_properties(
  HPXiOSDemo
  PROPERTIES MACOSX_BUNDLE_INFO_PLIST
             "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
             MACOSX_BUNDLE_BUNDLE_NAME "HPXiOSDemo"
             MACOSX_BUNDLE_GUI_IDENTIFIER "org.stellar-group.hpx.ios-demo"
             MACOSX_BUNDLE_BUNDLE_VERSION "1.0"
             MACOSX_BUNDLE_SHORT_VERSION_STRING "1.0"
             XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO"
)
