//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file locality_lost_error.hpp
/// \page hpx::parcelset::is_locality_lost_error
/// \headerfile hpx/parcelset_base.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <cstdint>
#include <exception>
#include <system_error>
#endif

namespace hpx::parcelset {

    /// Returns whether an error means that the locality an operation was
    /// about (the destination of a parcel, the target of an action) is lost:
    /// it went away, was disconnected (see hpx::force_disconnect()), or
    /// can't be reached anymore.
    ///
    /// All parts of HPX report a lost locality as
    /// hpx::error::locality_was_disconnected. The parcelports map the errors
    /// of their transports that mean that the peer is gone (for TCP: the
    /// connection was reset or aborted, the peer closed it, a connect was
    /// refused, ...) to that error where they detect them, so code above the
    /// parcel layer doesn't have to know about them. Errors that may also
    /// happen while the peer is alive (for TCP: a connect that times out or
    /// can't reach the host) are mapped only if node faults are tolerated
    /// (see hpx::tolerate_node_faults()). Use this function instead of
    /// comparing with hpx::error::locality_was_disconnected directly: it
    /// accepts the error in all of HPX's error categories (for any
    /// hpx::throwmode), and it is the one place to extend should more errors
    /// come to mean a lost locality.
    ///
    /// An error that comes from another locality (e.g. an exception thrown
    /// by a remote action) has lost its category on the way: an
    /// hpx::exception is sent as the value of its error only and is always
    /// an HPX error on arrival. An hpx::exception that holds an error of
    /// another category with the same value (e.g. a system error) is not a
    /// lost locality where it is thrown, but is one once it was sent to
    /// another locality. Exceptions that are not an hpx::exception (e.g. a
    /// std::system_error) keep their type and are never a lost locality.
    ///
    /// \param ec  The error to check, as reported by a send's completion
    ///            handler, or as stored in an hpx::error_code.
    ///
    /// \returns true if \a ec means that the locality is lost.
    HPX_CXX_EXPORT HPX_EXPORT bool is_locality_lost_error(
        std::error_code const& ec) noexcept;

    /// \copydoc is_locality_lost_error(std::error_code const&)
    ///
    /// \param e  The exception to check: an hpx::exception, or an exception
    ///           derived from it.
    HPX_CXX_EXPORT HPX_EXPORT bool is_locality_lost_error(
        hpx::exception const& e) noexcept;

    /// \copydoc is_locality_lost_error(std::error_code const&)
    ///
    /// \param e  The exception to check, e.g. as held by a future that
    ///           became ready with an error. Exceptions that are not an
    ///           hpx::exception never mean a lost locality, nor does an
    ///           empty \a e.
    HPX_CXX_EXPORT HPX_EXPORT bool is_locality_lost_error(
        std::exception_ptr const& e) noexcept;

    namespace detail {

        // The id of the locality that is lost, attached to the error made
        // for a call to it (see with_lost_locality()).
        //
        // This tag must NOT be serialized: do not add it to the information
        // that serialize_exception.cpp (in runtime_local) sends with an
        // exception. is_locality_lost_error(e, locality_id) relies on it
        // being known only on the locality that made the error. An error
        // that came back from another locality, e.g. because that locality
        // lost a third one, must never claim that the locality it came from
        // is lost.
        //
        // Defined in libs/full, so it is exported with HPX_CXX_EXPORT (the
        // default, HPX_CXX_CORE_EXPORT, exports only from the core
        // libraries when HPX is built with C++ modules).
        HPX_DEFINE_ERROR_INFO(HPX_CXX_EXPORT, lost_locality, std::uint32_t);
    }    // namespace detail

    /// Adds the lost locality to the error that reports its loss, so that
    /// is_locality_lost_error(std::exception_ptr const&, std::uint32_t) can
    /// tell which locality is lost. All parts of HPX that find that the
    /// destination of a call is lost report it with such an error: they make
    /// the error as any other (e.g. with HPX_GET_EXCEPTION, which records
    /// where it is reported) and pass it through this function.
    ///
    /// \code
    /// std::exception_ptr e = hpx::parcelset::with_lost_locality(
    ///     HPX_GET_EXCEPTION(hpx::error::locality_was_disconnected,
    ///         "my_function", "locality 3 was lost"),
    ///     3);
    /// \endcode
    ///
    /// \param e            The error, as made by HPX_GET_EXCEPTION or
    ///                     hpx::detail::get_exception().
    /// \param locality_id  The id of the locality that is lost.
    ///
    /// \returns The same error, naming \a locality_id. \a e itself if it is
    ///          not the error of a lost locality (see
    ///          is_locality_lost_error(std::exception_ptr const&)), or if
    ///          there is no memory to add the locality.
    HPX_CXX_EXPORT HPX_EXPORT std::exception_ptr with_lost_locality(
        std::exception_ptr const& e, std::uint32_t locality_id) noexcept;

    /// Returns whether an error means that a given locality is lost: it is
    /// the error of a lost locality (see is_locality_lost_error(
    /// std::exception_ptr const&)) that this locality made for a call to
    /// \a locality_id (see with_lost_locality()).
    ///
    /// A caller that gathers results from several localities can tell with
    /// this whether the locality it asked is gone, or whether that
    /// locality's answer failed because of another one that is lost: an
    /// error that came back from the locality it asked is never the loss of
    /// \a locality_id, even if it is the error of a lost locality.
    ///
    /// \param e            The exception to check, e.g. as held by a future
    ///                     that became ready with an error.
    /// \param locality_id  The id of the locality that was called.
    ///
    /// \returns true if \a e reports that \a locality_id is lost.
    HPX_CXX_EXPORT HPX_EXPORT bool is_locality_lost_error(
        std::exception_ptr const& e, std::uint32_t locality_id) noexcept;

    /// \copydoc is_locality_lost_error(std::exception_ptr const&, std::uint32_t)
    HPX_CXX_EXPORT HPX_EXPORT bool is_locality_lost_error(
        hpx::exception const& e, std::uint32_t locality_id) noexcept;
}    // namespace hpx::parcelset
