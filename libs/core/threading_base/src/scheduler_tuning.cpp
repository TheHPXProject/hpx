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
#include <hpx/threading_base/tuners/polling_rule_tuner.hpp>
#include <hpx/threading_base/tuners/record_tuner.hpp>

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
#include <numeric>
#include <optional>
#include <span>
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

    scheduler_tuner_part::~scheduler_tuner_part() = default;

    scheduler_tuner::scheduler_tuner(
        std::vector<std::unique_ptr<scheduler_tuner_part>> parts)
      : parts_(HPX_MOVE(parts))
    {
        // every setting is written by one part at most
        std::map<std::string_view, std::string_view> writer;
        for (auto const& part : parts_)
        {
            HPX_ASSERT(part);
            for (std::string_view const setting : part->settings())
            {
                if (auto const [it, added] =
                        writer.emplace(setting, part->name());
                    !added)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "scheduler_tuner",
                        "the scheduler tuner parts {} and {} both write {}",
                        it->second, part->name(), setting);
                }
            }
        }
    }

    scheduler_tuner::~scheduler_tuner() = default;

    void scheduler_tuner::attach(scheduler_tuning_parameters& parameters)
    {
        std::for_each(parts_.begin(), parts_.end(),
            [&](auto const& part) { part->attach(parameters); });

        // the shortest period of the parts (known only once they attached:
        // a part without a setting to tune has none), and per part the
        // nearest whole number of updates to its own
        period_ = std::accumulate(parts_.begin(), parts_.end(),
            std::chrono::milliseconds(0),
            [](std::chrono::milliseconds const shortest, auto const& part) {
                auto const period = part->period();
                return period.count() > 0 &&
                        (shortest.count() == 0 || period < shortest) ?
                    period :
                    shortest;
            });

        due_.clear();
        for (auto const& part : parts_)
        {
            if (auto const period = part->period(); period.count() > 0)
            {
                // a count of updates (milliseconds / milliseconds), rounded
                // from the quotient and the remainder, which can't overflow
                // as period + period_ / 2 would for the longest periods
                std::int64_t const every = period / period_ +
                    (period % period_ >= period_ - period_ / 2 ? 1 : 0);
                due_.push_back({part.get(),
                    static_cast<std::uint64_t>(
                        (std::max) (every, std::int64_t(1))),
                    0});
            }
        }
    }

    void scheduler_tuner::update(scheduler_tuning_counters const& counters,
        scheduler_tuning_parameters& parameters)
    {
        for (due& d : due_)
        {
            if (++d.count >= d.every)
            {
                d.count = 0;
                d.part->update(counters, parameters);
            }
        }
        std::for_each(parts_.begin(), parts_.end(), [&](auto const& part) {
            part->after_update(counters, parameters);
        });
    }

    void scheduler_tuner::finish(scheduler_tuning_counters const& counters,
        scheduler_tuning_parameters const& parameters)
    {
        std::for_each(parts_.begin(), parts_.end(),
            [&](auto const& part) { part->finish(counters, parameters); });
    }

    namespace {

        std::chrono::milliseconds read_period(
            std::string const& value, char const* entry = "period")
        {
            long long ms = 0;
            auto const [ptr, ec] =
                std::from_chars(value.data(), value.data() + value.size(), ms);
            if (ec != std::errc() || ptr != value.data() + value.size() ||
                ms <= 0)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "create_scheduler_tuner",
                    "invalid hpx.scheduler_tuner.{}: {} (expected a "
                    "number of milliseconds greater than 0)",
                    entry, value);
            }
            return std::chrono::milliseconds(ms);
        }

        // whether the rows have the counts since the start (columns=totals)
        // instead of those since the last row (deltas, the default)
        bool read_totals(scheduler_tuner_context const& context)
        {
            return context.get_entry("columns", "deltas") == "totals";
        }

        // The "record" part: a record_tuner writing to a file of its own,
        // configured with hpx.scheduler_tuner.<key>:
        //   record   the prefix of the CSV file, <record>-<pool>.csv, or
        //            <record>.csv if the pool isn't known (empty:
        //            scheduler-tuning)
        //   period   ms between rows if no other part has a period (100)
        //   columns  deltas: the counts since the last row (default), or
        //            totals: the counts since the start
        std::unique_ptr<scheduler_tuner_part> make_record_part(
            scheduler_tuner_context const& context)
        {
            std::string prefix = context.get_entry("record", "");
            if (prefix.empty())
            {
                prefix = "scheduler-tuning";
            }
            return std::make_unique<record_tuner>(context.pool_name.empty() ?
                    prefix + ".csv" :
                    prefix + "-" + context.pool_name + ".csv",
                read_period(context.get_entry("period", "100")),
                read_totals(context), context.pool_name);
        }

    }    // namespace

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
                    "create_scheduler_tuner",
                    "invalid hpx.scheduler_tuner.{}: {} (expected a number "
                    "of at least 0)",
                    entry, value);
            }
            return number;
        }

        // a whole number of at least min_value
        std::uint32_t read_count(std::string const& value, char const* entry,
            std::uint32_t const min_value)
        {
            std::uint32_t number = 0;
            auto const [ptr, ec] = std::from_chars(
                value.data(), value.data() + value.size(), number);
            if (ec != std::errc() || ptr != value.data() + value.size() ||
                number < min_value)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "create_scheduler_tuner",
                    "invalid hpx.scheduler_tuner.{}: {} (expected a whole "
                    "number of at least {})",
                    entry, value, min_value);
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
                    "invalid hpx.scheduler_tuner.adaptive-spin.max_age: {} "
                    "(expected a whole number of milliseconds of at least 0)",
                    value);
            }
            return std::chrono::milliseconds(ms);
        }

        // The "adaptive-spin" part, configured with hpx.scheduler_tuner.period
        // and hpx.scheduler_tuner.adaptive-spin.<key>:
        //   period       ms between updates (100, hpx.scheduler_tuner.period)
        //   wake_cost    us it takes to wake up a sleeping worker (empty: the
        //                configured spin time of each worker)
        //   spin_weight  a us of spinning against one of waking up (empty:
        //                adaptive_spin_tuner::default_spin_weight)
        //   max_age      ms a worker collects new idle periods at most before
        //                its counts are halved (0: halved at every update)
        //   tune_rounds_scale  1 to choose hpx.idle_backoff_rounds_scale too
        //                (0: leave it as configured)
        //   tune_sentinel  1 to choose hpx.scheduler_policy.idle_sentinel
        //                too (0: leave it as configured)
        std::unique_ptr<scheduler_tuner_part> make_adaptive_spin_part(
            scheduler_tuner_context const& context)
        {
            return std::make_unique<adaptive_spin_tuner>(
                read_period(context.get_entry("period", "100")),
                read_non_negative(
                    context.get_entry("adaptive-spin.wake_cost", ""),
                    "adaptive-spin.wake_cost", 0.0f),
                read_non_negative(
                    context.get_entry("adaptive-spin.spin_weight", ""),
                    "adaptive-spin.spin_weight",
                    adaptive_spin_tuner::default_spin_weight),
                read_max_age(context.get_entry("adaptive-spin.max_age", "0")),
                read_switch(
                    context.get_entry("adaptive-spin.tune_rounds_scale", "0"),
                    "adaptive-spin.tune_rounds_scale"),
                read_switch(
                    context.get_entry("adaptive-spin.tune_sentinel", "0"),
                    "adaptive-spin.tune_sentinel"));
        }

        // The "polling-rule" part, configured with
        // hpx.scheduler_tuner.polling-rule.<key>:
        //   period  ms between updates (10)
        //   window  updates per decision (4)
        //   busy    polls per holder below which the holders' tasks keep them
        //           from polling, in a free holder's polls (0.75)
        //   free    polls per holder from which the holders wait for the
        //           network, in a free holder's polls (0.9, more than busy)
        //   target  how often the holders together poll at least, in a free
        //           holder's polls (2)
        //   max     the largest k (0: the workers that do background work)
        //   lower_after  the windows in a row that ask for fewer holders
        //           before it lowers k (4, at least 1)
        std::unique_ptr<scheduler_tuner_part> make_polling_rule_part(
            scheduler_tuner_context const& context)
        {
            auto const margin = [&context](char const* key,
                                    float const default_value) {
                return static_cast<double>(read_non_negative(
                    context.get_entry(key, ""), key, default_value));
            };
            polling_rule_margins const m{margin("polling-rule.busy", 0.75f),
                margin("polling-rule.free", 0.9f),
                margin("polling-rule.target", 2.0f)};
            if (!(m.busy < m.free))
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "create_scheduler_tuner",
                    "hpx.scheduler_tuner.polling-rule.busy ({}) has to be "
                    "less than hpx.scheduler_tuner.polling-rule.free ({})",
                    m.busy, m.free);
            }
            return std::make_unique<polling_rule_tuner>(
                read_period(context.get_entry("polling-rule.period", "10"),
                    "polling-rule.period"),
                read_count(context.get_entry("polling-rule.window", "4"),
                    "polling-rule.window", 1),
                m,
                read_count(context.get_entry("polling-rule.max", "0"),
                    "polling-rule.max", 0),
                read_count(context.get_entry("polling-rule.lower_after", "4"),
                    "polling-rule.lower_after", 1));
        }

        // The "null" part: an update every period that changes nothing
        // and writes nothing (hpx.scheduler_tuner.period, 100 ms by
        // default), the cost of the updates alone.
        class null_part final : public scheduler_tuner_part
        {
        public:
            explicit null_part(std::chrono::milliseconds const period)
              : period_(period)
            {
            }

            [[nodiscard]] std::string_view name() const noexcept override
            {
                return "null";
            }

            [[nodiscard]] std::span<std::string_view const> settings()
                const noexcept override
            {
                return {};
            }

            [[nodiscard]] std::chrono::milliseconds period() const override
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
                factories.emplace("record", &make_record_part);
                factories.emplace(
                    "null", [](scheduler_tuner_context const& context) {
                        return std::make_unique<null_part>(
                            read_period(context.get_entry("period", "100")));
                    });
                factories.emplace("adaptive-spin", &make_adaptive_spin_part);
                factories.emplace("polling-rule", &make_polling_rule_part);
            }

            std::mutex mtx;
            std::map<std::string, scheduler_tuner_part_factory, std::less<>>
                factories;
        };

        tuner_registry& get_tuner_registry()
        {
            static tuner_registry registry;
            return registry;
        }

        scheduler_tuner_part_factory find_part_factory(std::string_view name)
        {
            auto& registry = get_tuner_registry();
            std::lock_guard<std::mutex> l(registry.mtx);
            auto const it = registry.factories.find(name);
            if (it == registry.factories.end())
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "create_scheduler_tuner",
                    "unknown scheduler tuner part: {} (see "
                    "hpx.scheduler_tuner)",
                    name);
            }
            return it->second;
        }
    }    // namespace

    void register_scheduler_tuner_part(
        std::string const& name, scheduler_tuner_part_factory factory)
    {
        auto& registry = get_tuner_registry();
        std::lock_guard<std::mutex> l(registry.mtx);
        registry.factories.insert_or_assign(name, HPX_MOVE(factory));
    }

    std::vector<std::string_view> scheduler_tuner_part_names(
        std::string_view names)
    {
        // the names, separated by commas, without the blanks around them
        auto const blank = [](char const c) {
            return std::isspace(static_cast<unsigned char>(c)) != 0;
        };
        std::vector<std::string_view> parts;
        while (!names.empty())
        {
            std::size_t const comma = names.find(',');
            std::string_view name = names.substr(0, comma);
            names = comma == std::string_view::npos ? std::string_view() :
                                                      names.substr(comma + 1);
            auto const first =
                std::find_if_not(name.begin(), name.end(), blank);
            auto const last =
                std::find_if_not(name.rbegin(), name.rend(), blank).base();
            name = first < last ? std::string_view(first, last) :
                                  std::string_view();
            if (!name.empty() && name != "static")
            {
                parts.push_back(name);
            }
        }
        return parts;
    }

    std::string idle_tuning_tuner(std::string_view const names)
    {
        auto const parts = scheduler_tuner_part_names(names);
        return std::ranges::find(parts, std::string_view("adaptive-spin")) !=
                parts.end() ?
            "adaptive-spin" :
            "static";
    }

    std::unique_ptr<scheduler_tuner> create_scheduler_tuner(
        std::string_view const names, scheduler_tuner_context const& context)
    {
        std::vector<std::string_view> listed;
        std::vector<std::unique_ptr<scheduler_tuner_part>> parts;
        auto add = [&](std::string_view const name) {
            if (std::find(listed.begin(), listed.end(), name) != listed.end())
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "create_scheduler_tuner",
                    "hpx.scheduler_tuner lists {} twice", name);
            }
            listed.push_back(name);
            parts.push_back(find_part_factory(name)(context));
        };

        auto const named = scheduler_tuner_part_names(names);
        std::for_each(named.begin(), named.end(), add);

        // hpx.scheduler_tuner.record asks for the part that records
        if (!context.get_entry("record", "").empty() &&
            std::find(listed.begin(), listed.end(), "record") == listed.end())
        {
            add("record");
        }
        return std::make_unique<scheduler_tuner>(HPX_MOVE(parts));
    }
}    // namespace hpx::threads::policies
