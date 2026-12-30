//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#include <hpx/modules/errors.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_configuration.hpp>

#include <hpx/supervision/supervision_api.hpp>
#include <hpx/supervision/supervision_manager.hpp>

#include <cstdint>
#include <exception>
#include <memory>
#include <optional>
#include <string>

namespace hpx::supervision {

    supervision_manager::supervision_manager(util::runtime_configuration const&)
      : server_(std::make_unique<server::supervision_manager>())
    {
    }

    void supervision_manager::register_server_instance(error_code& ec) const
    {
        if (!server_)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "hpx::supervision::supervision_manager::register_server_"
                "instance",
                "server is not registered");
            return;
        }

        // register root server
        auto const locality_id = agas::get_locality_id();
        std::string const str("locality#" + std::to_string(locality_id) + "/");
        server_->register_server_instance(str.c_str(), locality_id, ec);
    }

    void supervision_manager::unregister_server_instance(error_code& ec) const
    {
        if (!server_)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "hpx::supervision::supervision_manager::unregister_server_"
                "instance",
                "server is not registered");
            return;
        }

        server_->unregister_server_instance(ec);
    }

    publish_result supervision_manager::publish_event(
        hpx::id_type const& target, event const ev, std::uint64_t const epoch,
        hpx::error_code& ec) const
    {
        return publish_registry_event(target, ev, epoch, 0, ec);
    }

    publish_result supervision_manager::publish_registry_event(
        hpx::id_type const& target, event ev, std::uint64_t epoch,
        std::uint64_t reservation, hpx::error_code& ec) const
    {
        if (!server_)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "hpx::supervision::supervision_manager::publish_event",
                "server is not registered");
            return publish_result::already_terminal;
        }

        return hpx::detail::try_catch_exception_ptr(
            [&]() {
                auto const result = server_->publish_registry_event(
                    target, ev, epoch, reservation);
                if (&ec != &throws)
                    ec = make_success_code();
                return result;
            },
            [&](std::exception_ptr const& ep) {
                HPX_RETHROWS_IF(ec, ep,
                    "hpx::supervision::supervision_manager::publish_event");
                return publish_result::already_terminal;
            });
    }

    server::supervision_manager::tracked_publication
    supervision_manager::publish_event_tracked(hpx::id_type const& target,
        event const ev, std::uint64_t const epoch, hpx::error_code& ec,
        bool const overtake, std::uint64_t reservation,
        std::optional<std::uint64_t> probe_generation) const
    {
        using tracked_publication =
            server::supervision_manager::tracked_publication;

        if (!server_)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "hpx::supervision::supervision_manager::publish_event_tracked",
                "server is not registered");
            return {
                .result = publish_result::already_terminal, .delivered = {}};
        }

        return hpx::detail::try_catch_exception_ptr(
            [&]() {
                auto result = server_->publish_event_tracked(
                    target, ev, epoch, overtake, reservation, probe_generation);
                if (&ec != &throws)
                    ec = make_success_code();
                return result;
            },
            [&](std::exception_ptr const& ep) {
                HPX_RETHROWS_IF(ec, ep,
                    "hpx::supervision::supervision_manager::publish_event_"
                    "tracked");
                return tracked_publication{
                    .result = publish_result::already_terminal,
                    .delivered = {}};
            });
    }

    publish_result supervision_manager::publish_heartbeat(
        hpx::id_type const& target, event const ev, std::uint64_t const epoch,
        hpx::error_code& ec, std::uint64_t reservation) const
    {
        if (!server_)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "hpx::supervision::supervision_manager::publish_heartbeat",
                "server is not registered");
            return publish_result::already_terminal;
        }

        return hpx::detail::try_catch_exception_ptr(
            [&]() {
                auto const result =
                    server_->publish_heartbeat(target, ev, epoch, reservation);
                if (&ec != &throws)
                    ec = make_success_code();
                return result;
            },
            [&](std::exception_ptr const& ep) {
                HPX_RETHROWS_IF(ec, ep,
                    "hpx::supervision::supervision_manager::publish_heartbeat");
                return publish_result::already_terminal;
            });
    }

    publish_result supervision_manager::publish_event_no_notify(
        hpx::id_type const& target, event const ev, std::uint64_t const epoch,
        hpx::error_code& ec, std::uint64_t reservation) const
    {
        if (!server_)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "hpx::supervision::supervision_manager::publish_event_no_"
                "notify",
                "server is not registered");
            return publish_result::already_terminal;
        }

        return hpx::detail::try_catch_exception_ptr(
            [&]() {
                auto const result = server_->publish_event_no_notify(
                    target, ev, epoch, reservation);
                if (&ec != &throws)
                    ec = make_success_code();
                return result;
            },
            [&](std::exception_ptr const& ep) {
                HPX_RETHROWS_IF(ec, ep,
                    "hpx::supervision::supervision_manager::publish_event_no_"
                    "notify");
                return publish_result::already_terminal;
            });
    }

    lifecycle_state supervision_manager::query_state(
        hpx::id_type const& target, hpx::error_code& ec) const
    {
        if (!server_)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "hpx::supervision::supervision_manager::query_state",
                "server is not registered");
            return {};
        }

        return hpx::detail::try_catch_exception_ptr(
            [&]() {
                auto result = server_->query_state(target);
                if (&ec != &throws)
                    ec = make_success_code();
                return result;
            },
            [&](std::exception_ptr const& ep) {
                HPX_RETHROWS_IF(ec, ep,
                    "hpx::supervision::supervision_manager::query_state");
                return lifecycle_state{};
            });
    }

    hpx::id_type supervision_manager::register_observer(
        hpx::id_type const& target, hpx::id_type const& agent,
        std::uint64_t const epoch_filter, hpx::error_code& ec) const
    {
        if (!server_)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "hpx::supervision::supervision_manager::register_observer",
                "server is not registered");
            return hpx::invalid_id;
        }

        return hpx::detail::try_catch_exception_ptr(
            [&]() {
                auto result =
                    server_->register_observer(target, agent, epoch_filter);
                if (&ec != &throws)
                    ec = make_success_code();
                return result;
            },
            [&](std::exception_ptr const& ep) {
                HPX_RETHROWS_IF(ec, ep,
                    "hpx::supervision::supervision_manager::register_observer");
                return hpx::invalid_id;
            });
    }

    void supervision_manager::unregister_observer(
        hpx::id_type const& observer_handle, hpx::error_code& ec) const
    {
        if (!server_)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "hpx::supervision::supervision_manager::unregister_observer",
                "server is not registered");
            return;
        }

        hpx::detail::try_catch_exception_ptr(
            [&]() {
                server_->unregister_observer(observer_handle);
                if (&ec != &throws)
                    ec = make_success_code();
            },
            [&](std::exception_ptr const& ep) {
                HPX_RETHROWS_IF(ec, ep,
                    "hpx::supervision::supervision_manager::unregister_"
                    "observer");
            });
    }

    hpx::id_type supervision_manager::register_activity_observer(
        hpx::id_type const& agent, std::uint64_t const epoch_filter,
        hpx::error_code& ec) const
    {
        if (!server_)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "hpx::supervision::supervision_manager::"
                "register_activity_observer",
                "server is not registered");
            return hpx::invalid_id;
        }

        return hpx::detail::try_catch_exception_ptr(
            [&]() {
                auto result =
                    server_->register_activity_observer(agent, epoch_filter);
                if (&ec != &throws)
                    ec = make_success_code();
                return result;
            },
            [&](std::exception_ptr const& ep) {
                HPX_RETHROWS_IF(ec, ep,
                    "hpx::supervision::supervision_manager::"
                    "register_activity_observer");
                return hpx::invalid_id;
            });
    }

    void supervision_manager::unregister_activity_observer(
        hpx::id_type const& observer_handle, hpx::error_code& ec) const
    {
        if (!server_)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "hpx::supervision::supervision_manager::"
                "unregister_activity_observer",
                "server is not registered");
            return;
        }

        hpx::detail::try_catch_exception_ptr(
            [&]() {
                server_->unregister_activity_observer(observer_handle);
                if (&ec != &throws)
                    ec = make_success_code();
            },
            [&](std::exception_ptr const& ep) {
                HPX_RETHROWS_IF(ec, ep,
                    "hpx::supervision::supervision_manager::"
                    "unregister_activity_observer");
            });
    }

    void supervision_manager::remove_target(
        hpx::id_type const& target, hpx::error_code& ec) const
    {
        if (!server_)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "hpx::supervision::supervision_manager::remove_target",
                "server is not registered");
            return;
        }

        hpx::detail::try_catch_exception_ptr(
            [&]() {
                server_->remove_target(target);
                if (&ec != &throws)
                    ec = make_success_code();
            },
            [&](std::exception_ptr const& ep) {
                HPX_RETHROWS_IF(ec, ep,
                    "hpx::supervision::supervision_manager::remove_target");
            });
    }

    bool supervision_manager::commit_registry_target(hpx::id_type const& target,
        std::uint64_t reservation, std::uint64_t epoch) const
    {
        return server_->commit_registry_target(target, reservation, epoch);
    }

    bool supervision_manager::fail_exclusive_registry_target(
        hpx::id_type const& target, std::uint64_t reservation,
        std::uint64_t epoch) const
    {
        return server_->fail_exclusive_registry_target(
            target, reservation, epoch);
    }

    std::optional<lifecycle_state> supervision_manager::acquire_registry_target(
        hpx::id_type const& target, std::uint64_t& reservation) const
    {
        return server_->acquire_registry_target(target, reservation);
    }

    void supervision_manager::release_registry_target(
        hpx::id_type const& target, std::uint64_t reservation,
        bool preserve_record, hpx::error_code& ec) const
    {
        hpx::detail::try_catch_exception_ptr(
            [&]() {
                server_->release_registry_target(
                    target, reservation, preserve_record);
                if (&ec != &throws)
                    ec = make_success_code();
            },
            [&](std::exception_ptr const& ep) {
                HPX_RETHROWS_IF(ec, ep,
                    "hpx::supervision::supervision_manager::release_registry_"
                    "target");
            });
    }

    hpx::future<lifecycle_state> supervision_manager::await_terminal(
        hpx::id_type const& target, std::uint64_t const epoch,
        std::chrono::steady_clock::duration const timeout) const
    {
        if (!server_)
        {
            return hpx::make_exceptional_future<lifecycle_state>(
                HPX_GET_EXCEPTION(hpx::error::invalid_status,
                    "hpx::supervision::supervision_manager::await_terminal",
                    "server is not registered"));
        }

        return hpx::detail::try_catch_exception_ptr(
            [&]() { return server_->await_terminal(target, epoch, timeout); },
            [&](std::exception_ptr const& ep) {
                return hpx::make_exceptional_future<lifecycle_state>(ep);
            });
    }

    dispatch_outcome supervision_manager::check_admission(
        hpx::id_type const& target, std::uint64_t const epoch) const noexcept
    {
        if (!server_)
        {
            return dispatch_outcome::admitted;
        }

        return server_->check_admission(target, epoch);
    }

    void supervision_manager::tidy(hpx::error_code& ec) const
    {
        if (!server_)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "hpx::supervision::supervision_manager::tidy",
                "server is not registered");
            return;
        }

        hpx::detail::try_catch_exception_ptr(
            [&]() {
                server_->tidy();
                if (&ec != &throws)
                    ec = make_success_code();
            },
            [&](std::exception_ptr const& ep) {
                HPX_RETHROWS_IF(
                    ec, ep, "hpx::supervision::supervision_manager::tidy");
            });
    }

    void supervision_manager::cancel_all_waiters(hpx::error_code& ec) const
    {
        if (!server_)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "hpx::supervision::supervision_manager::cancel_all_waiters",
                "server is not registered");
            return;
        }

        hpx::detail::try_catch_exception_ptr(
            [&]() {
                server_->cancel_all_waiters();
                if (&ec != &throws)
                    ec = make_success_code();
            },
            [&](std::exception_ptr const& ep) {
                HPX_RETHROWS_IF(ec, ep,
                    "hpx::supervision::supervision_manager::cancel_all_"
                    "waiters");
            });
    }

    void supervision_manager::start_shutdown(bool const removed) const noexcept
    {
        if (server_)
        {
            server_->start_shutdown(removed);
        }
    }

    bool supervision_manager::is_shutting_down() const noexcept
    {
        // Without a server there is nothing left to supervise.
        return !server_ || server_->is_shutting_down();
    }

    bool supervision_manager::was_removed() const noexcept
    {
        return server_ && server_->was_removed();
    }

    void supervision_manager::refuse_new_observers(
        bool const refuse, hpx::error_code& ec) const
    {
        if (!server_)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "hpx::supervision::supervision_manager::refuse_new_observers",
                "server is not registered");
            return;
        }

        server_->refuse_new_observers(refuse);
        if (&ec != &throws)
            ec = make_success_code();
    }

    ///////////////////////////////////////////////////////////////////////////
    naming::gid_type supervision_manager::get_service_instance(
        std::uint32_t const service_locality_id)
    {
        constexpr naming::gid_type service(
            supervision::detail::supervision_manager_msb,
            supervision::detail::supervision_manager_lsb);
        return naming::replace_locality_id(service, service_locality_id);
    }

    naming::gid_type supervision_manager::get_service_instance(
        naming::gid_type const& dest, error_code& ec)
    {
        std::uint32_t const service_locality_id =
            naming::get_locality_id_from_gid(dest);
        if (service_locality_id == naming::invalid_locality_id)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "supervision_manager::get_service_instance",
                "can't retrieve a valid locality id from global address "
                "({1}): ",
                dest);
            return naming::gid_type();
        }
        return get_service_instance(service_locality_id);
    }
}    // namespace hpx::supervision
