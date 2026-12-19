//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2007 Richard D Guidry Jr
//  Copyright (c) 2011 Bryce Lelbach
//  Copyright (c) 2011 Katelyn Kufahl
//  Copyright (c) 2011-2014 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_TCP)
#include <hpx/assert.hpp>
#include <hpx/modules/asio.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/util.hpp>

#include <hpx/asio/asio_util.hpp>

#include <hpx/parcelport_tcp/connection_handler.hpp>
#include <hpx/parcelport_tcp/locality.hpp>
#include <hpx/parcelport_tcp/receiver.hpp>
#include <hpx/parcelport_tcp/sender.hpp>

#include <asio/error.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/tcp.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>

namespace hpx::parcelset::policies::tcp {

    namespace {

        // A refused connect: nothing listens on the destination's port
        // anymore. A locality's parcelport accepts connections until its
        // runtime stops, so the process is gone, as it is when an established
        // connection is reset or closed by the peer (see
        // sender::report_lost_peer()). This is reported as a lost locality
        // whether node faults are tolerated or not.
        bool is_peer_gone_error(std::error_code const& ec)
        {
            return ec ==
                ::asio::error::make_error_code(
                    ::asio::error::connection_refused);
        }

        // The errors a connect fails with if the destination's host can't be
        // reached at all. A connect that times out belongs here as well: the
        // host didn't answer any of the kernel's connection requests. That's
        // what a crashed or powered off node looks like, but also a live one
        // behind a network that is down for a while, so these errors say
        // nothing about the process at the destination. They are reported as
        // a lost locality only if node faults are tolerated.
        bool is_peer_unreachable_error(std::error_code const& ec)
        {
            using ::asio::error::make_error_code;
            return ec == make_error_code(::asio::error::host_unreachable) ||
                ec == make_error_code(::asio::error::network_unreachable) ||
                ec == make_error_code(::asio::error::timed_out);
        }
    }    // namespace

    parcelset::locality parcelport_address(
        util::runtime_configuration const& ini)
    {
        // load all components as described in the configuration information
        if (ini.has_section("hpx.parcel"))
        {
            util::section const* sec = ini.get_section("hpx.parcel");
            if (nullptr != sec)
            {
                return parcelset::locality(
                    locality(sec->get_entry("address", HPX_INITIAL_IP_ADDRESS),
                        hpx::util::get_entry_as<std::uint16_t>(
                            *sec, "port", HPX_INITIAL_IP_PORT)));
            }
        }

        return parcelset::locality(
            locality(HPX_INITIAL_IP_ADDRESS, HPX_INITIAL_IP_PORT));
    }

    connection_handler::connection_handler(
        util::runtime_configuration const& ini,
        threads::policies::callback_notifier const& notifier)
      : base_type(ini, parcelport_address(ini), notifier)
      , acceptor_(nullptr)
    {
        if (here_.type() != std::string("tcp"))
        {
            HPX_THROW_EXCEPTION(hpx::error::network_error,
                "tcp::parcelport::parcelport",
                "this parcelport was instantiated to represent an unexpected "
                "locality type: {}",
                here_.type());
        }
    }

    connection_handler::~connection_handler()
    {
        HPX_ASSERT(acceptor_ == nullptr);
        delete acceptor_;    // silence overeager security reports
    }

