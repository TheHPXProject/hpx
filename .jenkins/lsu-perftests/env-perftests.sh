# Copyright (c) 2020 ETH Zurich
# Copyright (c) 2022-2026 Hartmut Kaiser
# Copyright (c) 2024 Alireza Kheirkhahan

#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
set -eu

module purge
module load cmake
module load llvm/18
module load boost/1.85.0-release
module load hwloc
module load openmpi

export CXX_STD="20"

configure_extra_options+=" -DHPX_WITH_CXX_STANDARD=${CXX_STD}"
configure_extra_options+=" -DHPX_WITH_MALLOC=system"
configure_extra_options+=" -DHPX_WITH_FETCH_ASIO=ON"
configure_extra_options+=" -DHPX_WITH_TESTS_RUN_BENCHMARKS=ON"
# jumps off 32-byte boundaries: the runs don't depend on where the code of
# the loops lands relative to them (the JCC erratum of the node's processor)
configure_extra_options+=" -DHPX_WITH_JCC_ERRATUM_MITIGATION=ON"
