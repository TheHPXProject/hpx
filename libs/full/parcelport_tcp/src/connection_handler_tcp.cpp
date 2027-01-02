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
#include <hpx/modules/futures.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/util.hpp>

#include <hpx/asio/asio_util.hpp>

#include <hpx/parcelport_tcp/connection_handler.hpp>
#include <hpx/parcelport_tcp/locality.hpp>
#include <hpx/parcelport_tcp/receiver.hpp>
#include <hpx/parcelport_tcp/sender.hpp>

#include <asio/bind_executor.hpp>
#include <asio/connect.hpp>
#include <asio/error.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/host_name.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/ip/v6_only.hpp>
#include <asio/post.hpp>
#include <asio/steady_timer.hpp>
#include <asio/strand.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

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

        // Decides when to stop retrying a refused connect. The many retries
        // (HPX_MAX_NETWORK_RETRIES) are meant for the startup, where a
        // locality may try to reach the AGAS service before that accepts
        // connections. Those connects are made before the thread manager
        // runs (see runtime_distributed::initialize_agas).
        //
        // Once it runs, a locality is known to others only after it started
        // to accept connections, a refused connect means that it is gone. It
        // is still retried for a short time: some systems refuse connects as
        // well while the queue of not yet accepted connections is full. More
        // retries only do harm. Each one takes a turn of the calling HPX
        // thread, which may be the one doing the background work of the only
        // worker thread: 1000 of them could keep that from doing anything
        // else for minutes, e.g. from shutting down.
        //
        // This holds for connects made on I/O threads as well, which aren't
        // HPX threads: a continuation that runs on one when a send failed may
        // send again to a locality that is gone. There each retry sleeps, and
        // the I/O thread would serve nothing else for up to
        // HPX_MAX_NETWORK_RETRIES * HPX_NETWORK_RETRIES_SLEEP ms, while the
        // connection's cache slot stays reserved and the threads clearing
        // the cache for the lost locality keep trying again.
        class refused_connect_retries
        {
        public:
            // Returns whether to give up after the connect that failed with ec
            bool exhausted(std::error_code const& ec)
            {
                if (!is_peer_gone_error(ec) ||
                    !threads::threadmanager_is_at_least(hpx::state::running))
                {
                    return false;
                }

                // The time alone isn't enough: on a busy system, it may have
                // passed after very few attempts.
                return ++refused_ >= min_attempts &&
                    std::chrono::steady_clock::now() - start_ >= max_time;
            }

        private:
            static constexpr std::size_t min_attempts = 5;
            static constexpr std::chrono::milliseconds max_time{500};

            std::chrono::steady_clock::time_point const start_ =
                std::chrono::steady_clock::now();
            std::size_t refused_ = 0;
        };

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

        // How the error is chosen that is reported for a destination that
        // has several addresses, all of which failed. Whether the destination
        // counts as gone is decided by the error that is reported, so:
        //   - an address that can't be reached ranks highest: the locality
        //     may still be alive behind it, so a refused connect at another
        //     address must not make it count as gone (only with fault
        //     tolerance, see is_peer_unreachable_error());
        //   - then a refused connect: reported only if no address stayed
        //     silent, i.e. every address that could be tried refused, which
        //     says that the locality is gone (see is_peer_gone_error());
        //   - then anything else (an error of this host, for instance an
        //     address family it doesn't support), so an address that can't
        //     be tried at all doesn't hide what the others said.
        // The errors of all addresses are logged (see connect_in_parallel()).
        int error_rank(std::error_code const& ec)
        {
            if (is_peer_unreachable_error(ec))
                return 2;
            return is_peer_gone_error(ec) ? 1 : 0;
        }

        ///////////////////////////////////////////////////////////////////////
        // One attempt to connect to a destination that has several endpoints
        // (the resolved addresses of a locality that is reachable on several
        // networks).
        //
        // A socket is opened for each endpoint and all of them are connected
        // at the same time with async_connect. The first one to succeed wins,
        // the others are closed. A timer limits the whole attempt: when it
        // expires, all sockets still connecting are closed, and those
        // endpoints are reported as timed out. This way an address that
        // isn't reachable from here (a network this host isn't attached to,
        // whose packets are dropped silently) costs nothing if another
        // address answers, and at most the time limit if none does.
        //
        // Everything happens on the I/O thread(s) of the given io_context:
        // the attempt is started by a handler posted to it, and the socket
        // and timer handlers run there. The thread that waits for the
        // outcome (an HPX thread, which suspends meanwhile, or the main
        // thread during startup) waits on the future returned by start().
        // All state is protected by mtx_, so it doesn't matter if more than
        // one thread runs the io_context.
        class parallel_connect
          : public std::enable_shared_from_this<parallel_connect>
        {
        public:
            parallel_connect(::asio::io_context& io,
                std::vector<::asio::ip::tcp::endpoint> endpoints,
                std::chrono::milliseconds time_limit)
              : io_(io)
              , endpoints_(HPX_MOVE(endpoints))
              , errors_(endpoints_.size(), ::asio::error::try_again)
              , pending_(endpoints_.size())
              , time_limit_(time_limit)
              , timer_(io)
            {
                sockets_.reserve(endpoints_.size());
                for (std::size_t i = 0; i != endpoints_.size(); ++i)
                {
                    sockets_.emplace_back(io);
                }
            }

            // Start connecting, the returned future becomes ready once the
            // attempt is over (one socket is connected, or all failed).
            hpx::future<void> start()
            {
                hpx::future<void> f = done_.get_future();
                ::asio::post(
                    io_, [self = shared_from_this()]() { self->initiate(); });
                return f;
            }

            void start(hpx::move_only_function<void()> completed)
            {
                completed_ = HPX_MOVE(completed);
                ::asio::post(
                    io_, [self = shared_from_this()]() { self->initiate(); });
            }

            // Give up waiting for an attempt whose handlers don't run (its
            // io_context was stopped): the sockets are closed once the
            // io_context runs again or is destroyed, which destroys the
            // handlers that keep this object alive.
            void abandon()
            {
                std::lock_guard<std::mutex> l(mtx_);
                abandoned_ = true;
            }

            void cancel()
            {
                std::lock_guard<std::mutex> l(mtx_);
                abandoned_ = true;
                close_all_but(endpoints_.size());
                timer_.cancel();
            }

            // The index of the endpoint that was connected to, if any
            std::optional<std::size_t> winner() const
            {
                std::lock_guard<std::mutex> l(mtx_);
                return winner_;
            }

            // The connected socket, call only if winner() returned one and
            // the future returned by start() is ready
            ::asio::ip::tcp::socket take_socket()
            {
                std::lock_guard<std::mutex> l(mtx_);
                HPX_ASSERT(winner_.has_value());
                return HPX_MOVE(sockets_[*winner_]);
            }

            std::vector<::asio::ip::tcp::endpoint> const& endpoints()
                const noexcept
            {
                return endpoints_;
            }

            // the error each endpoint failed with
            std::vector<std::error_code> errors() const
            {
                std::lock_guard<std::mutex> l(mtx_);
                return errors_;
            }

        private:
            void initiate()
            {
                std::unique_lock<std::mutex> l(mtx_);

                if (abandoned_)
                {
                    l.unlock();
                    finish();
                    return;
                }

                for (std::size_t i = 0; i != endpoints_.size(); ++i)
                {
                    std::error_code ec;
                    util::open_socket_for_connect(
                        sockets_[i], endpoints_[i], ec);
                    if (ec)
                    {
                        // this endpoint can't be tried at all (for instance,
                        // an IPv6 address on a host without IPv6)
                        errors_[i] = ec;
                        --pending_;
                        continue;
                    }

                    sockets_[i].async_connect(endpoints_[i],
                        [self = shared_from_this(), i](
                            std::error_code const& ec) {
                            self->handle_connect(i, ec);
                        });
                }

                if (pending_ == 0)
                {
                    // no socket could be opened, nothing to wait for
                    l.unlock();
                    finish();
                    return;
                }

                // a time limit of zero leaves it to the operating system
                if (time_limit_.count() != 0)
                {
                    timer_.expires_after(time_limit_);
                    timer_.async_wait(
                        [self = shared_from_this()](std::error_code const& ec) {
                            self->handle_timeout(ec);
                        });
                }
            }

            void handle_connect(std::size_t i, std::error_code const& ec)
            {
                std::unique_lock<std::mutex> l(mtx_);

                if (!ec && !winner_ && !abandoned_)
                {
                    // the first successful connect: close all others (their
                    // handlers are called with operation_aborted) and stop
                    // the timer
                    winner_ = i;
                    errors_[i] = std::error_code();
                    close_all_but(i);
                    timer_.cancel();
                }
                else if (!ec)
                {
                    // Connected as well, but too late: this one completed
                    // before it could be closed, or nobody waits anymore.
                    std::error_code close_ec;
                    // NOLINTNEXTLINE(bugprone-unused-return-value)
                    sockets_[i].close(close_ec);
                    errors_[i] = ::asio::error::operation_aborted;
                }
                else if (timed_out_ && ec == ::asio::error::operation_aborted)
                {
                    // closed when the time limit expired
                    errors_[i] = ::asio::error::timed_out;
                }
                else
                {
                    errors_[i] = ec;
                }

                if (--pending_ == 0)
                {
                    timer_.cancel();
                    l.unlock();
                    finish();
                }
            }

            void finish()
            {
                if (completed_)
                {
                    auto completed = HPX_MOVE(completed_);
                    completed();
                }
                else
                {
                    done_.set_value();
                }
            }

            void handle_timeout(std::error_code const& ec)
            {
                // cancelled: one socket is connected, or all failed
                if (ec)
                    return;

                std::lock_guard<std::mutex> l(mtx_);
                if (winner_ || pending_ == 0)
                    return;

                // Nothing connected within the time limit. Closing the
                // sockets makes their pending connects complete with
                // operation_aborted, handle_connect reports them as timed out.
                timed_out_ = true;
                close_all_but(endpoints_.size());
            }

            void close_all_but(std::size_t keep)
            {
                for (std::size_t j = 0; j != sockets_.size(); ++j)
                {
                    if (j != keep && sockets_[j].is_open())
                    {
                        std::error_code close_ec;
                        // NOLINTNEXTLINE(bugprone-unused-return-value)
                        sockets_[j].close(close_ec);
                    }
                }
            }

            mutable std::mutex mtx_;
            ::asio::io_context& io_;
            std::vector<::asio::ip::tcp::endpoint> const endpoints_;
            std::vector<::asio::ip::tcp::socket> sockets_;
            std::vector<std::error_code> errors_;
            std::size_t pending_;    // connects not completed yet
            std::optional<std::size_t> winner_;
            bool timed_out_ = false;
            bool abandoned_ = false;
            std::chrono::milliseconds const time_limit_;
            ::asio::steady_timer timer_;
            hpx::promise<void> done_;
            hpx::move_only_function<void()> completed_;
        };

        // Resolve all addresses of a locality. An address that can't be
        // resolved is skipped (it may be the name of a host on a network that
        // isn't known here), only if none can be resolved this is an error.
        // Endpoints are kept in the order of the addresses, duplicates (two
        // names of the same address) are dropped.
        std::vector<::asio::ip::tcp::endpoint> resolve_endpoints(
            locality const& loc, ::asio::io_context& io_service)
        {
            std::vector<::asio::ip::tcp::endpoint> endpoints;
            exception_list errors;

            util::detail::endpoint_iterator_type const end =
                util::connect_end();
            for (std::string const& address : loc.addresses())
            {
                try
                {
                    for (util::detail::endpoint_iterator_type it =
                             util::connect_begin(
                                 address, loc.port(), io_service);
                        it != end; ++it)
                    {
                        ::asio::ip::tcp::endpoint const ep = *it;
                        if (std::find(endpoints.begin(), endpoints.end(), ep) ==
                            endpoints.end())
                        {
                            endpoints.push_back(ep);
                        }
                    }
                }
                catch (hpx::exception const&)
                {
                    errors.add(std::current_exception());
                }
            }

            if (endpoints.empty())
            {
                HPX_THROW_EXCEPTION(hpx::error::network_error,
                    "tcp::connection_handler::create_connection",
                    "{} (while trying to resolve: {})", errors.get_message(),
                    loc);
            }
            return endpoints;
        }

        // Wait for an attempt to be over. Waits at most a little longer than
        // the time limit of the attempt: its handlers don't run if the
        // io_context was stopped (a parcelport that is stopped without
        // waiting for the sends in progress).
        bool wait_for_attempt(parallel_connect& attempt, hpx::future<void>& f,
            std::chrono::milliseconds time_limit)
        {
            if (time_limit.count() == 0)
            {
                f.wait();
                return true;
            }

            if (f.wait_for(time_limit + std::chrono::seconds(5)) !=
                hpx::future_status::ready)
            {
                attempt.abandon();
                return false;
            }
            return true;
        }

    }    // namespace

    struct connection_handler::async_connect_state
      : std::enable_shared_from_this<async_connect_state>
    {
        using tcp = ::asio::ip::tcp;
        using callback_type = connection_handler::connect_callback_type;

        async_connect_state(connection_handler& owner,
            ::asio::io_context& io_service, std::shared_ptr<sender> connection,
            locality const& loc, std::chrono::milliseconds timeout,
            callback_type callback)
          : owner_(owner)
          , loc_(loc)
          , io_service_(io_service)
          , connection_(HPX_MOVE(connection))
          , resolver_(io_service)
          , strand_(io_service.get_executor())
          , retry_timer_(io_service)
          , addresses_(loc.addresses())
          , port_(std::to_string(loc.port()))
          , preferred_(loc.addresses().size() > 1 ?
                    owner.preferred_endpoint(loc) :
                    std::nullopt)
          , timeout_(timeout)
          , callback_(HPX_MOVE(callback))
        {
        }

        void start()
        {
            auto self = shared_from_this();
            ::asio::post(strand_, [self] { self->resolve_next(); });
        }

        void cancel()
        {
            ::asio::post(strand_, [self = shared_from_this()] {
                if (self->finished_)
                    return;
                self->retry_timer_.cancel();
                if (self->attempt_)
                    self->attempt_->cancel();
                self->complete(::asio::error::operation_aborted);
            });
        }

        void resolve_next()
        {
            if (finished_)
                return;
            if (next_address_ == addresses_.size())
            {
                if (endpoints_.empty())
                {
                    complete(last_error_);
                }
                else
                {
                    // DNS resolution is outside the refused-connect window.
                    retries_.emplace();
                    connect();
                }
                return;
            }

            std::string address = addresses_[next_address_++];
            if (address.empty())
            {
                address = ::asio::ip::host_name();
            }
            auto self = shared_from_this();
            resolver_.async_resolve(address, port_,
                ::asio::bind_executor(strand_,
                    [self](std::error_code const& ec,
                        tcp::resolver::results_type results) {
                        if (self->finished_)
                        {
                            return;
                        }
                        if (ec)
                        {
                            self->last_error_ = ec;
                        }
                        else
                        {
                            for (auto const& result : results)
                            {
                                tcp::endpoint const ep = result.endpoint();
                                if (std::find(self->endpoints_.begin(),
                                        self->endpoints_.end(),
                                        ep) == self->endpoints_.end())
                                {
                                    self->endpoints_.push_back(ep);
                                }
                            }
                        }
                        self->resolve_next();
                    }));
        }

        bool stopping() const
        {
            std::lock_guard<hpx::spinlock> lock(owner_.connections_mtx_);
            return owner_.stopping_ ||
                owner_.aborting_flush_.load(std::memory_order_acquire);
        }

        void connect()
        {
            if (finished_)
                return;

            if (stopping())
            {
                complete(::asio::error::operation_aborted);
                return;
            }

            // A single advertised address can resolve to several endpoints.
            // Try these in resolver order as the synchronous path does.
            bool const sequential = addresses_.size() == 1;
            std::vector<tcp::endpoint> targets;
            if (sequential)
                targets.push_back(endpoints_[next_endpoint_]);
            else if (preferred_)
                targets.push_back(*preferred_);
            else
                targets = endpoints_;
            attempt_ = std::make_shared<parallel_connect>(io_service_,
                HPX_MOVE(targets),
                sequential ? std::chrono::milliseconds(0) : timeout_);
            auto self = shared_from_this();
            attempt_->start([self] {
                ::asio::post(
                    self->strand_, [self] { self->complete_attempt(); });
            });
        }

        void complete_attempt()
        {
            auto attempt = HPX_MOVE(attempt_);
            if (finished_)
            {
                return;
            }

            if (stopping())
            {
                complete(::asio::error::operation_aborted);
                return;
            }
            if (auto const winner = attempt->winner())
            {
                if (addresses_.size() > 1)
                    owner_.set_preferred_endpoint(
                        loc_, &attempt->endpoints()[*winner]);
                connection_->socket() = attempt->take_socket();
                complete({});
                return;
            }

            std::vector<std::error_code> const errors = attempt->errors();
            int rank = -1;
            std::vector<tcp::endpoint> timed_out;
            for (std::size_t i = 0; i != errors.size(); ++i)
            {
                if (errors[i] == ::asio::error::timed_out)
                {
                    timed_out.push_back(attempt->endpoints()[i]);
                }
                if (int const current_rank = error_rank(errors[i]);
                    current_rank > rank)
                {
                    rank = current_rank;
                    last_error_ = errors[i];
                }
            }
            if (preferred_)
            {
                owner_.set_preferred_endpoint(loc_, nullptr);
                preferred_.reset();
            }
            else if (addresses_.size() == 1)
            {
                if (++next_endpoint_ == endpoints_.size())
                {
                    next_endpoint_ = 0;
                    ++attempts_;
                }
            }
            else
            {
                some_timed_out_ |= !timed_out.empty();
                std::erase_if(endpoints_, [&](tcp::endpoint const& ep) {
                    return std::find(timed_out.begin(), timed_out.end(), ep) !=
                        timed_out.end();
                });
                ++attempts_;
            }
            if (endpoints_.empty() || attempts_ >= HPX_MAX_NETWORK_RETRIES ||
                (next_endpoint_ == 0 && retries_->exhausted(last_error_)))
            {
                complete(some_timed_out_ && is_peer_gone_error(last_error_) ?
                        std::error_code(::asio::error::timed_out) :
                        last_error_);
                return;
            }

            // During startup the peer may still be opening its listener.
            // Space retries without blocking the I/O thread.
            if (next_endpoint_ == 0 &&
                !threads::threadmanager_is_at_least(hpx::state::running))
            {
                retry_timer_.expires_after(
                    std::chrono::milliseconds(HPX_NETWORK_RETRIES_SLEEP));
                retry_timer_.async_wait(::asio::bind_executor(strand_,
                    [self = shared_from_this()](std::error_code const& ec) {
                        if (ec)
                            self->complete(ec);
                        else
                            self->connect();
                    }));
                return;
            }

            ::asio::post(
                strand_, [self = shared_from_this()] { self->connect(); });
        }

        void complete(std::error_code const ec)
        {
            if (finished_)
            {
                return;
            }
            finished_ = true;
            std::error_code ignored;
            resolver_.cancel();
            if (ec)
            {
                // NOLINTNEXTLINE(bugprone-unused-return-value)
                connection_->socket().close(ignored);
                connection_.reset();
            }
            {
                std::lock_guard<hpx::spinlock> lock(owner_.connections_mtx_);
                owner_.connecting_.erase(shared_from_this());
            }
            callback_(HPX_MOVE(connection_), ec);
        }

        connection_handler& owner_;
        locality loc_;
        ::asio::io_context& io_service_;
        std::shared_ptr<sender> connection_;
        tcp::resolver resolver_;
        ::asio::strand<::asio::io_context::executor_type> strand_;
        ::asio::steady_timer retry_timer_;
        std::vector<std::string> addresses_;
        std::string port_;
        std::optional<tcp::endpoint> preferred_;
        std::size_t next_endpoint_ = 0;
        std::optional<refused_connect_retries> retries_;
        std::chrono::milliseconds timeout_;
        callback_type callback_;
        std::vector<tcp::endpoint> endpoints_;
        std::shared_ptr<parallel_connect> attempt_;
        std::error_code last_error_ = ::asio::error::host_not_found;
        std::size_t next_address_ = 0;
        std::size_t attempts_ = 0;
        bool some_timed_out_ = false;
        bool finished_ = false;
    };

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
      , connect_time_limit_(hpx::util::get_entry_as<std::int64_t>(
            ini, "hpx.parcel.tcp.connect_timeout", 10000))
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

    // Open the acceptor for the given endpoint and start accepting
    // connections. Throws if that fails, the acceptor is closed again then.
    void connection_handler::start_accepting(::asio::io_context& io_service,
        ::asio::ip::tcp::endpoint const& ep, bool dual_stack)
    {
        using ::asio::ip::tcp;

        try
        {
            auto receiver_conn = std::make_shared<receiver>(
                io_service, get_max_inbound_message_size(), *this);

            acceptor_->open(ep.protocol());
            // A locality launched by this one would keep the port in use
            // after this one has ended, and connect to its own copy of this
            // socket instead of being refused.
            util::set_close_on_exec(acceptor_->native_handle());
            if (dual_stack)
            {
                // accept IPv4 connections as well (as IPv4-mapped IPv6
                // addresses), whatever the system's default is
                acceptor_->set_option(::asio::ip::v6_only(false));
            }
            acceptor_->set_option(tcp::acceptor::reuse_address(true));
            acceptor_->bind(ep);
            acceptor_->listen();

            // Advertise the port that was bound, not the one that was asked
            // for. They differ when the configuration says port 0, which hands
            // the choice to the operating system; without this nothing learns
            // which port it picked and no peer can connect.
            //
            // Only the port is taken. The bound address may be a wildcard that
            // is reachable from nowhere, so the configured one stays (for a
            // locality with several addresses, it is always the wildcard, and
            // all of the configured addresses are advertised). One acceptor
            // serves all endpoints, so at most one bind succeeds and there is
            // exactly one port to report. Reading it back is done before the
            // first async_accept, and without throwing: a bound socket that
            // cannot be queried is still usable.
            std::error_code local_ec;
            if (tcp::endpoint const bound = acceptor_->local_endpoint(local_ec);
                !local_ec && bound.port() != here_.get<locality>().port())
            {
                here_ = parcelset::locality(
                    locality(here_.get<locality>().addresses(), bound.port()));
            }
            else if (local_ec)
            {
                // Keeping the configured port is the safe course, but if that
                // port was 0 this locality is now unreachable and the reason
                // would otherwise be invisible.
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
            // an acceptor that was opened but couldn't be bound is closed, so
            // that the next endpoint can be tried
            if (dual_stack)
            {
                std::error_code close_ec;
                // NOLINTNEXTLINE(bugprone-unused-return-value)
                acceptor_->close(close_ec);
            }
            throw;
        }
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

            // The threads of the I/O pool are running by now. A connection
            // created on one of them can't wait for the handlers of the
            // parallel connect, see create_connection.
            io_thread_ids_.clear();
            for (std::size_t i = 0; i != io_service_pool_.size(); ++i)
            {
                io_thread_ids_.push_back(
                    io_service_pool_.get_os_thread_handle(i).get_id());
            }
        }

        // (a copy: start_accepting replaces here_ if the port changes)
        locality const here = here_.get<locality>();
        if (here.has_multiple_addresses())
        {
            return listen_on_all_interfaces(io_service, here);
        }

        // initialize network
        std::size_t tried = 0;
        exception_list errors;
        util::detail::endpoint_iterator_type const end = util::accept_end();
        for (util::detail::endpoint_iterator_type it =
                 util::accept_begin(here, io_service);
            it != end; ++it, ++tried)
        {
            try
            {
                start_accepting(io_service, *it, false);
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

    // A locality with several addresses listens on all interfaces: the
    // addresses are typically those of several networks, and one acceptor
    // can't be bound to more than one of them. The addresses are advertised,
    // the wildcard isn't (see start_accepting).
    //
    // Which wildcard: the IPv4 one, unless one of the addresses is (or
    // resolves to) an IPv6 address. Then it's the IPv6 one with v6_only
    // switched off, which accepts IPv4 connections as well. Dual-stack
    // sockets aren't available everywhere (IPv6 may be disabled), so the
    // IPv4 wildcard is tried if the IPv6 one fails. The IPv4 wildcard isn't
    // used if it isn't needed: it's the one that works everywhere.
    bool connection_handler::listen_on_all_interfaces(
        ::asio::io_context& io_service, locality const& here)
    {
        using ::asio::ip::tcp;

        bool use_ipv6 = false;
        util::detail::endpoint_iterator_type const end = util::accept_end();
        for (std::string const& address : here.addresses())
        {
            try
            {
                for (util::detail::endpoint_iterator_type it =
                         util::accept_begin(address, here.port(), io_service);
                    it != end; ++it)
                {
                    tcp::endpoint const ep = *it;
                    use_ipv6 = use_ipv6 || ep.address().is_v6();
                }
            }
            catch (hpx::exception const&)    // NOLINT(bugprone-empty-catch)
            {
                // an address that isn't known here doesn't decide anything
            }
        }

        exception_list errors;
        if (use_ipv6)
        {
            try
            {
                start_accepting(
                    io_service, tcp::endpoint(tcp::v6(), here.port()), true);
                return true;
            }
            catch (std::system_error const&)
            {
                errors.add(std::current_exception());
            }
        }

        try
        {
            start_accepting(
                io_service, tcp::endpoint(tcp::v4(), here.port()), false);
            return true;
        }
        catch (std::system_error const&)
        {
            errors.add(std::current_exception());
        }

        HPX_THROW_EXCEPTION(hpx::error::network_error, "tcp::parcelport::run",
            "{} (while trying to listen on all interfaces for: {})",
            errors.get_message(), here);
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
            outgoing_connections_.clear();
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

    // Whether the calling thread is one of the I/O threads of this
    // parcelport. Those run the handlers of a parallel connect, so they must
    // not wait for one.
    bool connection_handler::on_io_thread() const
    {
        std::thread::id const self = std::this_thread::get_id();
        std::lock_guard<hpx::spinlock> l(connections_mtx_);
        return std::find(io_thread_ids_.begin(), io_thread_ids_.end(), self) !=
            io_thread_ids_.end();
    }

    // Connect the given socket to the destination by trying its endpoints one
    // after the other with blocking connects. This is how a locality with a
    // single address is connected to (as it always was), and a locality with
    // several addresses if the parallel connect can't be used (see
    // create_connection). Returns the error the last attempt failed with.
    std::error_code connection_handler::connect_sequentially(
        ::asio::ip::tcp::socket& s, locality const& loc,
        ::asio::io_context& io_service)
    {
        std::error_code error = ::asio::error::try_again;
        util::detail::endpoint_iterator_type const end = util::connect_end();

        // A single address: a failure to resolve it is reported by
        // connect_begin throwing, as it always was.
        if (!loc.has_multiple_addresses())
        {
            for (util::detail::endpoint_iterator_type it =
                     util::connect_begin(loc, io_service);
                it != end; ++it)
            {
                s.close();
                util::open_socket_for_connect(s, *it, error);
                if (error)
                    continue;
                // NOLINTNEXTLINE(bugprone-unused-return-value)
                s.connect(*it, error);
                if (!error)
                    break;
            }
            return error;
        }

        // Several addresses: the ones that can be resolved, in their order,
        // but the one that worked last time first. Each connect to an address
        // that can't be reached blocks until the operating system gives up on
        // it, so this matters here even more than for the parallel connect.
        std::vector<::asio::ip::tcp::endpoint> endpoints =
            resolve_endpoints(loc, io_service);
        if (std::optional<::asio::ip::tcp::endpoint> const preferred =
                preferred_endpoint(loc))
        {
            if (auto const it =
                    std::find(endpoints.begin(), endpoints.end(), *preferred);
                it != endpoints.end())
            {
                std::rotate(endpoints.begin(), it, it + 1);
            }
        }

        for (::asio::ip::tcp::endpoint const& ep : endpoints)
        {
            s.close();
            util::open_socket_for_connect(s, ep, error);
            if (error)
                continue;
            // NOLINTNEXTLINE(bugprone-unused-return-value)
            s.connect(ep, error);
            if (!error)
            {
                set_preferred_endpoint(loc, &ep);
                break;
            }
        }
        return error;
    }

    // One parallel attempt to connect to the given endpoints (see
    // parallel_connect). On success the connected socket is moved into 's'
    // and the endpoint it is connected to is returned in 'connected'. Returns
    // the error to report otherwise, 'timed_out' receives the endpoints that
    // didn't answer within the time limit.
    std::error_code connection_handler::connect_in_parallel(
        ::asio::ip::tcp::socket& s,
        std::vector<::asio::ip::tcp::endpoint> const& endpoints,
        ::asio::io_context& io_service, ::asio::ip::tcp::endpoint& connected,
        std::vector<::asio::ip::tcp::endpoint>& timed_out)
    {
        std::chrono::milliseconds const time_limit(
            connect_time_limit_ > 0 ? connect_time_limit_ : 0);

        auto attempt = std::make_shared<parallel_connect>(
            io_service, endpoints, time_limit);
        hpx::future<void> f = attempt->start();

        if (!wait_for_attempt(*attempt, f, time_limit))
        {
            // the I/O threads don't run the handlers (stopped)
            return ::asio::error::operation_aborted;
        }

        if (std::optional<std::size_t> const winner = attempt->winner())
        {
            s = attempt->take_socket();
            connected = endpoints[*winner];
            return {};
        }

        // all endpoints failed, pick the error that is the most useful
        std::vector<std::error_code> const errors = attempt->errors();
        std::error_code error = ::asio::error::try_again;
        int rank = -1;
        for (std::size_t i = 0; i != errors.size(); ++i)
        {
            if (errors[i] == ::asio::error::timed_out)
                timed_out.push_back(endpoints[i]);

            if (int const r = error_rank(errors[i]); r > rank)
            {
                rank = r;
                error = errors[i];
            }

            LPT_(debug).format(
                "tcp::connection_handler::create_connection: connecting to "
                "{} failed: {}",
                endpoints[i], errors[i].message());
        }
        return error;
    }

    std::optional<::asio::ip::tcp::endpoint>
    connection_handler::preferred_endpoint(locality const& loc) const
    {
        std::lock_guard<hpx::spinlock> l(preferred_endpoints_mtx_);
        if (auto const it = preferred_endpoints_.find(loc);
            it != preferred_endpoints_.end())
        {
            return it->second;
        }
        return std::nullopt;
    }

    void connection_handler::set_preferred_endpoint(
        locality const& loc, ::asio::ip::tcp::endpoint const* ep)
    {
        std::lock_guard<hpx::spinlock> l(preferred_endpoints_mtx_);
        if (ep != nullptr)
        {
            preferred_endpoints_[loc] = *ep;
        }
        else
        {
            preferred_endpoints_.erase(loc);
        }
    }

    // Connect to a locality that has several addresses with parallel
    // connects, retrying as connect_sequentially is retried by
    // create_connection: as long as the destination answers, but doesn't
    // accept connections yet (it may be starting).
    //
    // The endpoint that worked last time is tried first, and alone (one
    // destination is reached on the same network every time): only if that
    // fails, all endpoints are tried. Endpoints that don't answer within the
    // time limit are left out of the next rounds, they wouldn't answer then
    // either; once no endpoint is left, the attempt is over.
    std::error_code connection_handler::connect_to_all_addresses(
        ::asio::ip::tcp::socket& s, locality const& loc,
        ::asio::io_context& io_service)
    {
        std::vector<::asio::ip::tcp::endpoint> endpoints =
            resolve_endpoints(loc, io_service);
        std::optional<::asio::ip::tcp::endpoint> preferred =
            preferred_endpoint(loc);

        // Whether an endpoint didn't answer in an earlier round: it is left
        // out of the later ones, whose refused connects then don't say that
        // the locality is gone, see error_rank()
        bool some_timed_out = false;
        auto const reported = [&](std::error_code const& ec) {
            return some_timed_out && is_peer_gone_error(ec) ?
                std::error_code(::asio::error::timed_out) :
                ec;
        };

        refused_connect_retries retries;
        std::error_code error = ::asio::error::try_again;
        for (std::size_t i = 0; i < HPX_MAX_NETWORK_RETRIES; ++i)
        {
            // stopped, see create_connection
            if (acceptor_ == nullptr ||
                aborting_flush_.load(std::memory_order_acquire))
                return ::asio::error::operation_aborted;

            ::asio::ip::tcp::endpoint connected;
            std::vector<::asio::ip::tcp::endpoint> timed_out;

            if (preferred)
            {
                error = connect_in_parallel(
                    s, {*preferred}, io_service, connected, timed_out);
                if (!error)
                    return error;

                // try all endpoints right away (this one included)
                set_preferred_endpoint(loc, nullptr);
                preferred.reset();
                timed_out.clear();
            }

            error = connect_in_parallel(
                s, endpoints, io_service, connected, timed_out);
            if (!error)
            {
                set_preferred_endpoint(loc, &connected);
                return error;
            }

            if (error == ::asio::error::operation_aborted)
                return error;    // the I/O threads don't run anymore

            some_timed_out = some_timed_out || !timed_out.empty();
            std::erase_if(endpoints, [&](::asio::ip::tcp::endpoint const& ep) {
                return std::find(timed_out.begin(), timed_out.end(), ep) !=
                    timed_out.end();
            });
            if (endpoints.empty())
                return error;    // none answered

            if (retries.exhausted(error))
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
        return reported(error);
    }

    std::shared_ptr<sender> connection_handler::create_connection(
        parcelset::locality const& l, error_code& ec)
    {
        ::asio::io_context& io_service = io_service_pool_.get_io_service();

        // The parcel gets serialized inside the connection constructor, no
        // need to keep the original parcel alive after this call returned.
        auto sender_connection = std::make_shared<sender>(io_service, l, this);

        locality const& loc = l.get<locality>();

        // A locality with several addresses is connected to with parallel
        // connects to all of them, see connect_to_all_addresses. That
        // needs the handlers to run on the I/O threads while this thread
        // waits, so it's not possible on an I/O thread itself (this is called
        // there only if no HPX thread runs anymore, see parcelport_impl's
        // send_pending_parcels_trampoline): those connect to the addresses
        // one after the other.
        bool const in_parallel =
            loc.has_multiple_addresses() && !on_io_thread();

        // Connect to the target locality, retry if needed
        std::error_code error = ::asio::error::try_again;
        try
        {
            // Stop retrying once the shutdown flush has expired. The acceptor
            // remains open until do_stop(), after the flush completes.
            if (aborting_flush_.load(std::memory_order_acquire))
            {
                return std::shared_ptr<sender>();
            }
            if (in_parallel)
            {
                error = connect_to_all_addresses(
                    sender_connection->socket(), loc, io_service);

                // stopped, see below
                if (acceptor_ == nullptr ||
                    (error && aborting_flush_.load(std::memory_order_acquire)))
                {
                    return std::shared_ptr<sender>();
                }
            }
            else
            {
                refused_connect_retries retries;
                for (std::size_t i = 0; i < HPX_MAX_NETWORK_RETRIES; ++i)
                {
                    // A timed shutdown flush stops retries before do_stop()
                    // closes the acceptor.
                    if (acceptor_ == nullptr ||
                        aborting_flush_.load(std::memory_order_acquire))
                    {
                        return std::shared_ptr<sender>();
                    }

                    error = connect_sequentially(
                        sender_connection->socket(), loc, io_service);
                    if (!error || retries.exhausted(error))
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
                        std::this_thread::sleep_for(std::chrono::milliseconds(
                            HPX_NETWORK_RETRIES_SLEEP));
                    }
                }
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
            // the error the last connect attempt failed with; for a
            // destination with several addresses all of them failed, and it
            // is the most telling of their errors (see error_rank).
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

#if defined(HPX_DEBUG)
        HPX_ASSERT(l == sender_connection->destination());

        // The peer may have reset the connection already (a locality that
        // exits or is disconnected): the first write reports that, so skip
        // the check instead of throwing. Do this before the sender is made
        // visible to shutdown cancellation.
        std::error_code endpoint_ec;
        ::asio::ip::tcp::endpoint const remote = s.remote_endpoint(endpoint_ec);
        if (!endpoint_ec)
        {
            HPX_ASSERT(loc.has_address(remote.address().to_string()));
            HPX_ASSERT(loc.port() == remote.port());
        }
#endif

        track_outgoing(sender_connection);
        if (&ec != &throws)
            ec = make_success_code();

        return sender_connection;
    }

    void connection_handler::track_outgoing(
        std::shared_ptr<sender> const& connection)
    {
        std::lock_guard<hpx::spinlock> lock(connections_mtx_);
        if (outgoing_connections_.size() >= 64 &&
            outgoing_connections_.size() % 64 == 0)
        {
            std::erase_if(outgoing_connections_,
                [](std::weak_ptr<sender> const& connection) {
                    return connection.expired();
                });
        }
        outgoing_connections_.push_back(connection);
#if defined(HPX_HOLDON_TO_OUTGOING_CONNECTIONS)
        write_connections_.insert(connection);
#endif
    }

    void connection_handler::async_create_connection(
        parcelset::locality const& l, connect_callback_type callback)
    {
        ::asio::io_context& io_service = io_service_pool_.get_io_service();
        {
            std::lock_guard<hpx::spinlock> lock(connections_mtx_);
            if (stopping_ || acceptor_ == nullptr)
            {
                HPX_THROW_EXCEPTION(hpx::error::network_error,
                    "tcp::connection_handler::async_create_connection",
                    "the TCP parcelport has stopped");
            }
        }

        auto connection = std::make_shared<sender>(io_service, l, this);
        auto completed = [this, callback = HPX_MOVE(callback)](
                             std::shared_ptr<sender> established,
                             std::error_code const ec) mutable {
            if (ec)
            {
                hpx::error const code = is_peer_gone_error(ec) ||
                        (tolerate_node_faults() &&
                            is_peer_unreachable_error(ec)) ?
                    hpx::error::locality_was_disconnected :
                    hpx::error::network_error;
                callback({}, std::error_code(make_system_error_code(code)));
                return;
            }

            // A failed socket option does not invalidate a live connection;
            // the first write will report any subsequent network failure.
            std::error_code option_ec;
            ::asio::ip::tcp::socket& socket = established->socket();
            // NOLINTBEGIN(bugprone-unused-return-value)
            socket.set_option(::asio::ip::tcp::no_delay(true), option_ec);
            socket.set_option(::asio::socket_base::linger(true, 0), option_ec);
            // NOLINTEND(bugprone-unused-return-value)

            track_outgoing(established);
            callback(HPX_MOVE(established), {});
        };

        auto state = std::make_shared<async_connect_state>(*this, io_service,
            HPX_MOVE(connection), l.get<locality>(),
            std::chrono::milliseconds(
                connect_time_limit_ > 0 ? connect_time_limit_ : 0),
            HPX_MOVE(completed));
        {
            std::lock_guard<hpx::spinlock> lock(connections_mtx_);
            if (stopping_ || aborting_flush_.load(std::memory_order_acquire))
            {
                HPX_THROW_EXCEPTION(hpx::error::network_error,
                    "tcp::connection_handler::async_create_connection",
                    "the TCP parcelport is shutting down");
            }
            connecting_.insert(state);
        }
        try
        {
            state->start();
        }
        catch (...)
        {
            std::lock_guard<hpx::spinlock> lock(connections_mtx_);
            connecting_.erase(state);
            throw;
        }
    }

    void connection_handler::abort_outgoing_connections(
        std::error_code const& reason)
    {
        decltype(connecting_) connecting;
        std::vector<std::shared_ptr<sender>> connections;
        {
            std::lock_guard<hpx::spinlock> lock(connections_mtx_);
            connecting.swap(connecting_);
            connections.reserve(outgoing_connections_.size());
            for (std::weak_ptr<sender> const& weak : outgoing_connections_)
            {
                if (auto connection = weak.lock())
                {
                    connections.push_back(HPX_MOVE(connection));
                }
            }
        }

        for (auto const& state : connecting)
            state->cancel();

        for (std::shared_ptr<sender> const& connection : connections)
        {
            // Closing the socket completes a pending write or ACK read with
            // an error, which runs the parcelport's completion callback.
            connection->abort(reason);
        }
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

            // before do_stop knows this connection: it could close the socket
            // meanwhile, and its handle may then belong to something else
            util::set_close_on_exec(c->socket().native_handle());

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
