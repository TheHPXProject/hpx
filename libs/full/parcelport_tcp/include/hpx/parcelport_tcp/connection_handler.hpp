//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2014 Thomas Heller
//  Copyright (c) 2007 Richard D Guidry Jr
//  Copyright (c) 2011 Bryce Lelbach
//  Copyright (c) 2011 Katelyn Kufahl
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_TCP)
#include <hpx/modules/functional.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/parcelport_tcp/locality.hpp>
#include <hpx/parcelport_tcp/sender.hpp>

#if defined(WIN32) || defined(_WIN32) || defined(__WIN32__)
#include <winsock2.h>
#endif
#include <asio/ip/host_name.hpp>
#include <asio/ip/tcp.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <type_traits>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::parcelset {

    namespace policies::tcp {

        class receiver;
        class HPX_EXPORT connection_handler;
    }    // namespace policies::tcp

    template <>
    struct connection_handler_traits<policies::tcp::connection_handler>
    {
        using connection_type = policies::tcp::sender;
        using send_early_parcel = std::true_type;
        using do_background_work = std::false_type;
        using send_immediate_parcels = std::false_type;
        using is_connectionless = std::false_type;

        static constexpr char const* type() noexcept
        {
            return "tcp";
        }

        static constexpr char const* pool_name() noexcept
        {
            return "parcel-pool-tcp";
        }

        static constexpr char const* pool_name_postfix() noexcept
        {
            return "-tcp";
        }
    };

    namespace policies::tcp {

        parcelset::locality parcelport_address(
            util::runtime_configuration const& ini);

        class HPX_EXPORT connection_handler
          : public parcelport_impl<connection_handler>
        {
            using base_type = parcelport_impl<connection_handler>;

        public:
            static std::vector<std::string> runtime_configuration()
            {
                std::vector<std::string> lines;
                return lines;
            }

            connection_handler(util::runtime_configuration const& ini,
                threads::policies::callback_notifier const& notifier);

            ~connection_handler();

            // Start the handling of connections.
            bool do_run();

            // Stop the handling of connections.
            void do_stop();

            // Return the name of this locality
            std::string get_locality_name() const override
            {
                return ::asio::ip::host_name();
            }

            using connect_callback_type = hpx::move_only_function<void(
                std::shared_ptr<sender>, std::error_code)>;

            void async_create_connection(
                parcelset::locality const& l, connect_callback_type callback);

            std::shared_ptr<sender> create_connection(
                parcelset::locality const& l, error_code& ec);

            // Close outgoing sockets whose sends may be waiting for an ACK.
            void abort_outgoing_connections(std::error_code const& reason);

            parcelset::locality agas_locality(
                util::runtime_configuration const& ini) const override;

            parcelset::locality create_locality() const override;

        private:
            void start_accepting(::asio::io_context& io_service,
                ::asio::ip::tcp::endpoint const& ep, bool dual_stack);
            bool listen_on_all_interfaces(
                ::asio::io_context& io_service, locality const& here);

            bool on_io_thread() const;

            std::error_code connect_sequentially(::asio::ip::tcp::socket& s,
                locality const& loc, ::asio::io_context& io_service);
            std::error_code connect_to_all_addresses(::asio::ip::tcp::socket& s,
                locality const& loc, ::asio::io_context& io_service);
            std::error_code connect_in_parallel(::asio::ip::tcp::socket& s,
                std::vector<::asio::ip::tcp::endpoint> const& endpoints,
                ::asio::io_context& io_service,
                ::asio::ip::tcp::endpoint& connected,
                std::vector<::asio::ip::tcp::endpoint>& timed_out);

            std::optional<::asio::ip::tcp::endpoint> preferred_endpoint(
                locality const& loc) const;
            void set_preferred_endpoint(
                locality const& loc, ::asio::ip::tcp::endpoint const* ep);

            void handle_accept(std::error_code const& e,
                std::shared_ptr<receiver> receiver_conn);
            void handle_read_completion(std::error_code const& e,
                std::shared_ptr<receiver> const& receiver_conn);

            /// Acceptor used to listen for incoming connections.
            ::asio::ip::tcp::acceptor* acceptor_;

            /// The list of accepted connections
            mutable hpx::spinlock connections_mtx_;

            /// Set by do_stop under connections_mtx_: no connection is
            /// accepted any more, and the acceptor is closed
            bool stopping_ = false;
            struct async_connect_state;
            std::set<std::shared_ptr<async_connect_state>> connecting_;
            void track_outgoing(std::shared_ptr<sender> const& connection);

            using accepted_connections_set =
                std::set<std::shared_ptr<receiver>>;
            accepted_connections_set accepted_connections_;

            /// The threads of the I/O pool (set by do_run under
            /// connections_mtx_), see create_connection
            std::vector<std::thread::id> io_thread_ids_;

            /// The time limit (in milliseconds) of one attempt to connect to
            /// a locality with several addresses (hpx.parcel.tcp.
            /// connect_timeout), 0 leaves it to the operating system
            std::int64_t connect_time_limit_;

            /// For each locality with several addresses, the endpoint the
            /// last connection was made to: it is tried first next time
            mutable hpx::spinlock preferred_endpoints_mtx_;
            std::map<locality, ::asio::ip::tcp::endpoint> preferred_endpoints_;

            // Weak references keep shutdown able to cancel active writes and
            // acknowledgement reads without extending connection lifetimes.
            std::vector<std::weak_ptr<sender>> outgoing_connections_;

#if defined(HPX_HOLDON_TO_OUTGOING_CONNECTIONS)
            using write_connections_set = std::set<std::weak_ptr<sender>>;
            write_connections_set write_connections_;
#endif
        };
    }    // namespace policies::tcp
}    // namespace hpx::parcelset

#include <hpx/config/warnings_suffix.hpp>

#endif
