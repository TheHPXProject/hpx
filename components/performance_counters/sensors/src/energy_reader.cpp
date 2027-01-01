//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/logging.hpp>

#include <hpx/components/performance_counters/sensors/energy_reader.hpp>

#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <locale>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace hpx::performance_counters::sensors {

    namespace {

        // returns the first line of a file, an empty one if there is none
        std::string read_line(std::string const& path)
        {
            std::string line;
            std::ifstream file(path);
            std::getline(file, line);
            return line;
        }

        template <typename T>
        std::optional<T> to_number(std::string_view text, int const base = 10)
        {
            T value{};
            char const* const end = text.data() + text.size();
            auto const [last, error] =
                // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage)
                std::from_chars(text.data(), end, value, base);
            if (text.empty() || error != std::errc() || last != end)
                return std::nullopt;
            return value;
        }

        // the number of an event, written as "event=0x02"
        std::optional<std::uint64_t> parse_event(std::string_view text)
        {
            constexpr std::string_view prefix = "event=0x";
            if (text.substr(0, prefix.size()) != prefix)
                return std::nullopt;
            return to_number<std::uint64_t>(text.substr(prefix.size()), 16);
        }

        // Joules for each count, such as "2.3283064365386962890625e-10". Read
        // as a stream because not all standard libraries have from_chars for
        // floating point numbers, and strtod depends on the locale.
        std::optional<double> parse_scale(std::string const& text)
        {
            std::istringstream stream(text);
            stream.imbue(std::locale::classic());

            double value = 0;
            if (!(stream >> value) || !(stream >> std::ws).eof() ||
                !std::isfinite(value) || value <= 0)
            {
                return std::nullopt;
            }
            return value;
        }

        // The cores to ask, one for each processor, such as "0,20" or "0-1".
        // Empty if the text isn't such a list.
        std::vector<int> parse_cores(std::string_view text)
        {
            constexpr int max_core = 1 << 20;

            std::vector<int> cores;
            while (true)
            {
                std::size_t const comma = text.find(',');
                std::string_view const range = text.substr(0, comma);
                std::size_t const dash = range.find('-');

                auto const first = to_number<int>(range.substr(0, dash));
                auto const last = dash == std::string_view::npos ?
                    first :
                    to_number<int>(range.substr(dash + 1));
                if (!first || !last || *first < 0 || *last < *first ||
                    *last > max_core)
                {
                    return {};
                }

                for (int core = *first; core <= *last; ++core)
                    cores.push_back(core);

                if (comma == std::string_view::npos)
                    return cores;
                text.remove_prefix(comma + 1);
            }
        }
    }    // namespace

    energy_reader::energy_reader(
        std::string const& source, std::string const& part)
    {
        std::string const reason = open(source, part);
        if (!reason.empty())
        {
            LPCS_(warning).format(
                "/sensors/energy@{} has no valid values: {}", part, reason);
        }
    }

    std::string energy_reader::open(
        std::string const& source, std::string const& part)
    {
        namespace fs = std::filesystem;

        std::string const description = source + "/events/energy-" + part;

        for (std::string const& path : {source, description})
        {
            std::error_code ec;
            if (fs::exists(path, ec))
                continue;
            if (ec)
            {
                return hpx::util::format(
                    "not readable: {}: {}", path, ec.message());
            }
            return hpx::util::format(
                "missing, this machine doesn't count it (no {})", path);
        }

        auto const type = to_number<std::uint32_t>(read_line(source + "/type"));
        auto const config = parse_event(read_line(description));
        auto const scale = parse_scale(read_line(description + ".scale"));
        std::vector<int> const cores =
            parse_cores(read_line(source + "/cpumask"));

        if (!type || !config || !scale || cores.empty() ||
            read_line(description + ".unit") != "Joules")
        {
            return hpx::util::format(
                "not readable, unexpected description of the events ({})",
                description);
        }
        microjoules_ = *scale * 1e6;

        perf_event_attr attr;
        std::memset(&attr, 0, sizeof(attr));
        attr.size = sizeof(attr);
        attr.type = *type;
        attr.config = *config;

        events_.reserve(cores.size());
        for (int const core : cores)
        {
            // for all processes, as the energy can't be told apart
            long const fd = ::syscall(
                SYS_perf_event_open, &attr, -1, core, -1, PERF_FLAG_FD_CLOEXEC);
            if (fd < 0)
            {
                int const error = errno;
                close_all();
                bool const forbidden = error == EACCES || error == EPERM;
                return hpx::util::format("not readable on core {}: {}{}", core,
                    std::generic_category().message(error),
                    forbidden ?
                        " (it needs a value of 0 or less in "
                        "/proc/sys/kernel/perf_event_paranoid, or root)" :
                        "");
            }
            events_.push_back(event{static_cast<int>(fd)});
        }
        return {};
    }

    energy_reader::~energy_reader()
    {
        close_all();
    }

    void energy_reader::close_all() noexcept
    {
        for (event const& e : events_)
            ::close(e.fd);
        events_.clear();
    }

    std::optional<std::int64_t> energy_reader::current_value(bool const reset)
    {
        std::lock_guard<hpx::spinlock> l(mtx_);
        if (events_.empty())
            return std::nullopt;

        for (event& e : events_)
        {
            ssize_t bytes = 0;
            do
            {
                // flawfinder: ignore
                bytes = ::read(e.fd, &e.current, sizeof(e.current));
            } while (bytes < 0 && errno == EINTR);

            // The sum of only some of the processors would be wrong. Nothing is
            // lost, the next value starts from the last one returned.
            if (bytes != static_cast<ssize_t>(sizeof(e.current)))
                return std::nullopt;
        }

        for (event& e : events_)
        {
            // the difference is right also if the count has started again
            total_ += static_cast<double>(e.current - e.last) * microjoules_;
            e.last = e.current;
        }

        auto const energy = static_cast<std::int64_t>(total_);
        std::int64_t const since_reset = energy - last_reset_;
        if (reset)
            last_reset_ = energy;
        return since_reset;
    }
}    // namespace hpx::performance_counters::sensors
