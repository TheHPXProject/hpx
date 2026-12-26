//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/errors.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/runtime_local.hpp>

#include <hpx/parcelset_base/detail/handed_on_error.hpp>
#include <hpx/parcelset_base/locality_interface.hpp>

#include <cstdint>
#include <exception>

namespace hpx::parcelset::detail {

    namespace {

        // The exception recorded last on this thread, see
        // set_handed_on_error. It is replaced by the next one, so at most one
        // exception per thread is kept alive by it.
        std::exception_ptr& handed_on_error() noexcept
        {
            thread_local std::exception_ptr e;
            return e;
        }
    }    // namespace

    void set_handed_on_error(std::exception_ptr const& e) noexcept
    {
        // copying an exception_ptr only increments a reference count
        handed_on_error() = e;
    }

    bool report_if_handed_on(std::exception_ptr const& e,
        [[maybe_unused]] std::uint32_t const destination_locality_id) noexcept
    {
        std::exception_ptr& recorded = handed_on_error();
        if (!e || recorded != e)
        {
            return false;    // not an exception the record is about
        }
        recorded = nullptr;

#if defined(HPX_HAVE_FORCE_DISCONNECT)
        // the destination is unreachable, that's no error worth reporting
        if (parcelset::locality_was_disconnected(destination_locality_id))
        {
            return true;
        }
#endif

        // Reporting must not throw: the callers run in noexcept functions,
        // and there is nothing left to do if writing the report fails.
        hpx::detail::try_catch_exception_ptr(
            [&] {
                LPT_(error).format(
                    "sending a parcel failed after it was handed on, the "
                    "error isn't passed on to its destination: {}",
                    hpx::get_error_what(e));
                hpx::detail::report_exception_and_continue(e);
            },
            [](std::exception_ptr const&) {});
        return true;
    }
}    // namespace hpx::parcelset::detail

#endif
