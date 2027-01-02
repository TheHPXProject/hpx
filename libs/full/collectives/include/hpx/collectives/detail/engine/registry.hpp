//  Copyright (c) 2026 Anshuman Agrawal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/collectives/config/defines.hpp>

#include <hpx/collectives/detail/engine/fwd.hpp>
#include <hpx/collectives/detail/engine/message.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <memory>
#include <string>
#include <typeinfo>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

// The registry of a locality holds the operations of all of its sites, so that
// an arriving message finds its operation. A message can arrive before the
// operation has started here: it then creates the entry, which keeps the
// message until the operation starts.
//
// An entry is released
//  - when its operation has finished or failed,
//  - when a locality of its communicator is lost,
//  - when the handle returned by registry_watch_localities goes away, or
//  - when the runtime exits.
//
// A message that arrives after its communicator is gone can't be told from one
// that is early. It stays until the runtime exits.
namespace hpx::collectives::detail::engine {

    HPX_CXX_EXPORT struct HPX_EXPORT registry_entry
      : std::enable_shared_from_this<registry_entry>
    {
        virtual ~registry_entry();

        /// The payload type of the operation. It is nullptr for errors that
        /// arrived before the type of the operation was known.
        [[nodiscard]] virtual std::type_info const* payload_type()
            const noexcept = 0;

        /// Add an error to an entry that is not in the registry yet.
        virtual void seed_error(
            msg_header const& header, std::string error_msg) noexcept = 0;

        /// Deliver an error to an entry that is in the registry.
        virtual void deliver_error(
            msg_header const& header, std::string error_msg) noexcept = 0;

        /// Give up an operation that has not started: drop its messages, and
        /// the ones that still arrive. Returns false if it has started.
        [[nodiscard]] virtual bool abandon() noexcept = 0;
    };

    HPX_CXX_EXPORT enum class acquire_status : std::uint8_t {
        ok = 0,
        /// The entry exists, for another kind or payload type.
        mismatch,
        /// The operation has finished already.
        finished,
        /// The communicator has lost a locality.
        locality_lost,
        /// The runtime has stopped.
        stopped
    };

    HPX_CXX_EXPORT struct registry_acquire_result
    {
        std::shared_ptr<registry_entry> entry;
        acquire_status status = acquire_status::ok;
        std::uint32_t lost_locality = 0;    ///< set for locality_lost only
    };

    HPX_CXX_EXPORT using entry_factory_type =
        std::shared_ptr<registry_entry> (*)(registry_key const&);

    /// Find the entry of an operation, or add the one made by \a factory.
    HPX_CXX_EXPORT HPX_EXPORT registry_acquire_result registry_acquire_entry(
        registry_key const& key, std::type_info const& payload_type,
        entry_factory_type factory);

    /// Remove \a entry and mark its generation as finished: messages that
    /// arrive for it later are dropped.
    HPX_CXX_EXPORT HPX_EXPORT void registry_finish_entry(
        registry_key const& key, registry_entry const& entry) noexcept;

    /// Mark the generation of \a key as finished without running it, and drop
    /// the messages that have arrived for it.
    HPX_CXX_EXPORT HPX_EXPORT void registry_cancel_entry(
        registry_key const& key) noexcept;

    /// Deliver an error to its operation, or keep it until that one starts.
    HPX_CXX_EXPORT HPX_EXPORT void registry_deliver_error(
        msg_header const& header, std::string error_msg) noexcept;

    /// Fail the operations of \a site if one of \a locality_ids is lost, also
    /// if that has happened before. The communicator never recovers, not even
    /// if the locality joins again.
    ///
    /// The returned handle has to outlive all operations of the site. The
    /// registry forgets the site once the handle goes away.
    /// \throws hpx::exception if the site is watched already, or if the
    /// runtime has stopped.
    HPX_CXX_EXPORT [[nodiscard]] HPX_EXPORT std::shared_ptr<void const>
    registry_watch_localities(comm_key const& comm, std::uint32_t site,
        std::vector<std::uint32_t> locality_ids);

    /// Fail all running and later operations of the watched sites whose
    /// communicator uses \a locality_id. HPX calls this for a lost locality.
    HPX_CXX_EXPORT HPX_EXPORT void registry_locality_lost(
        std::uint32_t locality_id) noexcept;

    /// The error of an operation on a communicator that lost \a locality_id.
    HPX_CXX_EXPORT [[nodiscard]] HPX_EXPORT std::exception_ptr
    make_lost_locality_exception(std::uint32_t locality_id) noexcept;
}    // namespace hpx::collectives::detail::engine

#include <hpx/config/warnings_suffix.hpp>
