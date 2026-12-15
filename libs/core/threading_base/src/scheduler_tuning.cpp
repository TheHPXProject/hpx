//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/threading_base/scheduler_tuning.hpp>
#include <hpx/threading_base/tuners/adaptive_spin_tuner.hpp>
#include <hpx/threading_base/tuners/recording_tuner.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <locale>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace hpx::threads::policies {

    scheduler_tuning_parameters::scheduler_tuning_parameters(
        std::size_t const num_workers)
      : values_(num_workers)
    {
        infos_.reserve(max_parameters);
    }

    std::size_t scheduler_tuning_parameters::add_setting(
        tuning_parameter_info const& info)
    {
        if (infos_.size() == max_parameters)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "scheduler_tuning_parameters::add",
                "too many tunable settings (at most {}), can't add {}",
                max_parameters, info.name);
        }
        if (find(info.name) != npos)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "scheduler_tuning_parameters::add",
                "the tunable setting {} was already added", info.name);
        }

        std::size_t const id = infos_.size();
        infos_.push_back(info);
        return id;
    }

    std::size_t scheduler_tuning_parameters::find(
        std::string_view const name) const noexcept
    {
        auto const it = std::find_if(infos_.begin(), infos_.end(),
            [&](tuning_parameter_info const& info) {
                return name == info.name;
            });
        return it != infos_.end() ?
            static_cast<std::size_t>(it - infos_.begin()) :
            npos;
    }

    scheduler_tuner::~scheduler_tuner() = default;

    void static_tuner::attach(scheduler_tuning_parameters&) {}

    namespace {

        std::chrono::milliseconds read_period(std::string const& value)
        {
            long long ms = 0;
            auto const [ptr, ec] =
                std::from_chars(value.data(), value.data() + value.size(), ms);
            if (ec != std::errc() || ptr != value.data() + value.size() ||
                ms <= 0)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "recording_tuner",
                    "invalid hpx.scheduler_tuner.period: {} (expected a "
                    "number of milliseconds greater than 0)",
                    value);
            }
            return std::chrono::milliseconds(ms);
        }

        // whether the rows have the counts since the start (columns=totals)
        // instead of those since the last row (deltas, the default)
        bool read_totals(scheduler_tuner_context const& context)
        {
            return context.get_entry("columns", "deltas") == "totals";
        }

        // The "recording" tuner: a file_recording_tuner,
        // configured with hpx.scheduler_tuner.<key>:
        //   period   ms between rows (100)
        //   file     the CSV file (scheduler-tuning-<pool>.csv, or
        //            scheduler-tuning.csv if the pool isn't known)
        //   columns  deltas: the counts since the last row (default), or
        //            totals: the counts since the start
        std::unique_ptr<scheduler_tuner> make_recording_tuner(
            scheduler_tuner_context const& context)
        {
            // the runtime configuration has the entry, empty by default
            std::string file = context.get_entry("file", "");
            if (file.empty())
            {
                file = context.pool_name.empty() ?
                    std::string("scheduler-tuning.csv") :
                    "scheduler-tuning-" + context.pool_name + ".csv";
            }
            return std::make_unique<file_recording_tuner>(file,
                read_period(context.get_entry("period", "100")),
                read_totals(context), context.pool_name);
        }

    }    // namespace

    std::optional<tuner_recording_options> get_tuner_recording_options(
        scheduler_tuner_context const& context)
    {
        // hpx.scheduler_tuner.record=<prefix>: <prefix>-<pool>.csv, or
        // <prefix>.csv if the pool isn't known
        std::string const prefix = context.get_entry("record", "");
        if (prefix.empty())
            return std::nullopt;

        return tuner_recording_options{context.pool_name.empty() ?
                prefix + ".csv" :
                prefix + "-" + context.pool_name + ".csv",
            read_period(context.get_entry("period", "100")),
            read_totals(context)};
    }

    namespace {
        // a number of at least 0, or default_value for an empty entry
        float read_non_negative(std::string const& value, char const* entry,
            float const default_value)
        {
            if (value.empty())
                return default_value;

            float number = -1.0f;
            bool parsed = false;
#if defined(__cpp_lib_to_chars)
            auto const [ptr, ec] = std::from_chars(
                value.data(), value.data() + value.size(), number);
            parsed = ec == std::errc() && ptr == value.data() + value.size();
#else
            // libc++ before version 20 has no std::from_chars for float (and
            // doesn't define __cpp_lib_to_chars). Read a double in the
            // classic locale (independent of the global one), and reject a
            // number a float can't hold, as std::from_chars does. Unlike
            // std::from_chars, a stream accepts a sign: allow only a digit or
            // a decimal point first.
            if (std::isdigit(static_cast<unsigned char>(value[0])) ||
                value[0] == '.')
            {
                std::istringstream stream(value);
                stream.imbue(std::locale::classic());
                double read = -1.0;
                stream >> std::noskipws >> read;
                if (!stream.fail() &&
                    stream.peek() == std::char_traits<char>::eof() &&
                    read <= static_cast<double>(
                                (std::numeric_limits<float>::max)()))
                {
                    number = static_cast<float>(read);
                    parsed = read == 0.0 || number != 0.0f;
                }
            }
#endif
            if (!parsed || !(number >= 0.0f) || !std::isfinite(number))
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "adaptive_spin_tuner",
                    "invalid hpx.scheduler_tuner.{}: {} (expected a number "
                    "of at least 0)",
                    entry, value);
            }
            return number;
        }

        // 0 or 1
        bool read_switch(std::string const& value, char const* entry)
        {
            if (value == "0")
                return false;
            if (value == "1")
                return true;
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "adaptive_spin_tuner",
                "invalid hpx.scheduler_tuner.{}: {} (expected 0 or 1)", entry,
                value);
        }

        // a whole number of milliseconds of at least 0
        std::chrono::milliseconds read_max_age(std::string const& value)
        {
            long long ms = 0;
            auto const [ptr, ec] =
                std::from_chars(value.data(), value.data() + value.size(), ms);
            if (ec != std::errc() || ptr != value.data() + value.size() ||
                ms < 0)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "adaptive_spin_tuner",
                    "invalid hpx.scheduler_tuner.max_age: {} (expected a "
                    "whole number of milliseconds of at least 0)",
                    value);
            }
            return std::chrono::milliseconds(ms);
        }

        // The "adaptive-spin" tuner, configured with
        // hpx.scheduler_tuner.<key>:
        //   period       ms between updates (100)
        //   wake_cost    us it takes to wake up a sleeping worker (empty: the
        //                configured spin time of each worker)
        //   spin_weight  a us of spinning against one of waking up (empty:
        //                adaptive_spin_tuner::default_spin_weight)
        //   max_age      ms a worker collects new idle periods at most before
        //                its counts are halved (0: halved at every update)
        //   tune_rounds_scale  1 to choose hpx.idle_backoff_rounds_scale too
        //                (0: leave it as configured)
        std::unique_ptr<scheduler_tuner> make_adaptive_spin_tuner(
            scheduler_tuner_context const& context)
        {
            return make_scheduler_tuner<adaptive_spin_tuner>(context,
                read_period(context.get_entry("period", "100")),
                read_non_negative(
                    context.get_entry("wake_cost", ""), "wake_cost", 0.0f),
                read_non_negative(context.get_entry("spin_weight", ""),
                    "spin_weight", adaptive_spin_tuner::default_spin_weight),
                read_max_age(context.get_entry("max_age", "0")),
                read_switch(context.get_entry("tune_rounds_scale", "0"),
                    "tune_rounds_scale"));
        }

        // The "null" tuner: an update every period that changes nothing
        // and writes nothing (hpx.scheduler_tuner.period, 100 ms by
        // default), the cost of the updates alone.
        class null_tuner : public static_tuner
        {
        public:
            explicit null_tuner(std::chrono::milliseconds const period)
              : period_(period)
            {
            }

            [[nodiscard]] std::chrono::milliseconds update_period()
                const override
            {
                return period_;
            }

        private:
            std::chrono::milliseconds const period_;
        };

        struct tuner_registry
        {
            tuner_registry()
            {
                factories.emplace(
                    "static", [](scheduler_tuner_context const& context) {
                        return make_scheduler_tuner<static_tuner>(context);
                    });
                factories.emplace("recording", &make_recording_tuner);
                factories.emplace(
                    "null", [](scheduler_tuner_context const& context) {
                        return make_scheduler_tuner<null_tuner>(context,
                            read_period(context.get_entry("period", "100")));
                    });
                factories.emplace("adaptive-spin", &make_adaptive_spin_tuner);
            }

            std::mutex mtx;
            std::map<std::string, scheduler_tuner_factory, std::less<>>
                factories;
        };

        tuner_registry& get_tuner_registry()
        {
            static tuner_registry registry;
            return registry;
        }
    }    // namespace

    void register_scheduler_tuner(
        std::string const& name, scheduler_tuner_factory factory)
    {
        auto& registry = get_tuner_registry();
        std::lock_guard<std::mutex> l(registry.mtx);
        registry.factories.insert_or_assign(name, HPX_MOVE(factory));
    }

    std::unique_ptr<scheduler_tuner> create_scheduler_tuner(
        std::string const& name, scheduler_tuner_context const& context)
    {
        auto& registry = get_tuner_registry();
        scheduler_tuner_factory factory;
        {
            std::lock_guard<std::mutex> l(registry.mtx);
            auto const it = registry.factories.find(name);
            if (it == registry.factories.end())
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "create_scheduler_tuner",
                    "unknown scheduler tuner: {} (see "
                    "hpx.scheduler_tuner)",
                    name);
            }
            factory = it->second;
        }

        auto tuner = factory(context);
        if (!tuner->records() && !context.get_entry("record", "").empty())
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "create_scheduler_tuner",
                "the scheduler tuner {} doesn't record although "
                "hpx.scheduler_tuner.record is set (its factory has to create "
                "it with make_scheduler_tuner)",
                name);
        }
        return tuner;
    }
}    // namespace hpx::threads::policies
