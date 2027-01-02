//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/performance_counters.hpp>

#include <hpx/components/performance_counters/sensors/energy_reader.hpp>
#include <hpx/components/performance_counters/sensors/sensor_reader.hpp>

#include <cstdint>
#include <optional>
#include <utility>
#include <variant>

namespace hpx::performance_counters::sensors::server {

    // The counters /sensors{locality#N/total}/power@<device>, which reads a
    // file, and /sensors{locality#N/total}/energy@<part>, which asks the kernel
    // for the count of events. HPX's raw_counter doesn't fit, it has no way to
    // say that there is no value.
    class sensor : public base_performance_counter<sensor>
    {
    public:
        // Components have to be default constructible.
        sensor() = default;

        // The arguments are those of the source of the values.
        template <typename Source, typename... Ts>
        sensor(counter_info const& info, std::in_place_type_t<Source> source,
            Ts const&... ts)
          : base_performance_counter<sensor>(info)
          , source_(source, ts...)
        {
        }

        counter_value get_counter_value(bool reset);

        // Only the energy can be reset, the power isn't counted up.
        void reset_counter_value();

    private:
        std::variant<std::monostate, sensor_reader, energy_reader> source_;
    };
}    // namespace hpx::performance_counters::sensors::server
