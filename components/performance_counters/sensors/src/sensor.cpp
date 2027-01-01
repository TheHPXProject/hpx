//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/performance_counters.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/modules/runtime_local.hpp>

#include <hpx/components/performance_counters/sensors/sensor.hpp>

#include <cstdint>
#include <optional>
#include <variant>

using sensor_type = hpx::components::component<
    hpx::performance_counters::sensors::server::sensor>;

HPX_REGISTER_DERIVED_COMPONENT_FACTORY_DYNAMIC(
    sensor_type, hardware_sensor, "base_performance_counter")

namespace hpx::performance_counters::sensors::server {

    counter_value sensor::get_counter_value(bool const reset)
    {
        std::optional<std::int64_t> current;
        if (auto* const reader = std::get_if<sensor_reader>(&source_))
            current = reader->current_value();
        else if (auto* const energy = std::get_if<energy_reader>(&source_))
            current = energy->current_value(reset);

        // An older value isn't repeated if there is none: it would look like
        // a measurement.
        counter_value value;
        value.value_ = current.value_or(0);
        value.status_ =
            current ? counter_status::new_data : counter_status::invalid_data;
        value.time_ = static_cast<std::int64_t>(hpx::get_system_uptime());
        value.count_ = ++invocation_count_;
        return value;
    }

    void sensor::reset_counter_value()
    {
        if (auto* const energy = std::get_if<energy_reader>(&source_))
            energy->current_value(true);
        else
            base_performance_counter<sensor>::reset_counter_value();
    }
}    // namespace hpx::performance_counters::sensors::server