    bool connection_handler::do_run()
    {
        using ::asio::ip::tcp;
        ::asio::io_context& io_service = io_service_pool_.get_io_service();
        if (nullptr == acceptor_)
            acceptor_ = new tcp::acceptor(io_service);

        {
            std::lock_guard<hpx::spinlock> l(connections_mtx_);
            stopping_ = false;
        }

        // initialize network
        std::size_t tried = 0;
        exception_list errors;
        util::detail::endpoint_iterator_type const end = util::accept_end();
        for (util::detail::endpoint_iterator_type it =
                 util::accept_begin(here_.get<locality>(), io_service);
            it != end; ++it, ++tried)
        {
            try
            {
                auto receiver_conn = std::make_shared<receiver>(
                    io_service, get_max_inbound_message_size(), *this);

                tcp::endpoint ep = *it;
                acceptor_->open(ep.protocol());
                acceptor_->set_option(tcp::acceptor::reuse_address(true));
                acceptor_->bind(ep);
                acceptor_->listen();

                // Advertise the port that was bound, not the one that was
                // asked for. They differ when the configuration says port 0,
                // which hands the choice to the operating system; without this
                // nothing learns which port it picked and no peer can connect.
                //
                // Only the port is taken. The bound address may be a wildcard
                // that is reachable from nowhere, so the configured one stays.
                // One acceptor serves the whole loop, so at most one bind
                // succeeds and there is exactly one port to report. Reading it
                // back is done before the first async_accept, and without
                // throwing: a bound socket that cannot be queried is still
                // usable.
                std::error_code local_ec;
                if (tcp::endpoint const bound =
                        acceptor_->local_endpoint(local_ec);
                    !local_ec && bound.port() != here_.get<locality>().port())
                {
                    here_ = parcelset::locality(locality(
                        here_.get<locality>().address(), bound.port()));
                }
                else if (local_ec)
                {
                    // Keeping the configured port is the safe course, but if
                    // that port was 0 this locality is now unreachable and the
                    // reason would otherwise be invisible.
                    LPT_(warning).format(
                        "tcp::parcelport::run: bound {} but could not read the "
                        "endpoint back, keeping the configured one: {}",
                        ep, local_ec.message());
                }

                acceptor_->async_accept(receiver_conn->socket(),
                    hpx::bind(&connection_handler::handle_accept, this,
                        placeholders::_1, receiver_conn));
            }
            catch (std::system_error const&)
            {
                errors.add(std::current_exception());
                continue;
            }
        }

        if (errors.size() == tried)
        {
            // all attempts failed
            HPX_THROW_EXCEPTION(hpx::error::network_error,
                "tcp::parcelport::run", errors.get_message());
        }
        return true;
    }

    void connection_handler::do_stop()
    {
        // Stop accepting first: handle_accept looks at stopping_ under
        // connections_mtx_ before it keeps a connection or uses the acceptor,
        // so no connection is added after the swap below and the acceptor can
        // be closed and deleted here.
        accepted_connections_set connections;
        {
            std::lock_guard<hpx::spinlock> l(connections_mtx_);
            stopping_ = true;
            connections.swap(accepted_connections_);
#if defined(HPX_HOLDON_TO_OUTGOING_CONNECTIONS)
            write_connections_.clear();
#endif
            if (acceptor_ != nullptr)
            {
                std::error_code ec;
                // NOLINTNEXTLINE(bugprone-unused-return-value)
                acceptor_->close(ec);
                delete acceptor_;
                acceptor_ = nullptr;
            }
        }

        // Cancel all pending read operations and close those sockets without
        // holding connections_mtx_: receiver::shutdown waits for the aborted
        // read to finish, and that read's completion handler
        // (handle_read_completion) acquires connections_mtx_.
        for (std::shared_ptr<receiver> const& c : connections)
        {
            c->shutdown();
        }
    }

