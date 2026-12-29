# Copyright (c) 2026 Fabian C.
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

cmake_minimum_required(VERSION 3.18)
project(hpx_archive_consumer LANGUAGES CXX)

include("${HPX_TARGETS_FILE}")
add_executable(regression ../main.cpp)
target_link_libraries(regression PRIVATE HPXInternal::hpx_full)
add_executable(core_regression ../core_main.cpp)
target_link_libraries(core_regression PRIVATE HPXInternal::hpx_core)
enable_testing()
add_test(NAME registration COMMAND regression)
add_test(NAME core_registration COMMAND core_regression)
