//  Copyright (c) 2023-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/functional.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

namespace hpx::threads::detail {

    HPX_CXX_CORE_EXPORT struct scheduling_callbacks
    {
        using outer_callback_type = hpx::move_only_function<bool()>;
        using callback_type = hpx::move_only_function<void()>;
        using background_callback_type = hpx::move_only_function<bool()>;

        explicit scheduling_callbacks(outer_callback_type&& outer,
            callback_type&& inner = callback_type(),
            background_callback_type&& background = background_callback_type(),
            std::size_t max_background_threads =
                (std::numeric_limits<std::size_t>::max)(),
            std::int64_t max_idle_loop_count = HPX_IDLE_LOOP_COUNT_MAX,
            std::int64_t max_busy_loop_count = HPX_BUSY_LOOP_COUNT_MAX,
            double fast_idle_cap_time = 0.0, double max_busy_poll_time = 0.0)
          : outer_(HPX_MOVE(outer))
          , inner_(HPX_MOVE(inner))
          , background_(HPX_MOVE(background))
          , max_background_threads_(max_background_threads)
          , max_idle_loop_count_(max_idle_loop_count)
          , max_busy_loop_count_(max_busy_loop_count)
          , fast_idle_cap_time_(fast_idle_cap_time)
          , max_busy_poll_time_(max_busy_poll_time)
        {
        }

        outer_callback_type outer_;
        callback_type inner_;
        background_callback_type background_;
        std::size_t const max_background_threads_;
        std::int64_t const max_idle_loop_count_;
        std::int64_t const max_busy_loop_count_;
        // hpx.fast_idle_cap_time: the cap of the fast idle rounds before a
        // backoff step, in microseconds; 0 for none
        double const fast_idle_cap_time_;
        // hpx.max_busy_poll_time: a busy worker also does background work
        // once this many microseconds passed since it last did so because of
        // this setting; 0 for never
        double const max_busy_poll_time_;
        // where the budget of the fast idle rounds counts the runs it
        // measured, their rounds and their total time in nanoseconds (the
        // worker's counter data; none if null)
        std::int64_t* fast_idle_runs_ = nullptr;
        std::int64_t* fast_idle_rounds_ = nullptr;
        std::int64_t* fast_idle_run_time_ = nullptr;
    };
}    // namespace hpx::threads::detail