    std::shared_ptr<sender> connection_handler::create_connection(
        parcelset::locality const& l, error_code& ec)
    {
        ::asio::io_context& io_service = io_service_pool_.get_io_service();

        // The parcel gets serialized inside the connection constructor, no
        // need to keep the original parcel alive after this call returned.
        auto sender_connection = std::make_shared<sender>(io_service, l, this);

        // Connect to the target locality, retry if needed
        std::error_code error = ::asio::error::try_again;
        for (std::size_t i = 0; i < HPX_MAX_NETWORK_RETRIES; ++i)
        {
            // The acceptor is only nullptr when the parcelport has been stopped.
            // An exit here, avoids hangs when late parcels are in flight (those are
            // mainly decref requests).
            if (acceptor_ == nullptr)
            {
                return std::shared_ptr<sender>();
            }
            try
            {
                util::detail::endpoint_iterator_type end = util::connect_end();
                for (util::detail::endpoint_iterator_type it =
                         util::connect_begin(l.get<locality>(), io_service);
                    it != end; ++it)
                {
                    ::asio::ip::tcp::socket& s = sender_connection->socket();
                    s.close();
                    util::open_socket_for_connect(s, *it, error);
                    if (error)
                        continue;
                    // NOLINTNEXTLINE(bugprone-unused-return-value)
                    s.connect(*it, error);
                    if (!error)
                        break;
                }
                if (!error)
                    break;

                // wait for a really short amount of time
                if (hpx::threads::get_self_ptr())
                {
                    this_thread::suspend(
                        hpx::threads::thread_schedule_state::pending,
                        "connection_handler(tcp)::create_connection");
                }
                else
                {
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(HPX_NETWORK_RETRIES_SLEEP));
                }
            }
            catch (std::system_error const& e)
            {
                sender_connection->socket().close();
                sender_connection.reset();

                HPX_THROWS_IF(ec, hpx::error::network_error,
                    "tcp::connection_handler::get_connection", e.what());
                return sender_connection;    //-V614
            }
        }

        if (error)
        {
            sender_connection->socket().close();
            sender_connection.reset();

            // Report the failed connect even if node faults are tolerated.
            // This doesn't end the program: the caller passes its own
            // error_code, so nothing is thrown, and it completes the parcels
            // queued for this destination with that error. Without it, the
            // caller would take the missing connection for a full cache and
            // keep those parcels queued for good.
            //
            // If the destination is gone, report it as such:
            // locality_was_disconnected is the error all of HPX uses for a
            // lost locality (see hpx::parcelset::is_locality_lost_error()),
            // and the writes report a peer that went away in the same way
            // (see sender::report_lost_peer()). A refused connect used to be
            // reported like this only if node faults are tolerated, and code
            // above the parcel layer got a network_error otherwise, which it
            // couldn't tell from other failures (e.g. the observers of
            // supervision, whose locality was killed, made the publisher look
            // as if it had failed).
            //
            // A host that can't be reached is reported as gone only if node
            // faults are tolerated, as before: the locality may still be
            // alive, and the code that drops a lost locality's work (e.g. the
            // shutdown of the runtime, which proceeds without a lost
            // locality, or the credits AGAS sends back) must not drop that of
            // a live one if node faults are not tolerated.
            //
            // Whether the error ends the program is still decided by the
            // write handler (see default_parcel_write_handler()). 'error' is
            // the error the last connect attempt failed with.
            hpx::error const errcode = is_peer_gone_error(error) ||
                    (tolerate_node_faults() &&
                        is_peer_unreachable_error(error)) ?
                hpx::error::locality_was_disconnected :
                hpx::error::network_error;

            HPX_THROWS_IF(ec, errcode,
                "tcp::connection_handler::get_connection",
                "{} (while trying to connect to: {})", error.message(), l);
            return sender_connection;
        }

        // make sure the Nagle algorithm is disabled for this socket,
        // disable lingering on close; the peer may have reset the connection
        // already (setting an option then fails on macOS), so don't throw: the
        // first write reports that
        // NOLINTBEGIN(bugprone-unused-return-value)
        ::asio::ip::tcp::socket& s = sender_connection->socket();
        std::error_code option_ec;
        s.set_option(::asio::ip::tcp::no_delay(true), option_ec);
        s.set_option(::asio::socket_base::linger(true, 0), option_ec);
        // NOLINTEND(bugprone-unused-return-value)

#if defined(HPX_HOLDON_TO_OUTGOING_CONNECTIONS)
        {
            std::lock_guard<hpx::spinlock> lock(connections_mtx_);
            write_connections_.insert(sender_connection);
        }
#endif
#if defined(HPX_DEBUG)
        HPX_ASSERT(l == sender_connection->destination());

