//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/performance_counters.hpp>
#include <hpx/modules/synchronization.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <semaphore>
#include <string>
#include <thread>

namespace hpx::performance_counters::sensors {

    // Reads the number in a file on an operating system thread of its own.
    //
    // The files of sensors are answered by a driver, and some drivers ask the
    // device each time. If the device doesn't answer, the read hangs in the
    // kernel, where nothing can end it. No worker thread of HPX may hang there,
    // nor may a request for the value wait for longer than a moment.
    //
    // What this can't do: if the read can't even be interrupted by a signal,
    // the kernel keeps the process after its end until the read returns.
    class sensor_reader
    {
    public:
        // If there is a limit, a value above it isn't a value, and no reader of
        // this process with a limit starts another read of the same file once
        // one gave none: the device may have failed.
        sensor_reader(std::string path, std::optional<std::int64_t> limit);

        sensor_reader(sensor_reader const&) = delete;
        sensor_reader(sensor_reader&&) = delete;
        sensor_reader& operator=(sensor_reader const&) = delete;
        sensor_reader& operator=(sensor_reader&&) = delete;

        ~sensor_reader();

        // Returns the current value, or nothing if the file can't be read or
        // the device doesn't answer in time. While a read is outstanding, this
        // reader doesn't start another one. Has to be called on an HPX thread.
        std::optional<std::int64_t> current_value();

    private:
        using value_type = std::optional<std::int64_t>;

        // What the reading thread uses. It shares the ownership, as it stays
        // behind if it hangs when the reader is destroyed.
        struct state
        {
            std::string path;
            std::counting_semaphore<> wake{0};
            std::atomic<bool> stop{false};
            hpx::promise<value_type> result;
            std::chrono::steady_clock::time_point started;    // last request
        };

        // What all readers of a file with a limit have in common, for instance
        // those of counters that name the same device in different ways.
        struct guard
        {
            // held during a read, so that the next one is started only after
            // the value of the one before was looked at
            hpx::mutex mtx;
            bool given_up = false;    // don't read any more
        };

        static std::shared_ptr<guard> get_guard(std::string const& path);
        static void run(std::shared_ptr<state> s);

        value_type read_in_time();

        std::shared_ptr<state> state_;
        std::optional<std::int64_t> limit_;
        std::shared_ptr<guard> guard_;    // only if there is a limit
        hpx::spinlock mtx_;
        hpx::shared_future<value_type> reading_;    // the last read started
        std::thread thread_;
    };
}    // namespace hpx::performance_counters::sensors

namespace hpx::performance_counters::sensors::server {

    // The counter /sensors{locality#N/total}/power@<device>. HPX's raw_counter
    // doesn't fit, it has no way to say that there is no value.
    class power_sensor : public base_performance_counter<power_sensor>
    {
    public:
        // Components have to be default constructible.
        power_sensor() = default;

        power_sensor(counter_info const& info, std::string const& path,
            std::optional<std::int64_t> limit);

        counter_value get_counter_value(bool reset);

    private:
        std::optional<sensor_reader> reader_;
    };
}    // namespace hpx::performance_counters::sensors::server
