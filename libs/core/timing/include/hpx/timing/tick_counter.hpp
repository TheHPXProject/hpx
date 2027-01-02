//  Copyright (c) 2005-2023 Hartmut Kaiser
//  Copyright (c) 2014      Bryce Adelstein-Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/hardware.hpp>

#include <cstdint>

namespace hpx::util {

    ///////////////////////////////////////////////////////////////////////////
    //
    //  tick_counter - a timer, adds the elapsed ticks to an integer or, if
    //  other threads use it at the same time, to an atomic
    //
    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Counter = std::uint64_t>
    class tick_counter
    {
    public:
        explicit tick_counter(Counter& output)
          : start_time_(take_time_stamp())
          , output_(output)
        {
        }

        tick_counter(tick_counter const&) = delete;
        tick_counter(tick_counter&) = delete;
        tick_counter& operator=(tick_counter const&) = delete;
        tick_counter& operator=(tick_counter&&) = delete;

        ~tick_counter()
        {
            output_ += take_time_stamp() - start_time_;
        }

    protected:
        [[nodiscard]] static std::uint64_t take_time_stamp()
        {
            return hpx::util::hardware::timestamp();
        }

    private:
        std::uint64_t const start_time_;
        Counter& output_;
    };
}    // namespace hpx::util
