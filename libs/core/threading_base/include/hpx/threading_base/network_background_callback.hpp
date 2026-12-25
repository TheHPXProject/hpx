//  Copyright (c) 2019 Mikael Simberg
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/threading_base/detail/single_writer_counter.hpp>

#include <cstddef>

namespace hpx::threads::detail {

#if defined(HPX_HAVE_BACKGROUND_THREAD_COUNTERS) &&                            \
    defined(HPX_HAVE_THREAD_IDLE_RATES)
    // the two counters receive the time spent sending and receiving parcels
    HPX_CXX_CORE_EXPORT using network_background_callback_type =
        hpx::function<bool(
            std::size_t, single_writer_counter&, single_writer_counter&)>;
#else
    HPX_CXX_CORE_EXPORT using network_background_callback_type =
        hpx::function<bool(std::size_t)>;
#endif
}    // namespace hpx::threads::detail
