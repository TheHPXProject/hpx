//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCEL_COALESCING)
#include <hpx/modules/functional.hpp>
#include <hpx/modules/lock_registration.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/synchronization.hpp>

#include <hpx/parcel_coalescing/message_buffer.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <type_traits>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

///////////////////////////////////////////////////////////////////////////////
namespace hpx::plugins::parcel {

    struct coalescing_message_handler;

    namespace detail {

        struct histogram_collector_base
        {
            virtual ~histogram_collector_base() {}
            virtual void add_value(std::int64_t value) = 0;
        };

        // The callbacks of a message handler (for its performance counters and
        // for changes of the configuration) may be called after the handler is
        // gone. They refer to it through this object, which outlives it, and
        // do nothing then.
        class callback_target
        {
        public:
            explicit callback_target(
                coalescing_message_handler* handler) noexcept
              : handler_(handler)
            {
            }

            // The handler can't go away while the function runs.
            template <typename F, typename... Ts>
            std::invoke_result_t<F, coalescing_message_handler*, Ts...> invoke(
                F f, Ts&&... ts)
            {
                std::unique_lock<hpx::spinlock> l(mtx_);
                if (handler_ == nullptr)
                {
                    return std::invoke_result_t<F, coalescing_message_handler*,
                        Ts...>();
                }

                // f locks the handler, it may have to wait for that
                [[maybe_unused]] hpx::util::ignore_while_checking const il(&l);
                return HPX_INVOKE(f, handler_, HPX_FORWARD(Ts, ts)...);
            }

            // Waits for a function that is running.
            void detach()
            {
                std::scoped_lock<hpx::spinlock> l(mtx_);
                handler_ = nullptr;
            }

        private:
            hpx::spinlock mtx_;
            coalescing_message_handler* handler_;
        };

        // Keeps a handler in the list of those that are notified about changes
        // of the configuration, and detaches its callbacks in the end.
        class callback_registration
        {
        public:
            explicit callback_registration(coalescing_message_handler* handler);
            ~callback_registration();

            callback_registration(callback_registration const&) = delete;
            callback_registration(callback_registration&&) = delete;
            callback_registration& operator=(
                callback_registration const&) = delete;
            callback_registration& operator=(callback_registration&&) = delete;

            std::shared_ptr<callback_target> const& target() const noexcept
            {
                return target_;
            }

        private:
            std::shared_ptr<callback_target> target_;
        };
    }    // namespace detail

    struct HPX_LIBRARY_EXPORT coalescing_message_handler
      : parcelset::policies::message_handler
    {
        using mutex_type = hpx::spinlock;

    public:
        using write_handler_type =
            parcelset::policies::message_handler::write_handler_type;

        coalescing_message_handler(char const* action_name,
            parcelset::parcelport* pp,
            std::size_t num = static_cast<std::size_t>(-1),
            std::size_t interval = static_cast<std::size_t>(-1));

        void put_parcel(parcelset::locality const& dest, parcelset::parcel p,
            write_handler_type f) noexcept override;

        bool flush(parcelset::policies::message_handler::flush_mode mode,
            bool stop_buffering = false) override;

        void flush_terminate();

        // access performance counter data
        std::int64_t get_parcels_count(bool reset);
        std::int64_t get_messages_count(bool reset);
        std::int64_t get_parcels_per_message_count(bool reset);
        std::int64_t get_average_time_between_parcels(bool reset);
        std::vector<std::int64_t> get_time_between_parcels_histogram(
            bool reset);
        void get_time_between_parcels_histogram_creator(
            std::int64_t min_boundary, std::int64_t max_boundary,
            std::int64_t num_buckets,
            hpx::function<std::vector<std::int64_t>(bool)>& result);

        // register the given action
        static void register_action(char const* action, error_code& ec);

        // notify the handlers about changes of the configuration
        static void register_config_callbacks();

    protected:
        // put_parcel without its guard: takes p and f by moving them out,
        // throws only while it hasn't
        void put_parcel_impl(parcelset::locality const& dest,
            parcelset::parcel& p, write_handler_type& f);

        bool timer_flush();
        bool flush_locked(std::unique_lock<mutex_type>& l,
            parcelset::policies::message_handler::flush_mode mode,
            bool stop_buffering, bool cancel_timer);

    private:
        void update_num_messages();
        void update_interval();

        // Returns a callback that invokes the given member function, or
        // returns a default constructed value if the handler is gone.
        template <typename R, typename... Ts>
        auto make_callback(R (coalescing_message_handler::*f)(Ts...)) const
        {
            return [target = callbacks_.target(), f](Ts... ts) -> R {
                return target->invoke(f, HPX_FORWARD(Ts, ts)...);
            };
        }

        mutable mutex_type mtx_;
        parcelset::parcelport* pp_;
        std::size_t num_coalesced_parcels_;
        std::size_t interval_;
        detail::message_buffer buffer_;
        util::pool_timer timer_;
        bool stopped_;
        bool allow_background_flush_;
        std::string action_name_;

        // performance counter data
        std::int64_t num_parcels_;
        std::int64_t reset_num_parcels_;
        std::int64_t reset_num_parcels_per_message_parcels_;
        std::int64_t num_messages_;
        std::int64_t reset_num_messages_;
        std::int64_t reset_num_parcels_per_message_messages_;
        std::int64_t started_at_;
        std::int64_t reset_time_num_parcels_;
        std::int64_t last_parcel_time_;

        // collects percentiles
        std::unique_ptr<detail::histogram_collector_base> time_between_parcels_;
        std::int64_t histogram_min_boundary_;
        std::int64_t histogram_max_boundary_;
        std::int64_t histogram_num_buckets_;

        // the last member: the callbacks are detached first
        detail::callback_registration callbacks_;
    };
}    // namespace hpx::plugins::parcel

#include <hpx/config/warnings_suffix.hpp>

#endif
