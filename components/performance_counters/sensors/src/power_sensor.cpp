//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/performance_counters.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/topology.hpp>

#include <hpx/components/performance_counters/sensors/power_sensor.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

using power_sensor_type = hpx::components::component<
    hpx::performance_counters::sensors::server::power_sensor>;

HPX_REGISTER_DERIVED_COMPONENT_FACTORY_DYNAMIC(
    power_sensor_type, power_sensor, "base_performance_counter")

namespace hpx::performance_counters::sensors {

    namespace {

        // A sensor answers in microseconds to a few milliseconds.
        constexpr std::chrono::milliseconds read_timeout{100};
    }    // namespace

    sensor_reader::sensor_reader(std::string path)
      : state_(std::make_shared<state>())
    {
        state_->path = HPX_MOVE(path);
        thread_ = std::thread(&sensor_reader::run, state_);
    }

    sensor_reader::~sensor_reader()
    {
        state_->stop.store(true, std::memory_order_relaxed);
        state_->wake.release();    // makes the thread see stop

        // If the thread hangs, joining it would hang as well. It keeps its
        // state and ends by itself if the read ever returns.
        if (reading_.valid() && !reading_.is_ready())
        {
            thread_.detach();
        }
        else
        {
            thread_.join();
        }
    }

    void sensor_reader::run(std::shared_ptr<state> s)
    {
        // The thread that made this one is a worker, bound to its core. Here
        // any core will do, not only one that is busy already.
        error_code ec(throwmode::lightweight);
        threads::topology const& topo = threads::create_topology();
        topo.set_thread_affinity_mask(topo.get_machine_affinity_mask(), ec);

        while (true)
        {
            s->wake.acquire();
            if (s->stop.load(std::memory_order_relaxed))
            {
                return;
            }

            // Once the value is set, read() may store the next promise.
            hpx::promise<value_type> result = HPX_MOVE(s->result);

            value_type value;
            try
            {
                std::int64_t number = 0;
                std::ifstream file(s->path);
                if (file >> number)
                {
                    value = number;
                }
            }
            catch (std::exception const&)
            {
                // no value, like for a file that can't be read
                value.reset();
            }
            result.set_value(value);
        }
    }

    std::optional<std::int64_t> sensor_reader::read()
    {
        hpx::shared_future<value_type> reading;
        {
            std::lock_guard<hpx::spinlock> l(mtx_);
            if (!reading_.valid() || reading_.is_ready())
            {
                state_->result = hpx::promise<value_type>();
                reading_ = state_->result.get_future().share();
                state_->wake.release();
            }
            reading = reading_;
        }

        if (reading.wait_for(read_timeout) != hpx::future_status::ready)
        {
            return std::nullopt;
        }
        return reading.get();
    }
}    // namespace hpx::performance_counters::sensors

namespace hpx::performance_counters::sensors::server {

    power_sensor::power_sensor(
        counter_info const& info, std::string const& path)
      : base_performance_counter<power_sensor>(info)
      , reader_(std::in_place, path)
    {
    }

    counter_value power_sensor::get_counter_value(bool /* reset */)
    {
        std::optional<std::int64_t> const power =
            reader_ ? reader_->read() : std::nullopt;

        // An older value isn't repeated if there is none: it would look like
        // a measurement.
        counter_value value;
        value.value_ = power.value_or(0);
        value.status_ =
            power ? counter_status::new_data : counter_status::invalid_data;
        value.time_ = static_cast<std::int64_t>(hpx::get_system_uptime());
        value.count_ = ++invocation_count_;
        return value;
    }
}    // namespace hpx::performance_counters::sensors::server
