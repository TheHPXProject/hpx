//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file scheduler_tuning.hpp
/// \brief The settings a scheduler reads where it makes its decisions, and
///        the tuners that may change them: a scheduler_tuner made of parts
///        (scheduler_tuner_part) that can be combined in any order.

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/threading_base/scheduler_tuning_counters.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <concepts>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::threads::policies {

    /// What the value of a setting is. A scheduler reads each setting as its
    /// type (see scheduler_tuning_parameters::get), so that its decisions don't
    /// convert values.
    HPX_CXX_CORE_EXPORT enum class tuning_parameter_type : std::uint8_t {
        /// a switch, count or size, up to 2^32 - 1, kept as a
        /// std::uint32_t
        integer = 0,

        /// a value with a fraction (for instance a time in microseconds),
        /// kept as a float
        real = 1
    };

    /// The types the value of a setting is read and changed as.
    HPX_CXX_CORE_EXPORT template <typename T>
    concept tuning_value_type =
        std::same_as<T, std::uint32_t> || std::same_as<T, float>;

    /// The type of the settings that keep values of the given type.
    HPX_CXX_CORE_EXPORT template <tuning_value_type T>
    inline constexpr tuning_parameter_type tuning_parameter_type_of =
        std::same_as<T, float> ? tuning_parameter_type::real :
                                 tuning_parameter_type::integer;

    /// A value of a setting of either type, in the one word a setting keeps
    /// its value in (see scheduler_tuning_parameters).
    HPX_CXX_CORE_EXPORT class tuning_value
    {
    public:
        constexpr tuning_value() noexcept = default;

        explicit constexpr tuning_value(std::uint32_t const value) noexcept
          : bits_(value)
        {
        }

        explicit constexpr tuning_value(float const value) noexcept
          : bits_(hpx::bit_cast<std::uint32_t>(value))
        {
        }

        /// The value as the type it was made from.
        template <tuning_value_type T>
        [[nodiscard]] constexpr T as() const noexcept
        {
            return hpx::bit_cast<T>(bits_);
        }

    private:
        std::uint32_t bits_ = 0;
    };

    /// Describes a setting a scheduler reads where it makes a decision (for
    /// instance whether to wake up a sleeping worker) and that a tuner may
    /// change while the scheduler runs (see scheduler_tuning_parameters::add).
    HPX_CXX_CORE_EXPORT struct tuning_parameter_info
    {
        /// The name of the configuration entry the setting is read from (for
        /// instance "hpx.min_idle_backoff_time"), which also identifies it for
        /// tuners.
        char const* name;

        /// The range a tuner may move the setting in, of the type of the
        /// setting.
        tuning_value min_value;
        tuning_value max_value;

        /// Whether each worker has its own value (read where that worker makes
        /// a decision), or one value holds for the whole pool (read where no
        /// worker index is known, for instance when a thread is created from
        /// outside the pool).
        bool per_worker;

        /// What its value is.
        tuning_parameter_type type;

        /// The given value of the type of the setting within its range.
        template <tuning_value_type T>
        [[nodiscard]] constexpr T clamped(T const value) const noexcept
        {
            HPX_ASSERT(type == tuning_parameter_type_of<T>);
            if constexpr (std::same_as<T, float>)
            {
                if (value != value)
                {
                    // Fall back to min_value if value is NaN (e.g. from
                    // division by zero in a dynamic tuner), as
                    // default_value is not stored in tuning_parameter_info
                    // and min_value is a safe conservative fallback.
                    return min_value.as<float>();
                }
            }
            return std::clamp(value, min_value.as<T>(), max_value.as<T>());
        }
    };

    /// The current values of the tunable settings of a scheduler, one set per
    /// worker. A scheduler registers its settings while it is constructed (see
    /// add) and reads them where it makes its decisions (see get). A tuner (see
    /// scheduler_tuner) may change them (see set) at any time; the scheduler
    /// sees a change at its next decision.
    HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT scheduler_tuning_parameters
    {
    public:
        /// The number of settings a scheduler can register.
        static constexpr std::size_t max_parameters = 16;

        /// Returned by find for an unknown setting.
        static constexpr std::size_t npos = static_cast<std::size_t>(-1);

        explicit scheduler_tuning_parameters(std::size_t num_workers);

        // owned by the scheduler, which hands out references to it
        scheduler_tuning_parameters(
            scheduler_tuning_parameters const&) = delete;
        scheduler_tuning_parameters(scheduler_tuning_parameters&&) = delete;
        scheduler_tuning_parameters& operator=(
            scheduler_tuning_parameters const&) = delete;
        scheduler_tuning_parameters& operator=(
            scheduler_tuning_parameters&&) = delete;

        /// Register the setting with the given name (the name of its
        /// configuration entry), the range a tuner may move it in, and its
        /// initial value for all workers (usually the value of its
        /// configuration entry). The range and the value are of the type of the
        /// setting (see tuning_parameter_type_of). Returns the index the
        /// scheduler reads it with. Throws if more than max_parameters settings
        /// are registered or if a setting is registered twice.
        template <tuning_value_type T>
        std::size_t add(char const* name, T const min_value, T const max_value,
            bool const per_worker, T const value)
        {
            HPX_ASSERT(min_value <= max_value);
            std::size_t const id = add_setting(
                {name, tuning_value(min_value), tuning_value(max_value),
                    per_worker, tuning_parameter_type_of<T>});
            set_all(id, value);
            return id;
        }

        /// The number of registered settings.
        [[nodiscard]] std::size_t size() const noexcept
        {
            return infos_.size();
        }

        /// The number of workers the settings are kept for.
        [[nodiscard]] std::size_t num_workers() const noexcept
        {
            return values_.size();
        }

        /// The description of the given setting.
        [[nodiscard]] tuning_parameter_info const& info(
            std::size_t id) const noexcept
        {
            HPX_ASSERT(id < infos_.size());
            return infos_[id];
        }

        /// The index of the setting with the given name, or npos.
        [[nodiscard]] std::size_t find(std::string_view name) const noexcept;

        /// The current value of the given setting for the given worker, as the
        /// type of the setting. This is what a scheduler reads where it
        /// decides.
        template <tuning_value_type T>
        [[nodiscard]] T get(std::size_t worker, std::size_t id) const noexcept
        {
            HPX_ASSERT(worker < values_.size() && id < infos_.size() &&
                infos_[id].type == tuning_parameter_type_of<T>);
            return values_[worker]
                .data_[id]
                .load(std::memory_order_relaxed)
                .as<T>();
        }

        /// The current value of the given setting that holds for the whole pool
        /// (see tuning_parameter_info::per_worker), as the type of the setting.
        template <tuning_value_type T>
        [[nodiscard]] T get(std::size_t id) const noexcept
        {
            HPX_ASSERT(id < infos_.size() && !infos_[id].per_worker);
            // set_all keeps the values of all workers equal
            return get<T>(0, id);
        }

        /// Change the given setting for the given worker, with a value of
        /// the type of the setting. The value is clamped to the range of the
        /// setting. If a NaN value is passed, the setting is set to its
        /// minimum bound. Settings that hold for the whole pool can only be
        /// changed with set_all.
        template <tuning_value_type T>
        void set(std::size_t worker, std::size_t id, T value) noexcept
        {
            HPX_ASSERT(worker < values_.size() && id < infos_.size() &&
                infos_[id].per_worker);
            values_[worker].data_[id].store(
                tuning_value(infos_[id].clamped(value)),
                std::memory_order_relaxed);
        }

        /// Change the given setting for all workers, with a value of the
        /// type of the setting. The value is clamped to the range of the
        /// setting. If a NaN value is passed, the setting is set to its
        /// minimum bound.
        template <tuning_value_type T>
        void set_all(std::size_t id, T value) noexcept
        {
            HPX_ASSERT(id < infos_.size());
            tuning_value const in_range(infos_[id].clamped(value));
            for (auto& values : values_)
            {
                values.data_[id].store(in_range, std::memory_order_relaxed);
            }
        }

    private:
        // adds the description of a setting, returns its index
        std::size_t add_setting(tuning_parameter_info const& info);

        std::vector<tuning_parameter_info> infos_;

        // the values of a worker are read by that worker where it makes its
        // decisions and written only by a tuner, keep them on their own lines
        using worker_values =
            std::array<std::atomic<tuning_value>, max_parameters>;
        static_assert(std::atomic<tuning_value>::is_always_lock_free);
        std::vector<util::aligned_line_data<worker_values>> values_;
    };

    /// One part of the tuner of a scheduler (see scheduler_tuner): it decides
    /// some of the tunable settings (see scheduler_tuning_parameters), or only
    /// looks at what the scheduler did (as the part that records). The parts
    /// of a tuner write disjoint settings and, in an update, read only the
    /// counters and their own settings, never what another part decided in
    /// the same update. So they can be combined in any order. A part is
    /// registered under a name (see register_scheduler_tuner_part) and
    /// selected per thread pool with the configuration entry
    /// hpx.scheduler_tuner.
    HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT scheduler_tuner_part
    {
    public:
        scheduler_tuner_part() = default;

        scheduler_tuner_part(scheduler_tuner_part const&) = delete;
        scheduler_tuner_part(scheduler_tuner_part&&) = delete;
        scheduler_tuner_part& operator=(scheduler_tuner_part const&) = delete;
        scheduler_tuner_part& operator=(scheduler_tuner_part&&) = delete;

        virtual ~scheduler_tuner_part();

        /// The name the part is registered under, for messages.
        [[nodiscard]] virtual std::string_view name() const noexcept = 0;

        /// The names of the settings the part writes (see
        /// tuning_parameter_info::name). Two parts of a tuner can't write
        /// the same setting. A setting the scheduler doesn't have is left
        /// alone by the part (see attach).
        [[nodiscard]] virtual std::span<std::string_view const> settings()
            const noexcept = 0;

        /// Called once the scheduler has registered its settings, before its
        /// workers start: the part finds the settings it writes, and leaves
        /// out those the scheduler doesn't have.
        virtual void attach(scheduler_tuning_parameters& /*parameters*/) {}

        /// How often the part wants to decide, asked after attach. Zero,
        /// the default, means never: its update isn't called, its
        /// after_update is if another part gives the tuner an update period.
        [[nodiscard]] virtual std::chrono::milliseconds period() const
        {
            return std::chrono::milliseconds(0);
        }

        /// Called every period while the workers of the scheduler's pool
        /// run (see scheduler_tuner::update). The part reads what the
        /// scheduler did (counters, written while it reads them, so
        /// approximate) and may change its settings in response. It runs on a
        /// worker of the pool, in a round of its scheduling loop: it has to be
        /// short and must not block or suspend (anything that blocks, such as
        /// writing to a file, belongs on an I/O thread).
        virtual void update(scheduler_tuning_counters const& /*counters*/,
            scheduler_tuning_parameters& /*parameters*/)
        {
        }

        /// Called after every update of the tuner, once all parts have
        /// decided: the settings are final here. For parts that look at what
        /// was decided, such as the one that records. Under the same
        /// conditions as update.
        virtual void after_update(scheduler_tuning_counters const& /*counters*/,
            scheduler_tuning_parameters const& /*parameters*/)
        {
        }

        /// Called once when the scheduler is destroyed, after its workers
        /// have stopped, if the tuner has an update period: the counters as
        /// they are at the end, also those counted since the last update.
        /// Not called while the pool is only suspended. Does nothing by
        /// default.
        virtual void finish(scheduler_tuning_counters const& /*counters*/,
            scheduler_tuning_parameters const& /*parameters*/)
        {
        }
    };

    /// The tuner of a scheduler: its parts (see scheduler_tuner_part), in no
    /// particular order. A tuner without parts keeps the values the settings
    /// were configured with ("static", the default). Its update period is the
    /// shortest period of its parts; a part with a longer one decides every
    /// n-th update, the nearest whole number of updates to its period (the
    /// counters only grow, so a part that reads them less often misses
    /// nothing). After the parts' updates every part's after_update is
    /// called.
    HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT scheduler_tuner final
    {
    public:
        /// Throws hpx::exception (bad_parameter) if two parts write the same
        /// setting.
        explicit scheduler_tuner(
            std::vector<std::unique_ptr<scheduler_tuner_part>> parts = {});

        scheduler_tuner(scheduler_tuner const&) = delete;
        scheduler_tuner(scheduler_tuner&&) = delete;
        scheduler_tuner& operator=(scheduler_tuner const&) = delete;
        scheduler_tuner& operator=(scheduler_tuner&&) = delete;

        ~scheduler_tuner();

        /// Called once the scheduler has registered its settings, before its
        /// workers start: attaches the parts, then fixes the update period.
        void attach(scheduler_tuning_parameters& parameters);

        /// How often update is called while the scheduler's pool runs. Zero
        /// means never: the scheduler then runs no thread for its tuner.
        [[nodiscard]] std::chrono::milliseconds update_period() const noexcept
        {
            return period_;
        }

        /// Called every update_period while the workers of the scheduler's
        /// pool run (not while the pool is suspended or stopped), on a worker
        /// of the pool in a round of its scheduling loop (see
        /// scheduler_base::add_polling_function), and not while all workers
        /// sleep. One update runs at a time. Calls the update of each part
        /// that is due, then every part's after_update.
        void update(scheduler_tuning_counters const& counters,
            scheduler_tuning_parameters& parameters);

        /// Called once when the scheduler is destroyed, after its workers
        /// have stopped, if the tuner has an update period: calls every
        /// part's finish.
        void finish(scheduler_tuning_counters const& counters,
            scheduler_tuning_parameters const& parameters);

        /// The parts of this tuner.
        [[nodiscard]] std::span<std::unique_ptr<scheduler_tuner_part> const>
        parts() const noexcept
        {
            return parts_;
        }

        /// The part of the given type, for tools that look at what it
        /// decided; nullptr if the tuner has none.
        template <typename Part>
        [[nodiscard]] Part const* find() const noexcept
        {
            auto const it = std::find_if(
                parts_.begin(), parts_.end(), [](auto const& part) {
                    return dynamic_cast<Part const*>(part.get()) != nullptr;
                });
            return it == parts_.end() ? nullptr :
                                        dynamic_cast<Part const*>(it->get());
        }

    private:
        std::vector<std::unique_ptr<scheduler_tuner_part>> parts_;

        // per part with a period: the updates of the tuner per update of the
        // part, and the updates since its last one
        struct due
        {
            scheduler_tuner_part* part;
            std::uint64_t every;
            std::uint64_t count;
        };
        std::vector<due> due_;
        std::chrono::milliseconds period_{0};
    };

    /// What a tuner can find out when it is created: the pool whose scheduler
    /// it tunes, and its own configuration entries. Whoever creates the
    /// scheduler fills it in; the thread manager does for the pools it creates
    /// (from the runtime configuration), code that creates a pool itself passes
    /// what it has. Valid only while the tuner is created: a tuner reads what
    /// it needs in its constructor.
    HPX_CXX_CORE_EXPORT struct scheduler_tuner_context
    {
        /// The name of the thread pool, empty if not known.
        std::string pool_name;

        /// The value of the configuration entry hpx.scheduler_tuner.<key>, or
        /// default_value if there is none (see get_entry). Empty if there is
        /// no configuration.
        hpx::function<std::string(
            std::string_view key, std::string_view default_value)>
            lookup;

        /// The value of hpx.scheduler_tuner.<key>, or default_value.
        [[nodiscard]] std::string get_entry(std::string_view const key,
            std::string_view const default_value) const
        {
            return lookup ? lookup(key, default_value) :
                            std::string(default_value);
        }
    };

    /// Creates a tuner part for the given context.
    HPX_CXX_CORE_EXPORT using scheduler_tuner_part_factory =
        hpx::function<std::unique_ptr<scheduler_tuner_part>(
            scheduler_tuner_context const&)>;

    /// Make a tuner part available under the given name, for use with the
    /// configuration entry hpx.scheduler_tuner. Register parts before the
    /// runtime is started. A part registered under an existing name replaces
    /// the earlier one.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void register_scheduler_tuner_part(
        std::string const& name, scheduler_tuner_part_factory factory);

    /// The names of the parts in the given comma separated list (see
    /// hpx.scheduler_tuner), without the blanks around them, in their order;
    /// empty names and "static" are left out. The views refer to names.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<std::string_view>
    scheduler_tuner_part_names(std::string_view names);

    /// The tuner that names the rows of the idle tuning table
    /// (hpx.idle_tuning.<scheduler>.<tuner>) of the tuned scheduler for the
    /// given list of parts (see hpx.scheduler_tuner): "adaptive-spin" if it
    /// is one of the parts, whatever the others, "static" otherwise.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::string idle_tuning_tuner(
        std::string_view names);

    /// Create the tuner with the parts named in the given comma separated
    /// list, in any order, for the given context ("static" or an empty list:
    /// no part; "adaptive-spin", "record" and "null" are always available).
    /// If the context has the entry hpx.scheduler_tuner.record, the part
    /// "record" is added if the list doesn't name it. Throws hpx::exception
    /// (bad_parameter) for an unknown name, a name listed twice, two parts
    /// that write the same setting, an invalid entry of a part, or a file
    /// that can't be opened.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::unique_ptr<scheduler_tuner>
    create_scheduler_tuner(std::string_view names,
        scheduler_tuner_context const& context = scheduler_tuner_context{});
}    // namespace hpx::threads::policies

#include <hpx/config/warnings_suffix.hpp>
