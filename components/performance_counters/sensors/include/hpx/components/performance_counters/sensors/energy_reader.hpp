//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/synchronization.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace hpx::performance_counters::sensors {

    // Counts the energy used by one part of all processors of this machine
    // ("pkg" for the whole processors, "ram", ...).
    //
    // The processors count it themselves. Linux makes that available as events
    // of the source "power", which may be used without being root if
    // /proc/sys/kernel/perf_event_paranoid is 0 or less.
    class energy_reader
    {
    public:
        // Starts counting at zero. The files that describe the events are in
        // the directory source. A program shouldn't fail because it runs on a
        // machine that doesn't count this energy, or doesn't allow to read it:
        // the reason is logged, and there are no values then.
        energy_reader(std::string const& source, std::string const& part);

        energy_reader(energy_reader const&) = delete;
        energy_reader(energy_reader&&) = delete;
        energy_reader& operator=(energy_reader const&) = delete;
        energy_reader& operator=(energy_reader&&) = delete;

        ~energy_reader();

        // Returns the energy since the start or the last reset in microjoules,
        // or nothing if one of the events can't be read. If reset is true, the
        // next value starts from this one. This doesn't wait for a device, the
        // kernel reads a register of each processor.
        //
        // The count of a processor starts again at zero after 2^32 joules (50
        // days at 1 kW), which is noticed if this is called at least once in
        // that time.
        std::optional<std::int64_t> current_value(bool reset);

    private:
        // Returns why there are no values, or an empty string.
        std::string open(std::string const& source, std::string const& part);
        void close_all() noexcept;

        // for one processor
        struct event
        {
            int fd = -1;
            std::uint64_t last = 0;       // count at the last value returned
            std::uint64_t current = 0;    // count read for the next one
        };

        hpx::spinlock mtx_;
        std::vector<event> events_;
        double microjoules_ = 0;    // for each count
        double total_ = 0;          // microjoules up to the last value returned
        std::int64_t last_reset_ = 0;    // the energy at that time
    };
}    // namespace hpx::performance_counters::sensors