        // The peer may have reset the connection already (a locality that
        // exits or is disconnected): the first write reports that, so skip
        // the check instead of throwing.
        std::error_code endpoint_ec;
        ::asio::ip::tcp::endpoint const remote = s.remote_endpoint(endpoint_ec);
        if (!endpoint_ec)
        {
            HPX_ASSERT(
                hpx::util::cleanup_ip_address(l.get<locality>().address()) ==
                hpx::util::cleanup_ip_address(remote.address().to_string()));
            HPX_ASSERT(l.get<locality>().port() == remote.port());
        }
#endif

        if (&ec != &throws)
            ec = make_success_code();

        return sender_connection;
    }

    parcelset::locality connection_handler::agas_locality(
        util::runtime_configuration const& ini) const
    {
        // load all components as described in the configuration information
        if (ini.has_section("hpx.agas"))
        {
            util::section const* sec = ini.get_section("hpx.agas");
            if (nullptr != sec)
            {
                return parcelset::locality(
                    locality(sec->get_entry("address", HPX_INITIAL_IP_ADDRESS),
                        hpx::util::get_entry_as<std::uint16_t>(
                            *sec, "port", HPX_INITIAL_IP_PORT)));
            }
        }

        return parcelset::locality(
            locality(HPX_INITIAL_IP_ADDRESS, HPX_INITIAL_IP_PORT));
    }

    parcelset::locality connection_handler::create_locality() const
    {
        return parcelset::locality(locality());
    }

    // accepted new incoming connection
    void connection_handler::handle_accept(
        std::error_code const& e, std::shared_ptr<receiver> receiver_conn)
    {
        if (!e)
        {
            // handle this incoming connection
            std::shared_ptr<receiver> c(receiver_conn);

            bool stopping = false;
            {
                // keep track of all accepted connections, and accept the next
                // one, unless do_stop has begun (it closes the acceptor and
                // shuts down the connections it found under this lock)
                std::lock_guard<hpx::spinlock> l(connections_mtx_);
                stopping = stopping_;
                if (!stopping)
                {
                    ::asio::io_context& io_service =
                        io_service_pool_.get_io_service();
                    receiver_conn.reset(new receiver(
                        io_service, get_max_inbound_message_size(), *this));
                    acceptor_->async_accept(receiver_conn->socket(),
                        hpx::bind(&connection_handler::handle_accept, this,
                            placeholders::_1, receiver_conn));

                    accepted_connections_.insert(c);
                }
            }

            if (stopping)
            {
                // accepted after do_stop took the connections: nothing is
                // read from it yet, so this only closes the socket
                c->shutdown();
                return;
            }

            // disable Nagle algorithm, disable lingering on close; do_stop may
            // have closed the socket since it was kept above, so don't throw
            // NOLINTBEGIN(bugprone-unused-return-value)
            ::asio::ip::tcp::socket& s = c->socket();
            std::error_code ec;
            s.set_option(::asio::ip::tcp::no_delay(true), ec);
            s.set_option(::asio::socket_base::linger(true, 0), ec);
            // NOLINTEND(bugprone-unused-return-value)

            // now accept the incoming connection by starting to read from the
            // socket; a closed socket is reported to handle_read_completion
            c->async_read(hpx::bind(&connection_handler::handle_read_completion,
                this, placeholders::_1, c));
        }
        else
        {
            // remove this connection from the list of known connections
            std::lock_guard<hpx::spinlock> l(connections_mtx_);
            accepted_connections_.erase(receiver_conn);
        }
    }

    // Handle completion of a read operation.
    void connection_handler::handle_read_completion(std::error_code const& e,
        std::shared_ptr<receiver> const& receiver_conn)
    {
        if (!e)
        {
            return;
        }

        if (e != ::asio::error::operation_aborted && e != asio::error::eof)
        {
            LPT_(error).format(
                "handle read operation completion: error: {}", e.message());
        }

        {
            // remove this connection from the list of known connections
            std::lock_guard<hpx::spinlock> l(connections_mtx_);
            accepted_connections_.erase(receiver_conn);
        }
    }
}    // namespace hpx::parcelset::policies::tcp

#endif
