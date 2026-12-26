//  Copyright (c) 2016 Thomas Heller
//  Copyright (c) 2021-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/functional.hpp>

#include <hpx/parcelset/parcelset_fwd.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <vector>
#endif

namespace hpx::parcelset::detail {

    HPX_CXX_EXPORT using put_parcel_type = hpx::move_only_function<void(
        parcelset::parcel&&, write_handler_type&&)>;

    // zero_copy_serialization_threshold: the one of the parcelport that will
    // send the parcel (0: the default)
    HPX_CXX_EXPORT void HPX_EXPORT parcel_await_apply(parcelset::parcel&& p,
        write_handler_type&& f, std::uint32_t archive_flags, put_parcel_type pp,
        std::size_t zero_copy_serialization_threshold = 0);

    HPX_CXX_EXPORT using put_parcels_type = hpx::move_only_function<void(
        std::vector<parcelset::parcel>&&, std::vector<write_handler_type>&&)>;

    // Unlike parcel_await_apply, this doesn't throw if preprocessing the
    // parcels fails: the write handlers of the parcels get the error (see
    // parcelport::put_parcels).
    HPX_CXX_EXPORT void HPX_EXPORT parcels_await_apply(
        std::vector<parcelset::parcel>&& p, std::vector<write_handler_type>&& f,
        std::uint32_t archive_flags, put_parcels_type pp,
        std::size_t zero_copy_serialization_threshold = 0);

    // Call the write handlers nobody has taken yet with the error ep, each
    // at most once: a handler that was moved on (to a sender or a queue) is
    // empty and is skipped, a handler that is called is moved out first. An
    // exception from a handler is reported, the other handlers still run.
    HPX_CXX_EXPORT void HPX_EXPORT complete_with_error(
        std::vector<parcelset::parcel>& parcels,
        std::vector<write_handler_type>& handlers,
        std::exception_ptr const& ep) noexcept;
    HPX_CXX_EXPORT void HPX_EXPORT complete_with_error(
        parcelset::parcel const& p, write_handler_type& handler,
        std::exception_ptr const& ep) noexcept;
}    // namespace hpx::parcelset::detail

#endif
