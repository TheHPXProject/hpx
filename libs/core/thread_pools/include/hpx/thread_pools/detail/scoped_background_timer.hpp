//  Copyright (c) 2019-2022 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/hardware.hpp>
#include <hpx/modules/threading_base.hpp>

#include <cstdint>

///////////////////////////////////////////////////////////////////////////////
#if defined(HPX_HAVE_BACKGROUND_THREAD_COUNTERS) &&                            \
    defined(HPX_HAVE_THREAD_IDLE_RATES)

namespace hpx::threads::detail {

    ////////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT struct background_work_duration_counter
    {
        explicit background_work_duration_counter(
            single_writer_counter& background_exec_time) noexcept
          : background_exec_time_(background_exec_time)
        {
        }

        void collect_background_exec_time(std::int64_t timestamp) noexcept
        {
            if (background_exec_time_.load() != -1)
            {
                background_exec_time_.add(
                    util::hardware::timestamp() - timestamp);
            }
        }

        single_writer_counter& background_exec_time_;
    };

    HPX_CXX_CORE_EXPORT struct background_exec_time_wrapper
    {
        explicit background_exec_time_wrapper(
            background_work_duration_counter& background_work_duration) noexcept
          : timestamp_(
                background_work_duration.background_exec_time_.load() != -1 ?
                    util::hardware::timestamp() :
                    -1)
          , background_work_duration_(background_work_duration)
        {
        }

        ~background_exec_time_wrapper()
        {
            background_work_duration_.collect_background_exec_time(timestamp_);
        }

        std::int64_t timestamp_;
        background_work_duration_counter& background_work_duration_;
    };
}    // namespace hpx::threads::detail

#endif
