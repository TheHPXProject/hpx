////////////////////////////////////////////////////////////////////////////////
//  Copyright (c) 2011 Bryce Lelbach
//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/assert.hpp>
#include <hpx/modules/allocator_support.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/synchronization.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::agas {

    HPX_CXX_EXPORT struct notification_header;
    HPX_CXX_EXPORT struct registration_header;

    HPX_CXX_EXPORT struct HPX_EXPORT big_boot_barrier
    {
    public:
        big_boot_barrier(big_boot_barrier const&) = delete;
        big_boot_barrier(big_boot_barrier&&) = delete;
        big_boot_barrier& operator=(big_boot_barrier const&) = delete;
        big_boot_barrier& operator=(big_boot_barrier&&) = delete;

    private:
        parcelset::parcelport* pp;
        parcelset::endpoints_type const& endpoints;

        service_mode const service_type;
        parcelset::locality const bootstrap_agas;

        std::condition_variable cond;
        std::mutex mtx;
        std::size_t connected;

        // set by abort() to release spin() on startup failure
        bool aborted_;

        std::vector<parcelset::endpoints_type> localities;

        // root locality: ids of all registrations handled so far
        std::set<std::uint64_t> registrations;

        // root locality: the refused registrations, by id, with the id the
        // locality was given meanwhile and the reason, see send_refusal
        struct refusal
        {
            std::uint32_t target_locality_id;
            std::string reason;
        };
        std::map<std::uint64_t, refusal> refusals;

        // root locality: the answer to a successful registration, by its id,
        // kept so that a repetition of the registration after a lost or late
        // answer can be answered again (see repeat_registration)
        struct completed_registration
        {
            std::uint32_t target_locality_id = 0;
            parcelset::locality dest;
            std::shared_ptr<notification_header> hdr;
        };
        std::map<std::uint64_t, completed_registration>
            completed_registrations;

        // other localities: the registration has to be sent again
        bool try_again = false;

        // other localities: why the root locality has refused to register
        // this one, see refuse_registration
        std::string refused;

        // other localities: a successful registration answer was applied
        // already, see notify_worker (accessed with mtx held)
        bool notification_accepted = false;

        void spin();

        void register_with_root(registration_header const& hdr);
        void handle_registration_sent(
            std::error_code const& ec, parcelset::parcel const& p);
        void send_try_again(std::uint32_t target_locality_id,
            parcelset::locality const& dest, std::size_t attempts);

        void notify();

    public:
        struct scoped_lock
        {
        private:
            big_boot_barrier& bbb;
            bool notify_on_exit = true;

        public:
            explicit scoped_lock(big_boot_barrier& bbb_)
              : bbb(bbb_)
            {
                bbb.mtx.lock();
            }

            // Leave the lock without notifying the barrier, e.g. for a
            // repeated registration answer that was applied already.
            void dismiss() noexcept
            {
                notify_on_exit = false;
            }

            ~scoped_lock()
            {
                if (notify_on_exit)
                {
                    bbb.notify();
                }
                else
                {
                    bbb.mtx.unlock();
                }
            }
        };

        big_boot_barrier(parcelset::parcelport* pp_,
            parcelset::endpoints_type const& endpoints_,
            util::runtime_configuration const& ini_);

        ~big_boot_barrier() = default;

        parcelset::locality here() const
        {
            return bootstrap_agas;
        }
        parcelset::endpoints_type const& get_endpoints() const
        {
            return endpoints;
        }

        template <typename Action, typename... Args>
        void apply(std::uint32_t source_locality_id,
            std::uint32_t target_locality_id, parcelset::locality dest,
            Action act, Args&&... args);

        // same as apply, invokes the given handler once the message was sent
        template <typename Action, typename... Args>
        void apply_cb(std::uint32_t source_locality_id,
            std::uint32_t target_locality_id, parcelset::locality dest,
            parcelset::write_handler_type handler, Action act, Args&&... args);

        // same as apply_cb, for the response to a locality that registers
        // after the startup: a failure to send it is handled by the policy
        // of the parcel handler instead of being fatal
        template <typename Action, typename... Args>
        void apply_late(std::uint32_t source_locality_id,
            std::uint32_t target_locality_id, parcelset::locality const& dest,
            Action act, Args&&... args);

        void apply_notification(std::uint32_t source_locality_id,
            std::uint32_t target_locality_id, parcelset::locality const& dest,
            notification_header&& hdr);

        // Ask the locality that has sent the given registration to repeat it.
        void send_try_again(registration_header const& header);

        // Returns false if the given registration was added before.
        bool add_registration(std::uint64_t id);

        // Called if the root locality could not register this locality yet.
        void request_try_again();

        // Tell the locality that has sent the given registration that it is
        // refused, and why. It has been given the given id meanwhile.
        void send_refusal(registration_header const& header,
            std::uint32_t target_locality_id, std::string const& reason);

        // Sends the refusal again if the given registration was refused
        // before (its answer may have been lost), returns whether it was.
        bool repeat_refusal(registration_header const& header);

        // Remembers the answer built for a successful registration so that a
        // repetition of the registration can be answered again. Must be
        // called with mtx held.
        void remember_registration(std::uint64_t id,
            std::uint32_t target_locality_id,
            parcelset::locality const& dest,
            std::shared_ptr<notification_header> hdr);

        // Sends the answer to a successful registration again if it was sent
        // before (its answer may have been lost or was late), returns whether
        // it was. The stored answer is dropped when the locality is gone (see
        // forget_registration).
        bool repeat_registration(registration_header const& header);

        // Drops the stored answer of the given locality once it is gone.
        void forget_registration(std::uint32_t locality_id);

        // Whether a successful registration answer was applied already. Must
        // be called with mtx held.
        bool notification_is_accepted() const noexcept
        {
            return notification_accepted;
        }

        // Records that a successful registration answer was applied. Must be
        // called with mtx held.
        void mark_notification_accepted() noexcept
        {
            notification_accepted = true;
        }

        // Called if the root locality has refused to register this locality,
        // which stops then (see register_with_root).
        void refuse_registration(std::string const& reason);

        void wait_bootstrap();

        /// Wait for a hosted (non-bootstrap) locality to register itself with
        /// AGAS during startup.
        ///
        /// \param locality_name  Name of the locality being registered.
        /// \param primary_ns_ptr Address of the primary namespace component
        ///                       on the hosted locality.
        /// \param symbol_ns_ptr  Address of the symbol namespace component
        ///                       on the hosted locality.
        /// \param is_connecting  Controls the locality registration mode:
        ///                       true if the locality is joining as a
        ///                       connecting (not yet fully registered)
        ///                       locality, false for normal registration.
        void wait_hosted(std::string const& locality_name,
            naming::address::address_type const& primary_ns_ptr,
            naming::address::address_type const& symbol_ns_ptr,
            bool is_connecting);

        // Release all waiters in spin() after a startup failure.
        void abort();

        void add_locality_endpoints(std::uint32_t locality_id,
            parcelset::endpoints_type const& endpoints);
    };

    HPX_CXX_EXPORT HPX_EXPORT void create_big_boot_barrier(
        parcelset::parcelport* pp_, parcelset::endpoints_type const& endpoints_,
        util::runtime_configuration const& ini_);

    HPX_CXX_EXPORT HPX_EXPORT void destroy_big_boot_barrier();

    HPX_CXX_EXPORT HPX_EXPORT void abort_big_boot_barrier();

    HPX_CXX_EXPORT HPX_EXPORT big_boot_barrier& get_big_boot_barrier();
}    // namespace hpx::agas

#include <hpx/config/warnings_suffix.hpp>

#endif
