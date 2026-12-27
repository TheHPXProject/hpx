//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCEL_COALESCING)
#include <hpx/assert.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/threading_base.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <utility>
#include <vector>

namespace hpx::plugins::parcel::detail {

    class message_buffer
    {
    public:
        enum class message_buffer_append_state : std::uint8_t
        {
            normal = 0,
            first_message = 1,
            buffer_now_full = 2,
            singleton_buffer = 3
        };

#define HPX_MESSAGE_BUFFER_APPEND_STATE_UNSCOPED_ENUM_DEPRECATION_MSG          \
    "The unscoped message_buffer_append_state names are deprecated. "          \
    "Please use message_buffer_append_state::<value> instead."

        HPX_DEPRECATED_V(
            2, 0, HPX_MESSAGE_BUFFER_APPEND_STATE_UNSCOPED_ENUM_DEPRECATION_MSG)
        static constexpr message_buffer_append_state normal =
            message_buffer_append_state::normal;
        HPX_DEPRECATED_V(
            2, 0, HPX_MESSAGE_BUFFER_APPEND_STATE_UNSCOPED_ENUM_DEPRECATION_MSG)
        static constexpr message_buffer_append_state first_message =
            message_buffer_append_state::first_message;
        HPX_DEPRECATED_V(
            2, 0, HPX_MESSAGE_BUFFER_APPEND_STATE_UNSCOPED_ENUM_DEPRECATION_MSG)
        static constexpr message_buffer_append_state buffer_now_full =
            message_buffer_append_state::buffer_now_full;
        HPX_DEPRECATED_V(
            2, 0, HPX_MESSAGE_BUFFER_APPEND_STATE_UNSCOPED_ENUM_DEPRECATION_MSG)
        static constexpr message_buffer_append_state singleton_buffer =
            message_buffer_append_state::singleton_buffer;

#undef HPX_MESSAGE_BUFFER_APPEND_STATE_UNSCOPED_ENUM_DEPRECATION_MSG

        message_buffer()
          : max_messages_(0)
        {
        }

        explicit message_buffer(std::size_t max_messages)
          : max_messages_(max_messages)
        {
            messages_.reserve(max_messages);
            handlers_.reserve(max_messages);
        }

        message_buffer(message_buffer&& rhs) noexcept
          : dest_(HPX_MOVE(rhs.dest_))
          , messages_(HPX_MOVE(rhs.messages_))
          , handlers_(HPX_MOVE(rhs.handlers_))
          , max_messages_(rhs.max_messages_)
        {
        }

        message_buffer& operator=(message_buffer&& rhs) noexcept
        {
            if (&rhs != this)
            {
                max_messages_ = rhs.max_messages_;
                dest_ = HPX_MOVE(rhs.dest_);
                messages_ = HPX_MOVE(rhs.messages_);
                handlers_ = HPX_MOVE(rhs.handlers_);
            }
            return *this;
        }

        // Send the buffered parcels. This doesn't throw, the parcels were
        // taken when they were buffered: a failure goes to their handlers
        // (put_parcels doesn't throw either).
        void operator()(parcelset::parcelport* pp) noexcept
        {
            if (messages_.empty())
            {
                return;
            }

            if (nullptr == threads::get_self_ptr())
            {
                hpx::detail::try_catch_exception_ptr([&] { reschedule(pp); },
                    [&](std::exception_ptr const& ep) {
                        parcelset::detail::complete_with_error(
                            messages_, handlers_, ep);
                    });
                return;
            }

            pp->put_parcels(dest_, HPX_MOVE(messages_), HPX_MOVE(handlers_));
        }

    private:
        struct pending_parcels
        {
            parcelset::locality dest;
            std::vector<parcelset::parcel> parcels;
            std::vector<parcelset::write_handler_type> handlers;
        };

        // Run put_parcels on a new HPX thread. If that thread isn't created,
        // the parcels are back in this buffer and the error is thrown.
        void reschedule(parcelset::parcelport* pp)
        {
            auto const pending = std::make_shared<pending_parcels>(
                pending_parcels{dest_, {}, {}});
            std::swap(pending->parcels, messages_);
            std::swap(pending->handlers, handlers_);

            hpx::detail::try_catch_exception_ptr(
                [&] {
                    threads::thread_init_data data(
                        threads::make_thread_function_nullary([pp, pending]() {
                            pp->put_parcels(pending->dest,
                                HPX_MOVE(pending->parcels),
                                HPX_MOVE(pending->handlers));
                        }),
                        "parcelhandler::put_parcel",
                        threads::thread_priority::boost,
                        threads::thread_schedule_hint(),
                        threads::thread_stacksize::default_,
                        threads::thread_schedule_state::pending, true);
                    threads::register_thread(data);
                },
                [&](std::exception_ptr const& ep) {
                    // the thread wasn't created, nothing took the parcels
                    std::swap(pending->parcels, messages_);
                    std::swap(pending->handlers, handlers_);
                    std::rethrow_exception(ep);
                });
        }

    public:
        // Takes p and f by moving them out, only once nothing can fail
        // anymore: if this throws, both are still the caller's.
        message_buffer_append_state append(parcelset::locality const& dest,
            parcelset::parcel& p, parcelset::write_handler_type& f)
        {
            message_buffer_append_state result =
                message_buffer_append_state::normal;
            if (messages_.empty())
            {
                HPX_ASSERT(handlers_.empty());

                result = message_buffer_append_state::first_message;
                dest_ = dest;
            }
            else
            {
                HPX_ASSERT(messages_.size() == handlers_.size());
                HPX_ASSERT(dest_ == dest);
            }

            // make room first (growing as push_back would): the parcel and
            // its handler go in together, or not at all. The space for
            // max_messages_ is usually reserved already (see clear()).
            if (messages_.size() == messages_.capacity() ||
                handlers_.size() == handlers_.capacity())
            {
                std::size_t const capacity =
                    (std::max) (std::size_t(8), 2 * messages_.size());
                messages_.reserve(capacity);
                handlers_.reserve(capacity);
            }
            messages_.push_back(HPX_MOVE(p));
            handlers_.push_back(HPX_MOVE(f));

            if (messages_.size() >= max_messages_)
                result = message_buffer_append_state::buffer_now_full;

            return result;
        }

        bool empty() const
        {
            HPX_ASSERT(messages_.size() == handlers_.size());
            return messages_.empty();
        }

        void clear()
        {
            dest_ = parcelset::locality();
            messages_.clear();
            handlers_.clear();

            messages_.reserve(max_messages_);
            handlers_.reserve(max_messages_);
        }

        std::size_t size() const
        {
            HPX_ASSERT(messages_.size() == handlers_.size());
            return messages_.size();
        }

        double fill_ratio() const
        {
            return double(messages_.size()) / double(max_messages_);
        }

        void swap(message_buffer& o)
        {
            std::swap(max_messages_, o.max_messages_);
            std::swap(dest_, o.dest_);
            std::swap(messages_, o.messages_);
            std::swap(handlers_, o.handlers_);
        }

        std::size_t capacity() const
        {
            return max_messages_;
        }

    private:
        parcelset::locality dest_;
        std::vector<parcelset::parcel> messages_;
        std::vector<parcelset::write_handler_type> handlers_;
        std::size_t max_messages_;
    };
}    // namespace hpx::plugins::parcel::detail

#endif
