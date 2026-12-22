//  Copyright (c)      2013 Thomas Heller
//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/naming.hpp>

#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_local.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <exception>
#include <memory>
#include <mutex>
#include <system_error>
#include <utility>
#include <vector>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parcelset::detail {

    using write_handlers_type = std::vector<parcelport::write_handler_type>;
    using written_parcels_type = std::vector<parcelset::parcel>;

    // Credits already written to a message are no longer owned by its
    // parcels. Return them if encoding or writing that message fails before
    // the receiver can decode the archive. A TCP zero-copy receiver can
    // decode the archive before the remaining chunks have arrived.
    struct message_credits
    {
        using split_gids_type =
            serialization::detail::preprocess_gid_types::split_gids_type;

        split_gids_type gids_;
        std::shared_ptr<std::atomic<bool>> receiver_may_own_ =
            std::make_shared<std::atomic<bool>>(false);

        ~message_credits()
        {
            if (!receiver_may_own_->load(std::memory_order_acquire) &&
                hpx::get_runtime_ptr() != nullptr)
            {
                serialization::detail::preprocess_gid_types::return_credits(
                    gids_);
            }
        }

        void written() noexcept
        {
            receiver_may_own_->store(true, std::memory_order_release);
        }
    };

    // calls the write handlers of a message's parcels
    inline void call_write_handlers(write_handlers_type& handlers,
        written_parcels_type& parcels, std::error_code const& e)
    {
        HPX_ASSERT(parcels.size() == handlers.size());
        for (std::size_t i = 0; i != parcels.size(); ++i)
        {
            handlers[i](e, parcels[i]);
            handlers[i].reset();
        }
    }

    // A message some of whose chunks a device conduit sends: its write
    // handlers run once both the parcelport has written the message and the
    // conduit has sent those chunks (a handler may release the memory the
    // chunks refer to, as with a serialize_buffer in reference mode), with
    // the error of the write (the conduit reports its own errors).
    struct conduit_sends
    {
        // the parcelport has written the message
        void written(std::error_code const& e, write_handlers_type&& handlers,
            written_parcels_type&& parcels)
        {
            {
                std::lock_guard<std::mutex> l(mtx_);
                error_ = e;
                handlers_ = HPX_MOVE(handlers);
                parcels_ = HPX_MOVE(parcels);
                written_ = true;
                if (!sent_)
                {
                    return;
                }
            }
            call_write_handlers(handlers_, parcels_, error_);
        }

        // the conduit has sent the message's chunks (or failed to)
        void sent() noexcept
        {
            {
                std::lock_guard<std::mutex> l(mtx_);
                sent_ = true;
                if (!written_)
                {
                    return;
                }
            }
            try
            {
                call_write_handlers(handlers_, parcels_, error_);
            }
            catch (...)
            {
                // called while the conduit releases what it has kept alive
                hpx::report_error(std::current_exception());
            }
        }

    private:
        std::mutex mtx_;
        bool written_ = false;
        bool sent_ = false;
        std::error_code error_;
        write_handlers_type handlers_;
        written_parcels_type parcels_;
    };

    // what the conduit keeps alive while it sends a message's chunks: the
    // message's parcels (and the memory they refer to); once the conduit
    // releases it, the message's write handlers may run
    struct conduit_keep_alive
    {
        conduit_keep_alive(written_parcels_type parcels,
            std::shared_ptr<conduit_sends> sends) noexcept
          : parcels_(HPX_MOVE(parcels))
          , sends_(HPX_MOVE(sends))
        {
        }

        conduit_keep_alive(conduit_keep_alive const&) = delete;
        conduit_keep_alive& operator=(conduit_keep_alive const&) = delete;

        ~conduit_keep_alive()
        {
            parcels_.clear();
            if (sends_ != nullptr)
            {
                sends_->sent();
            }
        }

    private:
        written_parcels_type parcels_;
        std::shared_ptr<conduit_sends> sends_;
    };

    struct call_for_each
    {
        using handlers_type = write_handlers_type;
        using parcels_type = written_parcels_type;

        handlers_type handlers_;
        parcels_type parcels_;

        // the device conduit's sends of the message, if it sends some of its
        // chunks (see encode_parcels)
        std::shared_ptr<conduit_sends> sends_;

        std::shared_ptr<message_credits> credits_;

        call_for_each(handlers_type&& handlers, parcels_type&& parcels,
            std::shared_ptr<conduit_sends> sends = nullptr,
            std::shared_ptr<message_credits> credits = nullptr) noexcept
          : handlers_(HPX_MOVE(handlers))
          , parcels_(HPX_MOVE(parcels))
          , sends_(HPX_MOVE(sends))
          , credits_(HPX_MOVE(credits))
        {
        }

        call_for_each(call_for_each&& other) noexcept = default;
        call_for_each& operator=(call_for_each&& other) noexcept = default;

        void operator()(std::error_code const& e)
        {
            if (!e && credits_ != nullptr)
            {
                credits_->written();
            }
            if (sends_ != nullptr)
            {
                // the handlers run once the conduit has sent its chunks too
                std::shared_ptr<conduit_sends> const sends = HPX_MOVE(sends_);
                sends->written(e, HPX_MOVE(handlers_), HPX_MOVE(parcels_));
                return;
            }
            call_write_handlers(handlers_, parcels_, e);
        }
    };
}    // namespace hpx::parcelset::detail

#endif
