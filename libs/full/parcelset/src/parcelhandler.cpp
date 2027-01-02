//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2013-2014 Thomas Heller
//  Copyright (c) 2007      Richard D Guidry Jr
//  Copyright (c) 2011      Bryce Lelbach & Katelyn Kufahl
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/assert.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/io_service.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/preprocessor.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/string_util.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/threadmanager.hpp>
#include <hpx/modules/tracing.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/modules/util.hpp>

#include <hpx/modules/components_base.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/plugin_factories.hpp>
#include <hpx/parcelset/detail/held_parcels.hpp>
#include <hpx/parcelset/detail/parcel_await.hpp>
#include <hpx/parcelset/device_conduit.hpp>
#include <hpx/parcelset/init_parcelports.hpp>
#include <hpx/parcelset/message_handler_fwd.hpp>
#include <hpx/parcelset/parcelhandler.hpp>
#include <hpx/parcelset/reschedule_send.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

///////////////////////////////////////////////////////////////////////////////
namespace hpx::detail {

    void dijkstra_make_black();    // forward declaration only
}    // namespace hpx::detail

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parcelset {

    namespace {

        // the endpoint of 'pp' with what its parcelport can do (published
        // with it, see locality_capabilities)
        locality endpoint_of(parcelport const& pp)
        {
            locality l = pp.here();

            locality_capabilities caps;
            caps.node = this_node_identity();
            if (pp.allow_zero_copy_receive_optimizations())
            {
                caps.flags |= locality_capabilities::zero_copy_receive;
            }
            if (device_conduit const* conduit = get_device_conduit();
                conduit != nullptr)
            {
                caps.conduit = conduit->name();

                // host chunks the conduit moves may arrive after the parcel
                // was de-serialized, as zero-copy chunks do: only where this
                // parcelport receives zero-copy chunks, so that an object
                // that reads its data while it is loaded sees it where it
                // did without the conduit; per class of the sender (the
                // receiver's setting for it)
                if (conduit->moves_host_memory() &&
                    pp.allow_zero_copy_receive_optimizations())
                {
                    for (auto const c : {destination_class::same_node,
                             destination_class::other_nodes})
                    {
                        if (pp.conduit_host_chunks(c))
                        {
                            caps.flags |=
                                locality_capabilities::conduit_host_chunks_for(
                                    c);
                        }
                    }
                }
            }
            l.set_capabilities(HPX_MOVE(caps));
            return l;
        }

        // error code to pass on to a user supplied write handler
        std::error_code write_handler_error_code(
            std::error_code const& ec, bool const handled)
        {
            // Report a destination that went away as disconnected, even if
            // the error was handled. Passing on success would leave the
            // caller waiting for a reply that never arrives. The parcelports
            // report such errors as locality_was_disconnected already (see
            // is_locality_lost_error()), as do the parcels to a disconnected
            // locality. Pass it on in the lightweight category, whichever
            // category it came in.
            if (is_locality_lost_error(ec))
            {
                return make_system_error_code(
                    hpx::error::locality_was_disconnected,
                    throwmode::lightweight);
            }

            // A shutdown deadline or an operating-system write timeout can
            // leave a parcel without a reply. Pass the timeout to its
            // handler even if the runtime already handled the error.
            if (ec == std::errc::timed_out)
                return ec;

            if (handled)
            {
                // the error was handled, pass on a success code
                return {0, std::generic_category()};
            }
            return ec;
        }

        ///////////////////////////////////////////////////////////////////////////
        // default callback for put_parcel
        bool default_parcel_write_handler(
            std::error_code const& ec, [[maybe_unused]] parcel const& p)
        {
            if (!ec)
            {
                return false;
            }

            // If we are in a stopped state, ignore some errors
            if (hpx::is_stopped_or_shutting_down())
            {
                if (is_locality_lost_error(ec))
                {
                    return true;
                }

                // Once the runtime has stopped (or is gone), nothing can handle
                // a failed send anymore: the destination can't be looked up and
                // rethrowing the error would terminate the I/O thread that
                // reports it.
                if (hpx::is_stopped())
                {
                    return true;
                }
            }
            else if (hpx::tolerate_node_faults())
            {
                // A destination that went away is expected if node faults are
                // tolerated. This used to accept a reset connection only:
                // the other errors of a lost peer (an aborted or closed
                // connection, a broken pipe) mean the same, and the
                // parcelports report all of them alike now.
                // This includes a destination a parcelport can't reach
                // anymore (e.g. a connect to a locality that went away
                // fails), which it reports as disconnected if node faults are
                // tolerated. That locality may not be known as disconnected
                // yet (see below): it may still be in the middle of being
                // disconnected, or nobody has disconnected it so far. Either
                // way, this is the fault the application asked to tolerate.
                if (is_locality_lost_error(ec))
                {
                    return true;
                }
            }

#if defined(HPX_HAVE_FORCE_DISCONNECT)
            // check if the destination locality is (still) known
            auto const dest = p.destination();
            if (locality_was_disconnected(
                    naming::get_locality_id_from_gid(dest)))
            {
                return true;
            }

            hpx::error_code ec1(hpx::throwmode::lightweight);
            // null if the locality can't be resolved anymore
            std::shared_ptr<endpoints_type const> const dest_endpoints =
                agas::resolve_locality(dest, ec1);
            if (hpx::tolerate_node_faults() &&
                (!dest_endpoints || dest_endpoints->empty()))
            {
                return true;
            }
#endif

            return false;
        }

        template <typename F>
        void reschedule_parcel_send(char const* name, F&& f, error_code& ec)
        {
            threads::thread_init_data data(
                threads::make_thread_function_nullary(HPX_FORWARD(F, f)), name,
                threads::thread_priority::boost,
                threads::thread_schedule_hint(),
                threads::thread_stacksize::medium,
                threads::thread_schedule_state::pending, true);
            threads::register_thread(data, ec);
        }
    }    // namespace

    ///////////////////////////////////////////////////////////////////////////
    // A parcel is submitted for transport at the source locality site to
    // the parcel set of the locality with the put-parcel command
    // This function is synchronous.
    void parcelhandler::sync_put_parcel(parcel p)    //-V669
    {
        // inform termination detection of a sent message
        if (!p.does_termination_detection())
        {
            hpx::detail::dijkstra_make_black();
        }

        // As put_parcel, but this waits until the parcel was sent, and throws
        // the error the installed parcel write handler didn't take.
        hpx::promise<void> promise;
        future<void> sent_future = promise.get_future();
        put_parcel_impl(HPX_MOVE(p),
            [this, &promise](std::error_code const& ec, parcel const& pc) {
                hpx::detail::try_catch_exception_ptr(
                    [&] {
                        if (bool const handled = invoke_write_handler(ec, pc);
                            ec && !handled)
                        {
                            promise.set_exception(make_send_error(ec, pc,
                                "parcelhandler::sync_put_parcel",
                                is_locality_lost_error(ec)));
                            return;
                        }
                        promise.set_value();
                    },
                    [&](std::exception_ptr const& ep) {
                        // the installed handler threw
                        promise.set_exception(ep);
                    });
            });
        sent_future.get();    // wait for the parcel to be sent
    }

    void default_write_handler(std::error_code const& ec, parcel const& p)
    {
        if (ec && !default_parcel_write_handler(ec, p))
        {
            std::exception_ptr const exception = hpx::detail::get_exception(
                hpx::exception(ec), "default_write_handler", __FILE__, __LINE__,
                parcelset::dump_parcel(p));

            std::rethrow_exception(exception);
        }
    }

    parcelhandler::parcelhandler(util::runtime_configuration const& cfg)
      : destinations_mtx_("parcelhandler::destinations_mtx")
      , destinations_removed_(0)
      , tm_(nullptr)
      , use_alternative_parcelports_(false)
      , enable_parcel_handling_(true)
      , handlers_mtx_("parcelhandler::handlers_mtx")
      , load_message_handlers_(
            util::get_entry_as<int>(cfg, "hpx.parcel.message_handlers", 0) != 0)
      , count_routed_(0)
      , mtx_("parcelhandler::mtx")
      , write_handler_(&default_parcel_write_handler)
#if defined(HPX_HAVE_NETWORKING)
      , is_networking_enabled_(cfg.enable_networking())
#else
      , is_networking_enabled_(false)
#endif
    {
#if defined(HPX_HAVE_FORCE_DISCONNECT)
        // A runtime started again after an earlier one in this process left
        // the other localities (hpx::disconnect) waits for its replies again.
        detail::resume_outstanding_calls();

        // The parcelports are told when failure detection has fenced a
        // locality (see on_locality_lost). Handlers can't be removed, so this
        // one is added once per process, and finds the parcel handler of the
        // runtime that runs when a loss is recorded.
        static std::once_flag lost_handler_added;
        std::call_once(lost_handler_added,
            [] { detail::add_locality_lost_handler(&on_locality_lost); });
#endif
        LPROGRESS_;
    }

    parcelhandler::~parcelhandler()
    {
        // the parcelports are stopped, nothing is sent anymore
        detail::reset_device_conduit();

        // Work still held is left from a runtime that never ran, which can't
        // do it anymore (destroying a held parcel may release the credits of
        // the ids it carries, which is done outside the lock).
        std::vector<hpx::move_only_function<void()>> held_work;
        {
            std::lock_guard<std::mutex> l(held_mtx_);
            holding_.store(false, std::memory_order_relaxed);
            std::swap(held_work, held_work_);
        }

        if (!held_work.empty())
        {
            LPT_(warning).format(
                "~parcelhandler: dropping {} item(s) of work that were held "
                "until the thread manager runs",
                held_work.size());
        }
    }

    bool parcelhandler::hold_until_running(
        hpx::function_ref<hpx::move_only_function<void()>()> make)
    {
        if (!holding_.load(std::memory_order_acquire))
        {
            return false;
        }

        std::lock_guard<std::mutex> l(held_mtx_);

        // the lock orders this with the stores, see holding_
        if (!holding_.load(std::memory_order_relaxed))
        {
            // released in the meantime
            return false;
        }

        held_work_.push_back(make());
        return true;
    }

    void parcelhandler::release_held()
    {
        std::vector<hpx::move_only_function<void()>> held_work;
        {
            std::lock_guard<std::mutex> l(held_mtx_);

            // release: publishes the running thread manager, see holding_
            holding_.store(false, std::memory_order_release);
            std::swap(held_work, held_work_);
        }

        if (!held_work.empty())
        {
            LPT_(info).format(
                "parcelhandler::release_held: running {} item(s) of work that "
                "were held until the thread manager runs",
                held_work.size());
        }

        // An error is reported, as decode_message reports the errors of the
        // parcels it schedules, and doesn't keep the rest of the work from
        // being done or the runtime from starting.
        for (auto& f : held_work)
        {
            // (reporting may suspend this thread)
            hpx::detail::try_catch_exception_ptr([&] { f(); },
                [](std::exception_ptr const& ep) {
                    if (!hpx::is_stopped_or_shutting_down())
                    {
                        hpx::report_error(ep);
                    }
                });
        }
    }

    void parcelhandler::set_notification_policies(
        util::runtime_configuration const& cfg, threads::threadmanager* tm,
        threads::policies::callback_notifier const& notifier)
    {
        is_networking_enabled_ = hpx::is_networking_enabled();
        tm_ = tm;

        if (is_networking_enabled_ &&
            cfg.get_entry("hpx.parcel.enable", "1") != "0")
        {
            for (plugins::parcelport_factory_base* factory :
                get_parcelport_factories())
            {
                std::shared_ptr<parcelport> pp(factory->create(cfg, notifier));
                attach_parcelport(pp);
            }

            // the conduit moving device memory below the parcelports
            detail::init_device_conduit(cfg);

            // the endpoints name the conduit and what it receives
            update_endpoints();
        }
    }

    std::shared_ptr<parcelport> parcelhandler::get_bootstrap_parcelport() const
    {
        std::string const cfgkey("hpx.parcel.bootstrap");
        std::string const type = get_config_entry(cfgkey, "tcp");
        for (auto const& pp : pports_)
        {
            if (pp.first > 0 && pp.second->type() == type)
            {
                return pp.second;
            }
        }

        for (auto const& pp : pports_)
        {
            if (pp.first > 0 && pp.second->can_bootstrap())
            {
                return pp.second;
            }
        }

        if (hpx::is_networking_enabled())
        {
            // this locality can't start: the runtime's construction fails,
            // and hpx::init reports the error
            std::ostringstream strm;
            hpx::util::format_to(strm,
                "could not find a usable bootstrap parcelport (configured "
                "bootstrap parcelport: '{}'), ",
                get_config_entry(cfgkey, "tcp"));
            if (pports_.empty())
            {
                strm << "no parcelports are available";
            }
            else
            {
                strm << "available parcelports:";
                for (auto const& pp : pports_)
                {
                    hpx::util::format_to(strm,
                        "\n  {}, priority: {}, can bootstrap: {}",
                        pp.second->type(), pp.first,
                        pp.second->can_bootstrap());
                }
            }
            HPX_THROW_EXCEPTION(hpx::error::network_error,
                "hpx::parcelset::parcelhandler::get_bootstrap_parcelport", "{}",
                strm.str());
        }

        return {};
    }

    void parcelhandler::on_start_thread(std::size_t const local_thread_num,
        std::size_t const global_thread_num, char const* pool_name,
        char const* postfix) const
    {
        // the parcelports are attached before any of the runtime's threads
        // start (set_notification_policies), parcelports that fail to
        // initialize are removed while the threads of others may run
        std::lock_guard<std::mutex> l(pports_mtx_);
        for (auto const& pp : pports_)
        {
            pp.second->on_start_thread(
                local_thread_num, global_thread_num, pool_name, postfix);
        }
    }

    void parcelhandler::initialize()
    {
        exception_list exceptions;
        std::vector<pports_type::iterator> failed_pps;

        // initialize_agas has started the bootstrap parcelport already (it
        // failed there if there is none)
        std::shared_ptr<parcelport> const bootstrap =
            get_bootstrap_parcelport();
        bool bootstrap_failed = false;

        for (auto it = pports_.begin(); it != pports_.end(); ++it)
        {
            auto& pp = *it;

            // protect against exceptions thrown by a parcelport during
            // initialization
            hpx::detail::try_catch_exception_ptr(
                [&]() {
                    if (pp.second != bootstrap)
                    {
                        if (pp.first > 0)
                            pp.second->run(false);
                    }

                    // early parcel handling is finished, normal operation is
                    // about to start
                    if (pp.first > 0)
                    {
                        pp.second->initialized();
                    }
                },
                [&](std::exception_ptr&& e) {
                    exceptions.add(HPX_MOVE(e));
                    failed_pps.push_back(it);
                    bootstrap_failed =
                        bootstrap_failed || pp.second == bootstrap;
                });
        }

        // handle exceptions
        if (exceptions.size() != 0)
        {
            if (failed_pps.size() == pports_.size() || bootstrap_failed)
            {
                // this locality can't communicate (with the bootstrap
                // parcelport, AGAS and the other localities can't reach it):
                // stop the parcelports (joining their I/O threads), the
                // runtime's construction fails, and hpx::init reports the
                // errors
                for (auto const& pp : pports_)
                {
                    if (pp.first <= 0)
                    {
                        continue;
                    }
                    try
                    {
                        pp.second->stop();
                    }
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                    catch (...)
                    {
                    }
                }
                if (failed_pps.size() == pports_.size())
                {
                    HPX_THROW_EXCEPTION(hpx::error::network_error,
                        "hpx::parcelset::parcelhandler::initialize",
                        "all parcelports failed initializing on locality "
                        "{}:\n{}",
                        agas::get_locality_id(), exceptions.get_message());
                }
                HPX_THROW_EXCEPTION(hpx::error::network_error,
                    "hpx::parcelset::parcelhandler::initialize",
                    "the bootstrap parcelport ({}) failed initializing on "
                    "locality {}:\n{}",
                    bootstrap->type(), agas::get_locality_id(),
                    exceptions.get_message());
            }
            else
            {
                std::cerr << hpx::util::format(
                    "warning: the following errors were detected while "
                    "initializing parcelports on locality {}:\n{}\n",
                    agas::get_locality_id(), exceptions.get_message());
            }

            // clean up parcelports that have failed initialization
            std::cerr << "the following parcelports will be disabled:\n";
            for (auto const it : failed_pps)
            {
                std::cerr << "  " << it->second->type() << "\n";
                it->second->stop();

                // not while it is stopped, stop() joins its threads
                std::lock_guard<std::mutex> l(pports_mtx_);
                pports_.erase(it);
            }
            std::cerr << "\n";
        }
    }

    void parcelhandler::list_parcelport(std::ostringstream& strm,
        std::string const& ppname, int const priority, bool const bootstrap)
    {
        hpx::util::format_to(strm, "parcel port: {}", ppname);

        std::string const cfgkey("hpx.parcel." + ppname + ".enable");
        bool const enabled =
            hpx::util::from_string<int>(get_config_entry(cfgkey, "0"), 0);
        strm << (enabled ? ", enabled" : ", not enabled");

        if (bootstrap)
            strm << ", bootstrap";

        hpx::util::format_to(strm, ", priority {}\n", priority);
    }

    // list available parcel ports
    void parcelhandler::list_parcelports(std::ostringstream& strm) const
    {
        for (auto const& pport : pports_ | std::views::values)
        {
            list_parcelport(strm, pport->type(), pport->priority(),
                pport == get_bootstrap_parcelport());
        }
        strm << '\n';
    }

    parcel_write_handler_type parcelhandler::set_write_handler(
        parcel_write_handler_type f)
    {
        std::lock_guard<mutex_type> l(mtx_);
        std::swap(f, write_handler_);
        return f;
    }

    bool parcelhandler::enum_parcelports(
        hpx::move_only_function<bool(std::string const&)> const& f) const
    {
        for (pports_type::value_type const& pp : pports_)
        {
            if (pp.first > 0 && !f(pp.second->type()))
            {
                return false;
            }
        }
        return true;
    }

    parcelport* parcelhandler::find_parcelport(
        std::string const& type, error_code&) const
    {
        for (auto const& [priority, pp] : pports_)
        {
            if (priority > 0 && pp->type() == type)
                return pp.get();
        }
        return nullptr;
    }

    void parcelhandler::attach_parcelport(std::shared_ptr<parcelport> const& pp)
    {
        if (!hpx::is_networking_enabled() || !pp)
        {
            return;
        }

        // add the new parcelport to the list of parcel-ports we care about
        int priority = pp->priority();
        std::string const cfgkey(
            std::string("hpx.parcel.") + pp->type() + ".enable");
        if (get_config_entry(cfgkey, "0") != "1")
        {
            priority = -priority;
        }
        pports_.emplace(priority, pp);

        // add the endpoint of the new parcelport
        HPX_ASSERT(pp->type() == pp->here().type());
        if (priority > 0)
            endpoints_[pp->type()] = endpoint_of(*pp);
    }

    void parcelhandler::update_endpoints()
    {
        for (pports_type::value_type const& pp : pports_)
        {
            if (pp.first > 0 && pp.second)
            {
                HPX_ASSERT(pp.second->type() == pp.second->here().type());
                endpoints_[pp.second->type()] = endpoint_of(*pp.second);
            }
        }
    }

    void parcelhandler::remove_handler(locality const& dest)
    {
        // Release the handlers after unlocking: destroying one waits for its
        // flush timer callbacks, which send parcels.
        std::vector<std::shared_ptr<policies::message_handler>> removed;

        std::scoped_lock<mutex_type> l(handlers_mtx_);
        auto const end = handlers_.end();
        for (auto it = handlers_.begin(); it != end; /**/)
        {
            if (it->first.first == dest)
            {
                removed.push_back(HPX_MOVE(it->second));
                it = handlers_.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    /// \brief Make sure the specified locality is not held by any connection
    ///        caches anymore
    void parcelhandler::remove_from_connection_cache(
        naming::gid_type const& gid, endpoints_type const& endpoints,
        bool const forced)
    {
        {
            std::lock_guard<mutex_type> l(mtx_);
            disconnected_localities_.insert(
                naming::get_locality_id_from_gid(gid));
        }

        for (auto const& endpoint : endpoints | std::views::values)
        {
            for (auto const& [idx, pport] : pports_)
            {
                // inactive parcelports have no connections
                if (idx > 0 && std::string(pport->type()) == endpoint.type())
                {
                    pport->remove_from_connection_cache(endpoint, forced);
                }
            }
        }

        // remove message handlers for the removed locality
        for (auto& [idx, pp] : pports_)
        {
            if (idx <= 0)
            {
                continue;
            }

            locality const& dest = find_endpoint(endpoints, pp->type());
            if (!dest)
            {
                continue;
            }

            remove_handler(dest);
        }

        // the device conduit releases its connection to the locality
        if (device_conduit* conduit = get_device_conduit())
        {
            conduit->locality_removed(
                naming::get_locality_id_from_gid(gid), forced);
            detail::forget_destination_capabilities(
                naming::get_locality_id_from_gid(gid));
        }

        agas::remove_resolved_locality(gid, forced);

        {
            std::uint32_t const id = naming::get_locality_id_from_gid(gid);
            std::lock_guard<mutex_type> l(destinations_mtx_);
            destinations_.erase(
                [id](auto const& entry) { return entry.first == id; });
            ++destinations_removed_;
        }

#if defined(HPX_HAVE_FORCE_DISCONNECT)
        if (forced)
        {
            // The locality may be gone without having sent the results of the
            // calls it received, and it may have started migrations that
            // nobody would end anymore (see detail::locality_lost). A
            // locality that leaves by itself finishes them first.
            detail::locality_lost(naming::get_locality_id_from_gid(gid));
        }

        // it is recorded as disconnected above, which makes calls fail now
        detail::leaving_locality_gone(naming::get_locality_id_from_gid(gid));
#endif
    }

    std::uint64_t parcelhandler::stop_object_parcels(
        std::uint32_t const locality_id)
    {
        std::lock_guard<mutex_type> l(object_parcels_mtx_);
        object_parcels& parcels = object_parcels_[locality_id];
        parcels.leaving = true;
        return parcels.sent;
    }

    bool parcelhandler::count_object_parcel(std::uint32_t const locality_id)
    {
#if defined(HPX_HAVE_FORCE_DISCONNECT)
        if (detail::was_locality_lost(locality_id))
        {
            return false;
        }
#endif
        std::lock_guard<mutex_type> l(object_parcels_mtx_);
        object_parcels& parcels = object_parcels_[locality_id];
        if (parcels.leaving)
        {
            return false;
        }
        ++parcels.sent;
        return true;
    }

    void parcelhandler::object_parcel_received(std::uint32_t const source)
    {
        std::lock_guard<mutex_type> l(object_parcels_mtx_);
        ++object_parcels_[source].received;
    }

    std::uint64_t parcelhandler::wait_for_object_parcels(
        std::map<std::uint32_t, std::uint64_t> const& expected,
        std::chrono::steady_clock::duration const timeout)
    {
        std::uint64_t missing = (std::numeric_limits<std::uint64_t>::max)();
        auto last_arrival = std::chrono::steady_clock::now();
        while (true)
        {
            std::uint64_t still_missing = 0;
            {
                std::lock_guard<mutex_type> l(object_parcels_mtx_);
                for (auto const& [source, count] : expected)
                {
                    std::uint64_t const received =
                        object_parcels_[source].received;
                    still_missing += count - (std::min) (count, received);
                }
            }

            auto const now = std::chrono::steady_clock::now();
            if (still_missing < missing)
            {
                missing = still_missing;
                last_arrival = now;
            }
            if (missing == 0 || now - last_arrival >= timeout)
            {
                return missing;
            }
            hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

#if defined(HPX_HAVE_FORCE_DISCONNECT)
    // Invoked by detail::locality_lost for every lost locality, also for one
    // that hpx::force_disconnect removed: the parcelports have dropped that
    // one already. A loss may be recorded while no runtime runs (between two
    // runtimes in one process) or while it stops, there is nothing to do then.
    void parcelhandler::on_locality_lost(std::uint32_t const id)
    {
        if (hpx::get_runtime_ptr() == nullptr ||
            hpx::is_stopped_or_shutting_down() ||
            get_parcel_handler().locality_was_disconnected(id))
        {
            return;
        }

        // On a thread of its own: finding the endpoints may ask AGAS, and a
        // parcelport may take a while. detail::locality_lost abandons the
        // calls to the lost locality only after it has invoked the handlers
        // like this one, which mustn't have to wait for either, nor be kept
        // from it by an error here.
        hpx::detail::try_catch_exception_ptr(
            [id] {
                hpx::post(
                    [id] { get_parcel_handler().tell_locality_fenced(id); });
            },
            [id](std::exception_ptr const& ep) {
                detail::log_error([&] {
                    return hpx::util::format(
                        "parcelhandler::on_locality_lost: the parcelports "
                        "can't be told that locality {} was fenced: {}",
                        id, hpx::get_error_what(ep));
                });
            });
    }

    void parcelhandler::tell_locality_fenced(std::uint32_t const id)
    {
        // An error isn't fatal: the parcelports still find out by themselves.
        auto const log_error = [id](std::string const& what,
                                   std::exception_ptr const& ep) {
            detail::log_error([&] {
                return hpx::util::format(
                    "parcelhandler::tell_locality_fenced: failed to tell {} "
                    "that locality {} was fenced: {}",
                    what, id, hpx::get_error_what(ep));
            });
        };

        // The endpoints the parcelports know it by. They are known here if
        // anything was sent to it, AGAS isn't asked then.
        std::shared_ptr<endpoints_type const> endpoints;
        hpx::detail::try_catch_exception_ptr(
            [&] {
                endpoints = agas::resolve_locality(
                    naming::get_gid_from_locality_id(id));
            },
            [&](std::exception_ptr const& ep) {
                log_error("the parcelports", ep);
            });
        if (!endpoints)
        {
            return;
        }

        for (auto const& pp : pports_)
        {
            // Nothing to tell anymore once the locality has joined again or
            // hpx::force_disconnect has removed it.
            if (!detail::was_locality_lost(id) || locality_was_disconnected(id))
            {
                return;
            }

            // inactive parcelports have no connections
            locality const loc = find_endpoint(*endpoints, pp.second->type());
            if (pp.first <= 0 || !loc)
            {
                continue;
            }

            hpx::detail::try_catch_exception_ptr(
                [&] { pp.second->locality_fenced(loc); },
                [&](std::exception_ptr const& ep) {
                    // the others are told still
                    log_error(pp.second->type(), ep);
                });
        }
    }
#endif

    bool parcelhandler::locality_was_disconnected(std::uint32_t const id) const
    {
        std::lock_guard<mutex_type> l(mtx_);
        return disconnected_localities_.contains(id);
    }

    ///////////////////////////////////////////////////////////////////////////
    bool parcelhandler::do_background_work(std::size_t const num_thread,
        bool const stop_buffering, parcelport_background_mode const mode)
    {
        bool did_some_work = false;
        if (!is_networking_enabled_)
        {
            return did_some_work;
        }

        // the device conduit moves data next to the parcelports
        if (device_conduit* conduit = get_device_conduit())
        {
            did_some_work = conduit->background_work();
        }

        LPT_(debug).format(
            "parcelhandler::do_background_work: thread {}, mode {}", num_thread,
            get_parcelport_background_mode_name(mode));

        // flush all parcel buffers
        if (0 == num_thread &&
            (mode & parcelport_background_mode::flush_buffers))
        {
            std::unique_lock<mutex_type> l(handlers_mtx_, std::try_to_lock);

            if (l.owns_lock() && !handlers_.empty())
            {
                using parcelset::policies::message_handler;
                constexpr message_handler::flush_mode flush_mode =
                    message_handler::flush_mode_background_work;

                message_handler_map handlers = handlers_;
                unlock_guard<std::unique_lock<mutex_type>> ul(l);

                for (auto& handler : handlers | std::views::values)
                {
                    if (handler)
                    {
                        did_some_work =
                            handler->flush(flush_mode, stop_buffering) ||
                            did_some_work;
                    }
                }

                // a handler removed meanwhile is released here, before the
                // lock is taken again
                handlers.clear();
            }
        }

        // make sure all pending parcels are being handled
        for (pports_type::value_type const& pp : pports_)
        {
            if (pp.first > 0)
            {
                did_some_work =
                    pp.second->do_background_work(num_thread, mode) ||
                    did_some_work;
            }
        }

        return did_some_work;
    }

    void parcelhandler::flush_parcels() const
    {
        if (is_networking_enabled_)
        {
            // now flush all parcel ports to be shut down
            for (pports_type::value_type const& pp : pports_)
            {
                if (pp.first > 0)
                {
                    pp.second->flush_parcels();
                }
            }
        }
    }

    void parcelhandler::stop(bool const blocking)
    {
        // now stop all parcel ports
        for (pports_type::value_type const& pp : pports_)
        {
            if (pp.first > 0)
            {
                pp.second->stop(blocking);
            }
        }

        // Release all message handlers after unlocking, see remove_handler.
        message_handler_map handlers;
        {
            std::scoped_lock<mutex_type> l(handlers_mtx_);
            handlers.swap(handlers_);
        }
    }

    bool parcelhandler::get_raw_remote_localities(
        std::vector<naming::gid_type>& locality_ids,
        components::component_type const type, error_code& ec)
    {
        std::vector<naming::gid_type> allprefixes;
        bool const result = get_raw_localities(allprefixes, type, ec);
        if (ec || !result)
            return false;

        std::ranges::remove_copy(allprefixes, std::back_inserter(locality_ids),
            agas::get_locality());

        return !locality_ids.empty();
    }

    bool parcelhandler::get_raw_localities(
        std::vector<naming::gid_type>& locality_ids,
        components::component_type const type, error_code&)
    {
        std::vector<std::uint32_t> const ids = agas::get_all_locality_ids(type);

        locality_ids.clear();
        locality_ids.reserve(ids.size());
        for (auto const& id : ids)
        {
            locality_ids.emplace_back(naming::get_gid_from_locality_id(id));
        }

        return !locality_ids.empty();
    }

    void parcelhandler::reachability_changed(parcelport& pp)
    {
        // The parcelports that come after pp in the order they are tried in
        // (see find_appropriate_destination). They don't change anymore once
        // they run, the lock is taken as for any traversal (see
        // on_start_thread).
        std::vector<parcelport const*> later;
        {
            std::lock_guard<std::mutex> l(pports_mtx_);
            bool after = false;
            for (auto const& [idx, p] : pports_)
            {
                if (after)
                {
                    later.push_back(p.get());
                }
                else if (p.get() == &pp)
                {
                    after = true;
                }
            }
        }

        // the localities that pp doesn't reach anymore
        std::vector<std::uint32_t> lost;
        {
            std::lock_guard<mutex_type> l(destinations_mtx_);
            destinations_.erase([&](auto const& entry) {
                auto const& [chosen, endpoint] = *entry.second;
                if (chosen.get() == &pp)
                {
                    // destinations are kept only once all parcelports can be
                    // used (true)
                    if (pp.can_connect(endpoint, true))
                    {
                        return false;
                    }
                    lost.push_back(entry.first);
                    return true;
                }
                // pp is preferred to this one, and may reach the locality now
                return std::ranges::find(later, chosen.get()) != later.end();
            });

            // a choice that is being made concurrently, with what pp could
            // reach before, isn't kept either (see
            // find_appropriate_destination)
            ++destinations_removed_;
        }

#if defined(HPX_HAVE_FORCE_DISCONNECT)
        // A locality that pp has lost may have died: failure detection can
        // look at it at once. Only those whose parcels went through pp are
        // known here without asking AGAS, which this may not do on a thread
        // that progresses a transport. Failure detection finds the others in
        // its own time.
        for (std::uint32_t const id : lost)
        {
            detail::locality_suspected(id);
        }
#endif
    }

    void parcelhandler::resend_parcels(parcelport& from,
        std::vector<parcel>&& parcels,
        std::vector<write_handler_type>&& handlers,
        std::error_code const& ec) noexcept
    {
        HPX_ASSERT(parcels.size() == handlers.size());
        if (parcels.empty())
        {
            return;
        }

        auto const is_gone = [this, id = parcels[0].destination_locality_id()] {
#if defined(HPX_HAVE_FORCE_DISCONNECT)
            // nobody waits for the results of a fenced locality anymore, and
            // connecting to a dead one may take long
            if (detail::was_locality_lost(id))
            {
                return true;
            }
#endif
            return locality_was_disconnected(id);
        };

        if (is_gone() || hpx::is_stopped() ||
            !hpx::threads::threadmanager_is(hpx::state::running))
        {
            detail::complete_with_error(parcels, handlers, ec);
            return;
        }

        // On a thread of its own: the parcelport may call this while it
        // progresses its transport, and finding the endpoints of the locality
        // may ask AGAS.
        reschedule_send(
            "parcelhandler::resend_parcels", HPX_MOVE(parcels),
            HPX_MOVE(handlers),
            [this, &from, ec, is_gone](std::vector<parcel>&& parcels,
                std::vector<write_handler_type>&& handlers) {
                destination_ptr destination;
                hpx::detail::try_catch_exception_ptr(
                    [&] {
                        // the parcelport may not have told yet that it has
                        // lost the locality: the choice kept is forgotten
                        reachability_changed(from);
                        destination = find_appropriate_destination(
                            parcels[0].addr().locality_);
                    },
                    [](std::exception_ptr const& ep) {
                        // no other parcelport reaches the locality
                        LPT_(info).format("parcelhandler::resend_parcels: {}",
                            hpx::get_error_what(ep));
                    });

                // it may have been fenced while this thread was waiting
                if (!destination || destination->first.get() == &from ||
                    is_gone())
                {
                    detail::complete_with_error(parcels, handlers, ec);
                    return;
                }

                LPT_(info).format(
                    "parcelhandler::resend_parcels: sending {} parcel(s) "
                    "queued by {} through {}",
                    parcels.size(), from.type(), destination->first->type());

                // The other parcelport preprocesses the parcels again, for
                // its own way of sending them. What the first one prepared is
                // given back: the credits split for the ids in the parcels,
                // and the host copies of device memory.
                for (parcel const& p : parcels)
                {
                    serialization::detail::preprocess_gid_types::return_credits(
                        p.move_split_gids());
                    p.set_keep_alive({});
                }

                // Inform termination detection, as for any message sent: it
                // sees the parcels in the queue of a parcelport only, and may
                // have looked while they were in none.
                if (!std::ranges::all_of(
                        parcels, &parcel::does_termination_detection))
                {
                    hpx::detail::dijkstra_make_black();
                }

                destination->first->put_parcels(
                    destination->second, HPX_MOVE(parcels), HPX_MOVE(handlers));
            },
            threads::thread_priority::normal,
            threads::thread_stacksize::medium);
    }

    parcelhandler::destination_ptr parcelhandler::find_appropriate_destination(
        naming::gid_type const& dest_gid)
    {
        std::uint32_t const id = naming::get_locality_id_from_gid(dest_gid);

        // while this is false, only the bootstrap parcelport may be used
        bool const use_alternative_parcelports = use_alternative_parcelports_;
        std::uint64_t removed = 0;
        if (use_alternative_parcelports)
        {
            destination_ptr destination;
            std::lock_guard<mutex_type> l(destinations_mtx_);
            if (destinations_.get_entry(id, destination))
            {
                return destination;
            }
            removed = destinations_removed_;
        }

        // The endpoints are held through a shared pointer: the AGAS cache
        // entry they come from may be erased concurrently once the
        // destination disconnects. resolve_locality throws if the locality
        // can't be resolved, a null result is treated as no endpoints anyway
        // (and reported below as no usable parcelport).
        std::shared_ptr<endpoints_type const> const dest_endpoints_ptr =
            agas::resolve_locality(dest_gid);
        static endpoints_type const no_endpoints;
        endpoints_type const& dest_endpoints =
            dest_endpoints_ptr ? *dest_endpoints_ptr : no_endpoints;

        // what the destination's endpoints can do, for the device conduit
        detail::record_destination_capabilities(id, dest_endpoints);

        for (auto& [idx, pp] : pports_)
        {
            if (idx > 0)
            {
                if (locality const& dest =
                        find_endpoint(dest_endpoints, pp->type());
                    dest && pp->can_connect(dest, use_alternative_parcelports))
                {
                    auto destination =
                        std::make_shared<destination_type const>(pp, dest);
                    if (use_alternative_parcelports)
                    {
                        // not if the locality may have been removed meanwhile
                        std::lock_guard<mutex_type> l(destinations_mtx_);
                        if (removed == destinations_removed_)
                        {
                            destinations_.insert(id, destination);
                        }
                    }
                    return destination;
                }
            }
        }

        std::ostringstream strm;
        strm << "target locality: " << dest_gid << "\n";
        strm << "available destination endpoints:\n" << dest_endpoints << "\n";
        strm << "available parcelports:\n";
        for (auto const& pp : pports_ | std::views::values)
        {
            list_parcelport(strm, pp->type(), pp->priority(),
                pp == get_bootstrap_parcelport());
            strm << "\t [" << pp->here() << "]\n";
        }

        HPX_THROW_EXCEPTION(hpx::error::network_error,
            "parcelhandler::find_appropriate_destination",
            "The locality gid cannot be resolved to a valid endpoint. "
            "No valid parcelport configured. Detailed information:\n{}",
            strm.str());
    }

    locality parcelhandler::find_endpoint(
        endpoints_type const& eps, std::string const& name)
    {
        if (auto const it = eps.find(name); it != eps.end())
            return it->second;
        return {};
    }

    // Return the reference to an existing io_service
    util::io_service_pool* parcelhandler::get_thread_pool(
        char const* name) const
    {
        util::io_service_pool* result = nullptr;
        for (auto const& pp : pports_ | std::views::values)
        {
            result = pp->get_thread_pool(name);
            if (result)
                return result;
        }
        return result;
    }

    namespace detail {

        static void parcel_sent_handler(
            parcelhandler::write_handler_type const& f,    //-V669
            std::error_code const& ec, parcelset::parcel const& p)
        {
            // inform termination detection of a sent message
            if (!p.does_termination_detection())
            {
                hpx::detail::dijkstra_make_black();
            }

            // invoke the original handler
            f(ec, p);

            HPX_TRACING_MARK_EVENT("send_parcel");

#if defined(HPX_HAVE_PARCEL_PROFILING)
            hpx::tracing::send_parcel(p.parcel_id().get_msb(),
                p.parcel_id().get_lsb(), p.size(), p.destination_locality_id());
#endif
        }

        // The handler of a parcel that AGAS routes. agas::route sends a parcel
        // of its own (that of the route action), and its write handler gets
        // that parcel. If the send fails, f gets p instead: p's continuation
        // is the one to tell (see invoke_if_not_default_handler), the route
        // action has none. If the send succeeds, f gets the parcel the handler
        // was given: p may be worked on by another thread already (if it was
        // routed here).
        //
        // f is copied, not moved: if making the new handler throws, the
        // caller's f is still there to be completed with the error.
        write_handler_type route_write_handler(
            parcelset::parcel const& p, write_handler_type const& f)
        {
            return [p, f](std::error_code const& ec,
                       parcelset::parcel const& routed) {
                f(ec, ec ? p : routed);
            };
        }

        // Report the error of a send that nobody handles (std::cerr, and the
        // log), with the information default_write_handler would have thrown.
        void report_unhandled_send_error(
            std::error_code const& ec, parcel const& p) noexcept
        {
            hpx::detail::try_catch_exception_ptr(
                [&] {
                    // the parcel goes into the auxinfo of the exception, as
                    // default_write_handler would have it
                    detail::report_and_log_error(
                        hpx::detail::get_exception(hpx::exception(ec),
                            "parcelhandler::invoke_if_not_default_handler",
                            __FILE__, __LINE__, parcelset::dump_parcel(p)),
                        [&] {
                            return hpx::util::format(
                                "parcelhandler: sending a parcel failed, and "
                                "the error wasn't handled: {}, {}",
                                ec.message(), parcelset::dump_parcel(p));
                        });
                },
                [&](std::exception_ptr const& ep) {
                    // making the exception failed
                    detail::log_error([&] {
                        return hpx::util::format(
                            "parcelhandler: sending a parcel failed ({}), "
                            "and reporting it failed: {}",
                            ec.message(), hpx::get_error_what(ep));
                    });
                });
        }

        // Pass the error of a failed send to those who wait for the parcel: the
        // LCO it carries a value to, and the LCO of its continuation. If there
        // is none, report the error if it wasn't handled (see
        // invoke_if_not_default_handler). Runs on a thread of its own, nothing
        // may leave here.
        void pass_on_send_error(
            std::error_code const& ec, parcel& p, bool const handled) noexcept
        {
            hpx::detail::try_catch_exception_ptr(
                [&] {
                    // nobody can be found through an empty parcel
                    if (!p)
                    {
                        if (!handled)
                        {
                            report_unhandled_send_error(ec, p);
                        }
                        return;
                    }

                    // Each one is told on its own: a failure doesn't keep the
                    // other one waiting. It counts as told, the failure is
                    // reported.
                    auto const tell = [&](auto&& trigger) -> bool {
                        return hpx::detail::try_catch_exception_ptr(
                            trigger, [&](std::exception_ptr const& ep) {
                                report_and_log_error(ep, [&] {
                                    return hpx::util::format(
                                        "parcelhandler: sending a parcel "
                                        "failed ({}), and passing the error on "
                                        "failed: {}, {}",
                                        ec.message(), hpx::get_error_what(ep),
                                        parcelset::dump_parcel(p));
                                });
                                return true;
                            });
                    };

                    bool const lost = is_locality_lost_error(ec) ||
                        parcelset::locality_was_disconnected(
                            p.destination_locality_id());
                    std::exception_ptr const e = make_send_error(ec, p,
                        "parcelhandler::invoke_if_not_default_handler", lost);

                    // An LCO that waits for the value in this parcel can only
                    // be told if its locality is still there.
                    bool const told_destination = !lost &&
                        tell([&] { return p.trigger_destination_error(e); });
                    bool const told_continuation =
                        tell([&] { return p.trigger_continuation_error(e); });

                    if (!told_destination && !told_continuation && !handled)
                    {
                        report_unhandled_send_error(ec, p);
                    }
                },
                [&](std::exception_ptr const& ep) {
                    // making the exception failed
                    report_and_log_error(ep, [&] {
                        return hpx::util::format(
                            "parcelhandler: sending a parcel failed ({}), and "
                            "handling the error failed: {}",
                            ec.message(), hpx::get_error_what(ep));
                    });
                });
        }
    }    // namespace detail

    void parcelhandler::invoke_if_not_default_handler(
        write_handler_type const& f, std::error_code const& ec, parcel const& p,
        bool const handled)
    {
        using parcel_write_handler_function_type =
            void (*)(std::error_code const&, parcel const&);

        if (f)
        {
            auto const target = f.target<parcel_write_handler_function_type>();
            if (target == nullptr || *target != &default_write_handler)
            {
                f(ec, p);
                return;
            }
        }

        // No handler was given (put_parcel(parcel)), or it is
        // default_write_handler, which isn't run: the caller has already run
        // the installed parcel write handler, which is what it would run
        // first. Its other part, rethrowing an error that handler hasn't
        // taken, would end the program, as this may run on a thread of the
        // parcelport, and the sender doesn't wait for this parcel.
        //
        // 'ec' can report an error the installed handler has handled: a
        // destination that went away is passed on as such in any case (see
        // write_handler_error_code), for those that wait for a reply.
        if (!ec)
        {
            return;
        }

        // A parcel whose action has a continuation is still waited for, by the
        // LCO the continuation targets (usually the future of a call on
        // another locality). If this locality forwarded the parcel (AGAS
        // routes the parcels of an object to the locality it lives on), the
        // caller's own send succeeded, and only this locality knows that the
        // parcel is lost: the error goes to that LCO, as the error of an
        // action that fails does (see parcel::trigger_continuation_error).
        // The same holds for a parcel that sets the value of an LCO: the LCO
        // gets the error instead, unless its locality is lost (see
        // parcel::trigger_destination_error). If nobody waits for the parcel,
        // an error that wasn't handled is reported.
        //
        // Limit: builds with HPX_WITH_FORCE_DISCONNECT report a lost
        // destination also after a message was written, if its
        // acknowledgment doesn't arrive. The receiver may have run the action
        // and sent its result by then, and the LCO gets the error after the
        // result (a promise_lco may be gone already). Telling such an error
        // from one before the write would need the parcelports to report
        // them differently.
        //
        // Sending the error runs arbitrary code (it may wait for AGAS), which
        // mustn't happen on a thread of the parcelport, or inside a send that
        // completes its parcels right away: it is done on a thread of its own.
        // If no thread can be made (the runtime is stopping), the error is
        // only reported, if it wasn't handled.
        hpx::detail::try_catch_exception_ptr(
            [&] {
                if (!hpx::is_stopped() &&
                    hpx::threads::threadmanager_is(hpx::state::running))
                {
                    error_code thread_ec(throwmode::lightweight);
                    reschedule_parcel_send(
                        "parcelhandler::pass_on_send_error",
                        // a non-const copy: sending the error moves the
                        // credits of the continuation's id
                        [ec, p = parcel(p), handled]() mutable {
                            detail::pass_on_send_error(ec, p, handled);
                        },
                        thread_ec);
                    if (!thread_ec)
                    {
                        return;
                    }
                }

                if (!handled)
                {
                    detail::report_unhandled_send_error(ec, p);
                }
            },
            [&](std::exception_ptr const& ep) {
                // the error of the send is lost
                detail::log_error([&] {
                    return hpx::util::format(
                        "parcelhandler: sending a parcel failed ({}), and "
                        "handling the error failed: {}, {}",
                        ec.message(), hpx::get_error_what(ep),
                        parcelset::dump_parcel(p));
                });
            });
    }

    write_handler_type parcelhandler::make_write_handler(write_handler_type f)
    {
        // The installed parcel write handler sees every completed send first.
        // f gets the outcome then (see write_handler_error_code). Without f,
        // an error goes to those who wait for the parcel (the LCO it sets, the
        // continuation of its action), else it is reported if the installed
        // handler didn't take it (see invoke_if_not_default_handler).
        return [this, f = HPX_MOVE(f)](
                   std::error_code const& ec, parcel const& p) {
            // This runs on a thread of the parcelport, or on the sender's
            // thread if the send failed early: an exception from either handler
            // can't go anywhere, it is reported instead. Each is guarded on its
            // own: if the installed handler throws, the error is still passed
            // on to f (or the continuation), as one it didn't handle.
            auto const report = [&](std::exception_ptr const& ep) {
                detail::report_and_log_error(ep, [&] {
                    return hpx::util::format(
                        "parcelhandler: the write handler of {} threw: {}",
                        parcelset::dump_parcel(p), hpx::get_error_what(ep));
                });
            };

            bool const handled = hpx::detail::try_catch_exception_ptr(
                [&] { return invoke_write_handler(ec, p); },
                [&](std::exception_ptr const& ep) {
                    report(ep);
                    return false;
                });

            hpx::detail::try_catch_exception_ptr(
                [&] {
                    invoke_if_not_default_handler(
                        f, write_handler_error_code(ec, handled), p, handled);
                },
                report);

            // (an empty parcel has no id)
            if (p)
            {
                LPT_(debug).format(
                    "parcelhandler::put_parcel: handled: {}", p.parcel_id());
            }
        };
    }

    void parcelhandler::put_parcel(parcelset::parcel p) noexcept
    {
        put_parcel(HPX_MOVE(p), write_handler_type());
    }

    void parcelhandler::put_parcel(
        parcelset::parcel p, write_handler_type f) noexcept
    {
        LPT_(debug).format(
            "parcelhandler::put_parcel: submitted: {}", p.parcel_id());

        // inform termination detection of a sent message
        if (!p.does_termination_detection())
        {
            hpx::detail::dijkstra_make_black();
        }

        put_parcel_impl(HPX_MOVE(p), make_write_handler(HPX_MOVE(f)));
    }

    void parcelhandler::put_parcel_impl(
        parcel&& p, write_handler_type&& f) noexcept
    {
        HPX_ASSERT(is_networking_enabled_);

        // Nothing here throws: whatever goes wrong before the parcel is handed
        // on is reported through its handler, as the parcelports and the
        // message handlers do once they have it.
        hpx::detail::try_catch_exception_ptr(
            [&] {
                // if this isn't an HPX thread, the stack space check will
                // return false
                if (!this_thread::has_sufficient_stack_space() &&
                    hpx::threads::threadmanager_is(hpx::state::running))
                {
                    LPT_(debug).format(
                        "parcelhandler::put_parcel_impl: reschedule: {}",
                        p.parcel_id());

                    // reschedule the send as an HPX thread to avoid hangs
                    reschedule_send(
                        "parcelhandler::put_parcel", HPX_MOVE(p), HPX_MOVE(f),
                        [this](parcel&& p, write_handler_type&& f) {
                            put_parcel_impl(HPX_MOVE(p), HPX_MOVE(f));
                        },
                        threads::thread_priority::boost,
                        threads::thread_stacksize::medium);
                    return;
                }

                if (destination_ptr const dest =
                        dispatch_parcel(p, f, initialize_parcel(p)))
                {
                    dest->first->put_parcel(
                        dest->second, HPX_MOVE(p), HPX_MOVE(f));
                }
            },
            [&](std::exception_ptr const& ep) {
                detail::complete_with_error(p, f, ep);
            });
    }

    void route_migrated_parcel(parcel p) noexcept
    {
        // the handler keeps p, and gets it if the send fails
        write_handler_type f;

        hpx::detail::try_catch_exception_ptr(
            [&] {
                // the object isn't there anymore, the locality that manages its
                // id fills in the new address
                p.addr() = naming::address();

                std::uint32_t const sender = p.counted_by();
                p.set_counted_by(naming::invalid_locality_id);

                f = detail::route_write_handler(
                    p, &detail::parcel_route_handler);
                agas::route(
                    parcel(p), HPX_MOVE(f), threads::thread_priority::normal);

                if (sender != naming::invalid_locality_id)
                {
                    get_parcel_handler().object_parcel_received(sender);
                }
            },
            [&](std::exception_ptr const& ep) {
                detail::complete_with_error(p, f, ep);
            });
    }

    namespace {

        // Tell the call that waits for the result where its parcel goes
        void set_call_target([[maybe_unused]] parcel const& p,
            [[maybe_unused]] std::uint32_t const locality_id)
        {
#if defined(HPX_HAVE_FORCE_DISCONNECT)
            // the call of a parcel that is forwarded waits on another locality
            naming::gid_type const reply_id = p.continuation_id();
            if (reply_id &&
                naming::get_locality_id_from_gid(reply_id) ==
                    agas::get_locality_id())
            {
                detail::call_was_sent(reply_id, p.destination(), locality_id);
            }
#endif
        }
    }    // namespace

    bool route_if_disconnected(parcel& p, write_handler_type& f)
    {
        // only parcels for objects that can be migrated are counted
        if (p.counted_by() == naming::invalid_locality_id)
        {
            return false;
        }

        std::uint32_t const id = p.destination_locality_id();
        bool gone = locality_was_disconnected(id);
#if defined(HPX_HAVE_FORCE_DISCONNECT)
        // if somebody waits for the result, they get an error already
        if (detail::was_locality_lost(id))
        {
            gone = !p.continuation_id();
        }
#endif
        if (!gone)
        {
            return false;
        }

        // the ids in the arguments are prepared again when it is routed
        serialization::detail::preprocess_gid_types::return_credits(
            p.move_split_gids());

        set_call_target(p, naming::invalid_locality_id);
        p.addr() = naming::address();
        p.set_counted_by(naming::invalid_locality_id);

        f = detail::route_write_handler(p, f);
        agas::route(parcel(p), HPX_MOVE(f));
        return true;
    }

    bool parcelhandler::initialize_parcel(parcel& p)
    {
        [[maybe_unused]] bool const is_new = init_parcel(p);

        naming::address& addr = p.addr();
        bool resolved_locally =
            addr || agas::resolve_local(p.destination(), addr);

        std::uint32_t const here = agas::get_locality_id();
        if (naming::gid_type const& id = p.destination(); resolved_locally &&
            naming::detail::is_migratable(id) &&
            p.destination_locality_id() != here)
        {
            // Do this first: if the locality is lost right after the check
            // below, the call is completed with an error.
            set_call_target(p, p.destination_locality_id());

            // Don't use a cached address on a locality that is about to leave
            // or was lost, the parcel is routed then. The locality managing the
            // id knows the current address.
            if (count_object_parcel(p.destination_locality_id()))
            {
                p.set_counted_by(here);
            }
            else if (naming::get_locality_id_from_gid(id) != here)
            {
                set_call_target(p, naming::invalid_locality_id);
                addr = naming::address();
                resolved_locally = false;
            }
        }

#if defined(HPX_HAVE_PARCEL_PROFILING)
        // Report a parcel that was given a new id. A parcel that is routed
        // through AGAS keeps its id, so that it is reported only once, by the
        // locality that created it. This is done after trying to resolve the
        // address: the target is the locality the parcel is sent to, for a
        // routed parcel the one that created the id of the destination.
        if (is_new)
        {
            hpx::tracing::parcel_created(p.parcel_id().get_msb(),
                p.parcel_id().get_lsb(), p.get_action_name(),
                p.destination_locality_id(),
                reinterpret_cast<std::uint64_t>(
                    p.get_parent_thread_id().get()));
        }
#endif

        return resolved_locally;
    }

    parcelhandler::destination_ptr parcelhandler::dispatch_parcel(parcel& p,
        write_handler_type& f, bool const resolved_locally,
        destination_ptr destination)
    {
        if (!resolved_locally)
        {
            f = detail::route_write_handler(p, f);
        }
        f = hpx::bind_front(&detail::parcel_sent_handler, HPX_MOVE(f));

        // The address is locally unknown, route the parcel to the AGAS
        // managing the destination. Routing takes the parcel by value: it is
        // given a copy, the error needs the original if routing throws.
        if (!resolved_locally)
        {
            ++count_routed_;
            agas::route(parcel(p), HPX_MOVE(f));
            return {};
        }

        // The address was resolved locally, the parcel goes directly to the
        // destination (one that was disconnected throws, the handler gets that
        // error).
        if (!destination)
        {
            destination = find_appropriate_destination(p.addr().locality_);
        }

        // dispatch to the message handler which is associated with the
        // encapsulated action
        if (load_message_handlers_ && !hpx::is_stopped_or_shutting_down())
        {
            // mh keeps the handler alive until it has taken the parcel: the
            // destination may be disconnected in the meantime, which removes
            // the handler
            if (std::shared_ptr<policies::message_handler> const mh =
                    p.get_message_handler(destination->second))
            {
                mh->put_parcel(destination->second, HPX_MOVE(p), HPX_MOVE(f));
                return {};
            }
        }
        return destination;
    }

    void parcelhandler::put_parcels(std::vector<parcel> parcels) noexcept
    {
        std::vector<write_handler_type> funcs(parcels.size());
        put_parcels(HPX_MOVE(parcels), HPX_MOVE(funcs));
    }

    void parcelhandler::put_parcels(std::vector<parcel> parcels,
        std::vector<write_handler_type> funcs) noexcept
    {
        HPX_ASSERT(parcels.size() == funcs.size());

        LPT_(debug).format("parcelhandler::put_parcels: submitted: {} parcels",
            parcels.size());

        // inform termination detection of a sent message
        for (auto const& p : parcels)
        {
            if (!p.does_termination_detection())
            {
                hpx::detail::dijkstra_make_black();
                break;
            }
        }

        for (auto& f : funcs)
        {
            f = make_write_handler(HPX_MOVE(f));
        }

        put_parcels_impl(HPX_MOVE(parcels), HPX_MOVE(funcs));
    }

    void parcelhandler::put_parcels_impl(std::vector<parcel>&& parcels,
        std::vector<write_handler_type>&& handlers) noexcept
    {
        HPX_ASSERT(is_networking_enabled_);
        HPX_ASSERT(parcels.size() == handlers.size());

        // As put_parcel_impl: nothing here throws, the parcels get their
        // errors through their handlers. Until the loop below takes them one
        // by one, a failure concerns all of them.
        hpx::detail::try_catch_exception_ptr(
            [&] {
                // if this isn't an HPX thread, the stack space check will
                // return false
                if (!this_thread::has_sufficient_stack_space() &&
                    hpx::threads::threadmanager_is(hpx::state::running))
                {
                    LPT_(debug).format(
                        "parcelhandler::put_parcels_impl: rescheduling: {}",
                        parcels.size());

                    // as in put_parcel_impl
                    reschedule_send(
                        "parcelhandler::put_parcels", HPX_MOVE(parcels),
                        HPX_MOVE(handlers),
                        [this](std::vector<parcel>&& parcels,
                            std::vector<write_handler_type>&& handlers) {
                            put_parcels_impl(
                                HPX_MOVE(parcels), HPX_MOVE(handlers));
                        },
                        threads::thread_priority::boost,
                        threads::thread_stacksize::medium);
                    return;
                }

                put_parcels_resolved(parcels, handlers);
            },
            [&](std::exception_ptr const& ep) {
                detail::complete_with_error(parcels, handlers, ep);
            });
    }

    void parcelhandler::put_parcels_resolved(
        std::vector<parcel>& parcels, std::vector<write_handler_type>& handlers)
    {
        std::size_t const num_parcels = parcels.size();

        // partition parcels depending on whether their destination can be
        // resolved locally
        std::vector<char> resolved(num_parcels, 1);
        for (std::size_t i = 0; i != num_parcels; ++i)
        {
            resolved[i] = initialize_parcel(parcels[i]) ? 1 : 0;
        }

        for (std::size_t i = 1; i < num_parcels; ++i)
        {
            if (parcels[0].destination_locality() !=
                parcels[i].destination_locality())
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "parcelhandler::put_parcels",
                    "mismatched destinations, all parcels are expected to "
                    "target the same locality");
            }
        }

        std::vector<parcel> resolved_parcels;
        resolved_parcels.reserve(num_parcels);
        std::vector<write_handler_type> resolved_handlers;
        resolved_handlers.reserve(num_parcels);
        destination_ptr resolved_dest;

        // From here on, each parcel is taken care of on its own: one that
        // fails gets its error, the others are still sent.
        for (std::size_t i = 0; i != num_parcels; ++i)
        {
            parcel& p = parcels[i];
            write_handler_type& f = handlers[i];

            hpx::detail::try_catch_exception_ptr(
                [&] {
                    // All parcels go to the same locality, those that are sent
                    // together through one parcelport: it is chosen once. What
                    // it reaches may change meanwhile (see
                    // reachability_changed), choosing again could give
                    // another one.
                    destination_ptr destination =
                        dispatch_parcel(p, f, resolved[i] != 0, resolved_dest);
                    if (!destination)
                    {
                        return;    // it was routed, or a message handler has it
                    }

                    // the space is reserved, this doesn't throw
                    resolved_parcels.emplace_back(HPX_MOVE(p));
                    resolved_handlers.emplace_back(HPX_MOVE(f));
                    resolved_dest = HPX_MOVE(destination);
                },
                [&](std::exception_ptr const& ep) {
                    detail::complete_with_error(p, f, ep);
                });
        }

        // the parcels that have been resolved locally go together
        if (!resolved_parcels.empty())
        {
            HPX_ASSERT(resolved_dest);
            resolved_dest->first->put_parcels(resolved_dest->second,
                HPX_MOVE(resolved_parcels), HPX_MOVE(resolved_handlers));
        }
    }

    bool parcelhandler::invoke_write_handler(
        std::error_code const& ec, parcel const& p) const
    {
        if (parcel_write_handler_type f = write_handler_; f)
        {
            return f(ec, p);
        }
        return false;
    }

    ///////////////////////////////////////////////////////////////////////////
    std::int64_t parcelhandler::get_outgoing_queue_length(
        bool const reset) const
    {
        std::int64_t parcel_count = 0;
        for (auto const& port : pports_ | std::views::values)
        {
            parcel_count += port->get_pending_parcels_count(reset);
        }
        return parcel_count;
    }

    ///////////////////////////////////////////////////////////////////////////
    std::shared_ptr<policies::message_handler>
    parcelhandler::get_message_handler(char const* action,
        char const* message_handler_type, std::size_t const num_messages,
        std::size_t const interval, locality const& loc, error_code& ec)
    {
        if (!is_networking_enabled_)
        {
            return nullptr;
        }

        std::pair<locality const&, std::string_view> const key(loc, action);

        std::unique_lock<mutex_type> l(handlers_mtx_);
        auto it = handlers_.find(key);
        if (it == handlers_.end())
        {
            std::shared_ptr<policies::message_handler> p;

            {
                // Just ignore the handlers_mtx_ while checking. We need to hold
                // the lock here to avoid multiple registrations that happens
                // right now in the parcel coalescing plugin
                [[maybe_unused]] hpx::util::ignore_while_checking const il(&l);

                p.reset(hpx::create_message_handler(message_handler_type,
                    action, find_parcelport(loc.type()), num_messages, interval,
                    ec));
            }

            it = handlers_.find(key);
            if (it != handlers_.end())
            {
                // if some other thread has created the entry in the meantime
                // (the entry may be removed once the lock is released)
                std::shared_ptr<policies::message_handler> existing =
                    it->second;
                l.unlock();
                if (&ec != &throws)
                {
                    if (existing)
                        ec = make_success_code();
                    else
                        ec = make_error_code(
                            hpx::error::bad_parameter, throwmode::lightweight);
                }
                return existing;
            }

            if (ec || !p)
            {
                // insert an empty entry into the map to avoid trying to create
                // this handler again
                p.reset();
                std::pair<message_handler_map::iterator, bool> const r =
                    handlers_.emplace(handler_key_type(loc, action), p);

                l.unlock();
                if (!r.second)
                {
                    HPX_THROWS_IF(ec, hpx::error::internal_server_error,
                        "parcelhandler::get_message_handler",
                        "could not store empty message handler");
                    return nullptr;
                }
                return nullptr;    // no message handler available
            }

            std::pair<message_handler_map::iterator, bool> const r =
                handlers_.emplace(handler_key_type(loc, action), p);

            l.unlock();
            if (!r.second)
            {
                HPX_THROWS_IF(ec, hpx::error::internal_server_error,
                    "parcelhandler::get_message_handler",
                    "could not store newly created message handler");
                return nullptr;
            }

            if (&ec != &throws)
                ec = make_success_code();

            return p;
        }

        if (!it->second)
        {
            l.unlock();
            if (&ec != &throws)
            {
                ec = make_error_code(
                    hpx::error::bad_parameter, throwmode::lightweight);
            }
            else
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "parcelhandler::get_message_handler",
                    "couldn't find an appropriate message handler");
            }
            return nullptr;    // no message handler available
        }

        // remove_handler and stop may drop the entry once the lock is released
        std::shared_ptr<policies::message_handler> handler = it->second;
        l.unlock();

        if (&ec != &throws)
            ec = make_success_code();

        return handler;
    }

    ///////////////////////////////////////////////////////////////////////////
    std::string parcelhandler::get_locality_name() const
    {
        for (pports_type::value_type const& pp : pports_)
        {
            if (pp.first > 0)
            {
                std::string name = pp.second->get_locality_name();
                if (!name.empty())
                    return name;
            }
        }
        return "<unknown>";
    }

    ///////////////////////////////////////////////////////////////////////////
    // Performance counter data

    // number of parcels routed
    std::int64_t parcelhandler::get_parcel_routed_count(bool const reset)
    {
        return util::get_and_reset_value(count_routed_, reset);
    }

#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
    // number of parcels sent
    std::int64_t parcelhandler::get_parcel_send_count(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_parcel_send_count(reset) : 0;
    }

    // number of messages sent
    std::int64_t parcelhandler::get_message_send_count(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_message_send_count(reset) : 0;
    }

    // number of parcels received
    std::int64_t parcelhandler::get_parcel_receive_count(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_parcel_receive_count(reset) : 0;
    }

    // number of messages received
    std::int64_t parcelhandler::get_message_receive_count(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_message_receive_count(reset) : 0;
    }

    // the total time it took for all sends, from async_write to the
    // completion handler (nanoseconds)
    std::int64_t parcelhandler::get_sending_time(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_sending_time(reset) : 0;
    }

    // the total time it took for all receives, from async_read to the
    // completion handler (nanoseconds)
    std::int64_t parcelhandler::get_receiving_time(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_receiving_time(reset) : 0;
    }

    // the total time it took for all sender-side serialization operations
    // (nanoseconds)
    std::int64_t parcelhandler::get_sending_serialization_time(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_sending_serialization_time(reset) : 0;
    }

    // the total time it took for all receiver-side serialization
    // operations (nanoseconds)
    std::int64_t parcelhandler::get_receiving_serialization_time(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_receiving_serialization_time(reset) : 0;
    }

    // total data sent (bytes)
    std::int64_t parcelhandler::get_data_sent(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_data_sent(reset) : 0;
    }

    // total data (uncompressed) sent (bytes)
    std::int64_t parcelhandler::get_raw_data_sent(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_raw_data_sent(reset) : 0;
    }

    // total data received (bytes)
    std::int64_t parcelhandler::get_data_received(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_data_received(reset) : 0;
    }

    // total data (uncompressed) received (bytes)
    std::int64_t parcelhandler::get_raw_data_received(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_raw_data_received(reset) : 0;
    }

    std::int64_t parcelhandler::get_buffer_allocate_time_sent(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_buffer_allocate_time_sent(reset) : 0;
    }
    std::int64_t parcelhandler::get_buffer_allocate_time_received(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_buffer_allocate_time_received(reset) : 0;
    }

    // total zero-copy chunks sent
    std::int64_t parcelhandler::get_zchunks_send_count(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_zchunks_send_count(reset) : 0;
    }

    // total zero-copy chunks received
    std::int64_t parcelhandler::get_zchunks_recv_count(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_zchunks_recv_count(reset) : 0;
    }

    // the maximum number of zero-copy chunks per message sent
    std::int64_t parcelhandler::get_zchunks_send_per_msg_count_max(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_zchunks_send_per_msg_count_max(reset) : 0;
    }

    // the maximum number of zero-copy chunks per message received
    std::int64_t parcelhandler::get_zchunks_recv_per_msg_count_max(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_zchunks_recv_per_msg_count_max(reset) : 0;
    }

    // the size of zero-copy chunks per message sent
    std::int64_t parcelhandler::get_zchunks_send_size(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_zchunks_send_size(reset) : 0;
    }

    // the size of zero-copy chunks per message received
    std::int64_t parcelhandler::get_zchunks_recv_size(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_zchunks_recv_size(reset) : 0;
    }

    // the maximum size of zero-copy chunks per message sent
    std::int64_t parcelhandler::get_zchunks_send_size_max(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_zchunks_send_size_max(reset) : 0;
    }

    // the maximum size of zero-copy chunks per message received
    std::int64_t parcelhandler::get_zchunks_recv_size_max(
        std::string const& pp_type, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_zchunks_recv_size_max(reset) : 0;
    }

#if defined(HPX_HAVE_PARCELPORT_COUNTERS) &&                                   \
    defined(HPX_HAVE_PARCELPORT_ACTION_COUNTERS)
    // same as above, just separated data for each action
    // number of parcels sent
    std::int64_t parcelhandler::get_action_parcel_send_count(
        std::string const& pp_type, std::string const& action, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_action_parcel_send_count(action, reset) : 0;
    }

    // number of parcels received
    std::int64_t parcelhandler::get_action_parcel_receive_count(
        std::string const& pp_type, std::string const& action, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_action_parcel_receive_count(action, reset) : 0;
    }

    // the total time it took for all sender-side serialization operations
    // (nanoseconds)
    std::int64_t parcelhandler::get_action_sending_serialization_time(
        std::string const& pp_type, std::string const& action, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_action_sending_serialization_time(action, reset) :
                    0;
    }

    // the total time it took for all receiver-side serialization
    // operations (nanoseconds)
    std::int64_t parcelhandler::get_action_receiving_serialization_time(
        std::string const& pp_type, std::string const& action, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_action_receiving_serialization_time(action, reset) :
                    0;
    }

    // total data sent (bytes)
    std::int64_t parcelhandler::get_action_data_sent(
        std::string const& pp_type, std::string const& action, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_action_data_sent(action, reset) : 0;
    }

    // total data received (bytes)
    std::int64_t parcelhandler::get_action_data_received(
        std::string const& pp_type, std::string const& action, bool reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_action_data_received(action, reset) : 0;
    }
#endif
#endif
    // connection stack statistics
    std::int64_t parcelhandler::get_connection_cache_statistics(
        std::string const& pp_type,
        parcelport::connection_cache_statistics_type const stat_type,
        bool const reset) const
    {
        error_code ec(throwmode::lightweight);
        parcelport* pp = find_parcelport(pp_type, ec);
        return pp ? pp->get_connection_cache_statistics(stat_type, reset) : 0;
    }

    std::vector<plugins::parcelport_factory_base*>&
    parcelhandler::get_parcelport_factories()
    {
        auto& factories = plugins::get_parcelport_factories();
        if (factories.empty() && hpx::is_networking_enabled())
        {
            init_static_parcelport_factories(factories);
        }
        return factories;
    }

    void parcelhandler::init(
        int* argc, char*** argv, util::command_line_handling& cfg)
    {
        HPX_ASSERT(hpx::is_networking_enabled());

        for (plugins::parcelport_factory_base* factory :
            get_parcelport_factories())
        {
            factory->init(argc, argv, cfg);
        }
    }

    void parcelhandler::init(hpx::resource::partitioner& rp)
    {
        HPX_ASSERT(hpx::is_networking_enabled());

        for (plugins::parcelport_factory_base* factory :
            get_parcelport_factories())
        {
            factory->init(rp);
        }
    }

    std::vector<std::string> load_runtime_configuration()
    {
        std::vector<std::string> ini_defs;

        ini_defs.emplace_back("[hpx.parcel]");
        ini_defs.emplace_back(
            "address = ${HPX_PARCEL_SERVER_ADDRESS:" HPX_INITIAL_IP_ADDRESS
            "}");
        ini_defs.emplace_back(
            "port = ${HPX_PARCEL_SERVER_PORT:" HPX_PP_STRINGIZE(
                HPX_INITIAL_IP_PORT) "}");
        ini_defs.emplace_back(
            "bootstrap = ${HPX_PARCEL_BOOTSTRAP:" HPX_PARCEL_BOOTSTRAP "}");
        ini_defs.emplace_back(
            "max_connections = ${HPX_PARCEL_MAX_CONNECTIONS:" HPX_PP_STRINGIZE(
                HPX_PARCEL_MAX_CONNECTIONS) "}");
        ini_defs.emplace_back(
            "max_connections_per_locality = "
            "${HPX_PARCEL_MAX_CONNECTIONS_PER_LOCALITY:" HPX_PP_STRINGIZE(
                HPX_PARCEL_MAX_CONNECTIONS_PER_LOCALITY) "}");
        ini_defs.emplace_back("max_message_size = "
                              "${HPX_PARCEL_MAX_MESSAGE_SIZE:" HPX_PP_STRINGIZE(
                                  HPX_PARCEL_MAX_MESSAGE_SIZE) "}");
        ini_defs.emplace_back(
            "max_outbound_message_size = "
            "${HPX_PARCEL_MAX_OUTBOUND_MESSAGE_SIZE:" HPX_PP_STRINGIZE(
                HPX_PARCEL_MAX_OUTBOUND_MESSAGE_SIZE) "}");
        ini_defs.emplace_back(endian::native == endian::big ?
                "endian_out = ${HPX_PARCEL_ENDIAN_OUT:big}" :
                "endian_out = ${HPX_PARCEL_ENDIAN_OUT:little}");
        ini_defs.emplace_back(
            "array_optimization = ${HPX_PARCEL_ARRAY_OPTIMIZATION:1}");
        // moves zero-copy chunks of device memory between localities, see
        // hpx::parcelset::device_conduit ('auto': UCX where compiled in,
        // unless HPX uses MPI)
        ini_defs.emplace_back(
            "device_conduit = ${HPX_PARCEL_DEVICE_CONDUIT:auto}");
        // also host chunks of at least 'conduit_host_threshold' bytes go
        // through a device conduit that moves host memory (per parcelport,
        // see hpx::parcelset::locality_capabilities)
        ini_defs.emplace_back(
            "conduit_host_chunks = ${HPX_PARCEL_CONDUIT_HOST_CHUNKS:1}");
        ini_defs.emplace_back("conduit_host_threshold = "
                              "${HPX_PARCEL_CONDUIT_HOST_THRESHOLD:1048576}");
        ini_defs.emplace_back(
            "zero_copy_optimization = ${HPX_PARCEL_ZERO_COPY_OPTIMIZATION:"
            "$[hpx.parcel.array_optimization]}");
        ini_defs.emplace_back("zero_copy_receive_optimization = "
                              "${HPX_PARCEL_ZERO_COPY_RECEIVE_OPTIMIZATION:"
                              "$[hpx.parcel.zero_copy_optimization]}");
        ini_defs.emplace_back(
            "async_serialization = ${HPX_PARCEL_ASYNC_SERIALIZATION:1}");
        ini_defs.emplace_back("fast_path = ${HPX_PARCEL_FAST_PATH:-1}");
#if defined(HPX_HAVE_PARCEL_COALESCING)
        ini_defs.emplace_back(
            "message_handlers = ${HPX_PARCEL_MESSAGE_HANDLERS:1}");
#else
        ini_defs.emplace_back(
            "message_handlers = ${HPX_PARCEL_MESSAGE_HANDLERS:0}");
#endif
        ini_defs.emplace_back(
            "zero_copy_serialization_threshold = "
            "${HPX_PARCEL_ZERO_COPY_SERIALIZATION_THRESHOLD:" HPX_PP_STRINGIZE(
                HPX_ZERO_COPY_SERIALIZATION_THRESHOLD) "}");
        ini_defs.emplace_back("max_background_threads = "
                              "${HPX_PARCEL_MAX_BACKGROUND_THREADS:-1}");

        for (plugins::parcelport_factory_base* f :
            parcelhandler::get_parcelport_factories())
        {
            f->get_plugin_info(ini_defs);
        }

        // the device conduits
        for (plugins::device_conduit_factory_base* f :
            detail::get_device_conduit_factories())
        {
            f->get_plugin_info(ini_defs);
        }

        // the settings per destination class (see destination_class), by
        // default the plain ones
        ini_defs.emplace_back("[hpx.parcel.same_node]");
        ini_defs.emplace_back("conduit_host_threshold = "
                              "${HPX_PARCEL_SAME_NODE_CONDUIT_HOST_THRESHOLD:"
                              "$[hpx.parcel.conduit_host_threshold]}");
        ini_defs.emplace_back("[hpx.parcel.other_nodes]");
        ini_defs.emplace_back("conduit_host_threshold = "
                              "${HPX_PARCEL_OTHER_NODES_CONDUIT_HOST_THRESHOLD:"
                              "$[hpx.parcel.conduit_host_threshold]}");
        return ini_defs;
    }

    ///////////////////////////////////////////////////////////////////////////
    bool parcelhandler::init_parcel(parcel& p)
    {
        // ensure the source locality id is set (if no component id is given)
        if (!p.source_id())
        {
            p.set_source_id(hpx::id_type(agas::get_locality(),
                hpx::id_type::management_type::unmanaged));
        }

#if defined(HPX_HAVE_PARCEL_PROFILING)
        // set the current local time for this locality
        p.set_start_time(hpx::chrono::high_resolution_timer::now());

        if (!p.parcel_id())
        {
            error_code ec(throwmode::lightweight);    // ignore all errors
            std::uint32_t locality_id = agas::get_locality_id(ec);
            p.parcel_id() = parcelset::parcel::generate_unique_id(locality_id);
            return true;
        }
#endif
        return false;
    }
}    // namespace hpx::parcelset

#endif
