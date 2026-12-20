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

#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_local.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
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

    // calls the write handlers of a message's parcels
    inline void call_write_handlers(write_handlers_type& handlers,
        written_parcels_type& parcels, std::error_code const& e)
    {
        HPX_ASSERT(parcels.size() == handlers.size());
        std::exception_ptr first_ep;
        for (std::size_t i = 0; i != parcels.size(); ++i)
        {
            std::exception_ptr callback_ep;
            try
            {
                handlers[i](e, parcels[i]);
            }
            catch (...)
            {
                callback_ep = std::current_exception();
            }
            handlers[i].reset();
            if (callback_ep)
            {
                if (!first_ep)
                {
                    first_ep = HPX_MOVE(callback_ep);
                }
                else
                {
                    try
                    {
                        hpx::report_error(HPX_MOVE(callback_ep));
                    }
                    catch (...)
                    {
                        // the error hook threw: keep calling remaining handlers
                    }
                }
            }
        }
        if (first_ep)
        {
            std::rethrow_exception(HPX_MOVE(first_ep));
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

        call_for_each(handlers_type&& handlers, parcels_type&& parcels,
            std::shared_ptr<conduit_sends> sends = nullptr) noexcept
          : handlers_(HPX_MOVE(handlers))
          , parcels_(HPX_MOVE(parcels))
          , sends_(HPX_MOVE(sends))
        {
        }

        call_for_each(call_for_each&& other) noexcept = default;
        call_for_each& operator=(call_for_each&& other) noexcept = default;

        void operator()(std::error_code const& e)
        {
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
