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
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/plugin_factories.hpp>
#include <hpx/parcelset/detail/held_parcels.hpp>
#include <hpx/parcelset/device_conduit.hpp>
#include <hpx/parcelset/init_parcelports.hpp>
#include <hpx/parcelset/message_handler_fwd.hpp>
#include <hpx/parcelset/parcelhandler.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
#if defined(HPX_HAVE_PARCEL_PROFILING)
#include <chrono>
#endif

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
        void reschedule_parcel_send(
            char const* name, F&& f, error_code& ec = throws)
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
        hpx::promise<void> promise;
        future<void> sent_future = promise.get_future();
        put_parcel(
            HPX_MOVE(p), [&promise](std::error_code const&, parcel const&) {
                promise.set_value();
            });               // schedule parcel send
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
            try
            {
                f();
            }
            catch (...)
            {
                if (!hpx::is_stopped_or_shutting_down())
                {
                    hpx::report_error(std::current_exception());
                }
            }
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
                    pport->remove_from_connection_cache(endpoint);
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

        agas::remove_resolved_locality(gid);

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
#endif
    }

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

        // release all message handlers
        handlers_.clear();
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

    parcelhandler::destination_ptr parcelhandler::find_destination_or_complete(
        naming::gid_type const& dest_gid, parcel const& p,
        write_handler_type const& f)
    {
        // hpx::post_cb doesn't throw for a destination that is recorded as
        // disconnected: it completes the callback with
        // locality_was_disconnected (see post_cb_impl), and a parcel queued
        // just before its destination left reaches the write handler with
        // the same error. A destination that disconnects concurrently (for
        // instance, two localities that call hpx::disconnect at the same time
        // and tell each other to drop their connections) may be recorded only
        // after that check, while this locality resolves it in AGAS: report it
        // in the same way, instead of throwing an exception the caller doesn't
        // expect (and that escapes from a broadcast that is meant to ignore
        // disconnected localities).
        try
        {
            return find_appropriate_destination(dest_gid);
        }
        catch (hpx::exception const& e)
        {
            // any other error is still reported to the caller as before
            if (e.get_error() != hpx::error::locality_was_disconnected)
            {
                throw;
            }

            LPT_(debug).format("parcelhandler::put_parcel: destination of {} "
                               "was disconnected: {}",
                p.parcel_id(), e.what());
        }

        // Complete the parcel on a thread of its own, the way a parcelport
        // completes a send. The write handler runs arbitrary code, which may
        // throw. Called here, inside put_parcel, its exception would be taken
        // for a failed send by the callers' recovery code, which would then
        // call this handler again (and, for a batch, the handlers of the
        // parcels completed before it).
        auto complete = [f, p]() {
            f(make_error_code(hpx::error::locality_was_disconnected,
                  throwmode::lightweight),
                p);
        };

        if (hpx::threads::threadmanager_is(hpx::state::running))
        {
            // The runtime may begin to stop after the check above: the
            // registration fails then, and the parcel is completed here
            // instead. complete is copied, it is still needed for that.
            error_code ec(throwmode::lightweight);
            reschedule_parcel_send(
                "parcelhandler::complete_disconnected_parcel", complete, ec);
            if (!ec)
            {
                return nullptr;
            }
        }

        // No thread can be scheduled: complete the parcel here. An exception
        // from the handler is reported the way one leaving the thread above
        // would be (see scheduled_thread_pool::report_error), and not passed
        // on to the caller, whose recovery code would call the handler again.
        try
        {
            complete();
        }
        catch (...)
        {
            // The handler that reports the error (the on_error callback of
            // the runtime) may throw as well. That exception mustn't leave
            // here either: it would reach the same recovery code. It is
            // logged instead.
            std::exception_ptr const handler_error = std::current_exception();
            try
            {
                hpx::report_error(handler_error);
            }
            catch (...)
            {
                LPT_(error).format(
                    "parcelhandler::complete_disconnected_parcel: reporting "
                    "the exception of a write handler failed: {} (the "
                    "exception was {})",
                    hpx::get_error_what(std::current_exception()),
                    hpx::get_error_what(handler_error));
            }
        }
        return nullptr;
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
    }    // namespace detail

    namespace detail {

        // Hand the parcel \a held on to a message handler, a parcelport or
        // AGAS (for routing) by invoking \a f. \a held is a copy of the
        // parcel that \a f passes on: copies share the parcel's state, it
        // tells whether the callee has accepted the parcel (see
        // parcel::set_accepted).
        //
        // An exception from \a f propagates only if the parcel wasn't
        // accepted: it isn't sent then, and its write handler isn't called,
        // the caller may react to the failure (an action's continuation sends
        // the error to its LCO instead of the value). Once the parcel is
        // accepted, it may be delivered regardless: an exception must not
        // reach the caller then, it would complete that LCO a second time.
        //
        // A parcel is accepted only once something holds it together with its
        // write handler (a queue, a sender, a message handler's buffer): that
        // one completes the handler, exactly once, also with an error if
        // sending fails later (a buffer whose send fails completes the
        // handlers of all its parcels, see parcelport::put_parcels). So an
        // exception that comes after acceptance doesn't leave the handler
        // without an owner. It comes from a component that throws although
        // the parcel was taken, breaking that contract. Calling the handler
        // here would run it a second time (and dispatching moved it away), so
        // the exception is reported, as invoke_if_not_default_handler does for
        // an error nobody handles.
        template <typename F>
        void hand_on_parcel(parcel const held, F&& f)
        {
            hpx::detail::try_catch_exception_ptr(
                HPX_FORWARD(F, f), [&](std::exception_ptr const& ep) {
                    if (!held.accepted())
                    {
                        std::rethrow_exception(ep);
                    }

                    // reporting must not throw either, nobody is left to
                    // handle that
                    hpx::detail::try_catch_exception_ptr(
                        [&] {
                            hpx::detail::report_exception_and_continue(ep);
                            LPT_(error).format(
                                "parcelhandler: sending a parcel threw after "
                                "it was accepted: {}, {}",
                                hpx::get_error_what(ep),
                                parcelset::dump_parcel(held));
                        },
                        [](std::exception_ptr const&) {});
                });
        }
    }    // namespace detail

    namespace detail {

        // Report the error of a send that nobody handles: write it to
        // std::cerr, as an exception that isn't rethrown, with the same
        // information default_write_handler would have thrown. The parcel
        // logs are disabled by default, and this error would otherwise go
        // unnoticed.
        void report_unhandled_send_error(
            std::error_code const& ec, parcel const& p)
        {
            hpx::detail::report_exception_and_continue(
                hpx::detail::get_exception(hpx::exception(ec),
                    "parcelhandler::invoke_if_not_default_handler", __FILE__,
                    __LINE__, parcelset::dump_parcel(p)));

            LPT_(error).format(
                "parcelhandler: sending a parcel failed, and the error wasn't "
                "handled: {}, {}",
                ec.message(), parcelset::dump_parcel(p));
        }

        // The error the LCO of a parcel's continuation receives if sending
        // the parcel failed: the same one the caller's future receives if its
        // own send fails (see packaged_action's parcel_write_handler). A lost
        // destination is reported as locality_was_disconnected, naming the
        // destination. That name is known only on the locality that makes
        // the error (see parcelset::with_lost_locality, the name isn't
        // serialized): a caller on another locality can tell that the error
        // means a lost locality (parcelset::is_locality_lost_error(e)), but
        // not which one (is_locality_lost_error(e, id) is false for every id).
        std::exception_ptr make_send_error(
            std::error_code const& ec, parcel const& p)
        {
            if (parcelset::is_locality_lost_error(ec))
            {
                return parcelset::with_lost_locality(
                    HPX_GET_EXCEPTION(
                        hpx::error_code(hpx::error::locality_was_disconnected,
                            hpx::throwmode::lightweight),
                        "parcelhandler::invoke_if_not_default_handler",
                        parcelset::dump_parcel(p)),
                    p.destination_locality_id());
            }
            return HPX_GET_EXCEPTION(ec,
                "parcelhandler::invoke_if_not_default_handler",
                parcelset::dump_parcel(p));
        }

        // Pass the error of a failed send to the continuation of the parcel
        // (see parcel::trigger_continuation_error), else report it if it
        // wasn't handled. Nothing is thrown: this completes a parcel, nobody
        // could handle an exception.
        void complete_continuation_with_error(
            std::error_code const& ec, parcel const& p, bool const handled)
        {
            hpx::detail::try_catch_exception_ptr(
                [&] {
                    if (p.trigger_continuation_error(make_send_error(ec, p)))
                    {
                        LPT_(info).format(
                            "parcelhandler: sending a parcel failed, the "
                            "error was passed to its continuation: {}, {}",
                            ec.message(), parcelset::dump_parcel(p));
                        return;
                    }

                    if (!handled)
                    {
                        report_unhandled_send_error(ec, p);
                    }
                },
                [&](std::exception_ptr const& ep) {
                    // Sending the error failed before its parcel was
                    // accepted (an error after that goes to the write
                    // handler of that parcel), or reporting failed. Report
                    // both errors, reporting mustn't throw either.
                    hpx::detail::try_catch_exception_ptr(
                        [&] {
                            hpx::detail::report_exception_and_continue(ep);
                            LPT_(error).format(
                                "parcelhandler: sending a parcel failed, and "
                                "passing the error to its continuation "
                                "failed: {} (the error was {}), {}",
                                hpx::get_error_what(ep), ec.message(),
                                parcelset::dump_parcel(p));
                        },
                        [](std::exception_ptr const&) {});
                });
        }
    }    // namespace detail

    void parcelhandler::invoke_if_not_default_handler(
        write_handler_type const& f, std::error_code const& ec, parcel const& p,
        bool const handled)
    {
        using parcel_write_handler_function_type =
            void (*)(std::error_code const&, parcel const&);

        auto const target = f.target<parcel_write_handler_function_type>();
        if (target == nullptr || *target != &default_write_handler)
        {
            f(ec, p);
            return;
        }

        // default_write_handler isn't run: the caller has already run the
        // installed parcel write handler, which is what it would run first.
        // Its other part, rethrowing an error that handler hasn't taken, would
        // end the program, as this runs on a thread of the parcelport, and
        // the sender doesn't wait for this parcel.
        //
        // 'ec' can report an error the installed handler has handled: a
        // destination that went away is passed on as such in any case (see
        // write_handler_error_code), for the handlers that wait for a reply.
        if (!ec)
        {
            return;
        }

        // A parcel whose action has a continuation is still waited for: by
        // the LCO the continuation targets, usually the future of a call on
        // another locality. If this locality forwarded the parcel (AGAS
        // routes the parcels of an object to the locality the object lives
        // on), the caller's own send succeeded, and only this locality knows
        // that the parcel is lost. The error goes to that LCO, as the error
        // of an action that fails does, instead of being reported here only.
        // The write handler is called once, so the continuation receives at
        // most one error from here.
        //
        // A parcelport may report a lost destination after it wrote the
        // message (the acknowledgment didn't arrive, see the TCP sender), so
        // the parcel may have been executed and its result sent nevertheless.
        // The future of a call (packaged_action) keeps only the first of the
        // two (see outstanding_call::claim_completion), as for a send of its
        // own that fails this way. Other LCOs don't, an error after a result
        // is a second completion for them; this is the case only in builds
        // with HPX_WITH_FORCE_DISCONNECT, as only those report errors after a
        // message was written.
        //
        // This is done on a thread of its own: sending the error runs
        // arbitrary code (it may wait for AGAS), which mustn't happen on a
        // thread of the parcelport, or inside a send that completes its
        // parcels inline (see detail::complete_with_error). An error that
        // nobody handles is reported there, if the parcel has no
        // continuation. Nothing is sent once the runtime has stopped, or if
        // no thread can be created: the error is reported here instead, if
        // it wasn't handled.
        //
        // Nothing may leave here, this runs on a thread of the parcelport or
        // completes a parcel (creating the thread allocates, reporting does
        // as well).
        hpx::detail::try_catch_exception_ptr(
            [&] {
                if (!hpx::is_stopped() &&
                    hpx::threads::threadmanager_is(hpx::state::running))
                {
                    error_code tec(throwmode::lightweight);
                    reschedule_parcel_send(
                        "parcelhandler::complete_continuation_with_error",
                        [ec, p, handled]() {
                            detail::complete_continuation_with_error(
                                ec, p, handled);
                        },
                        tec);
                    if (!tec)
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
                // The error of this send is lost: write what is possible to
                // std::cerr (the parcel logs are disabled by default) and
                // log it.
                hpx::detail::try_catch_exception_ptr(
                    [&] {
                        std::cerr << "parcelhandler: sending a parcel failed ("
                                  << ec.message()
                                  << "), and handling the error failed: "
                                  << hpx::get_error_what(ep) << "\n"
                                  << std::flush;
                        LPT_(error).format(
                            "parcelhandler: sending a parcel failed ({}), "
                            "and handling the error failed: {}",
                            ec.message(), hpx::get_error_what(ep));
                    },
                    [](std::exception_ptr const&) {});
            });
    }

    void parcelhandler::put_parcel(parcelset::parcel p)
    {
        LPT_(debug).format(
            "parcelhandler::put_parcel: submitted: {}", p.parcel_id());

        // inform termination detection of a sent message
        if (!p.does_termination_detection())
        {
            hpx::detail::dijkstra_make_black();
        }

        auto handler = [this](std::error_code const& ec,
                           parcelset::parcel const& pc) -> void {
            [[maybe_unused]] bool const r = invoke_write_handler(ec, pc);

            LPT_(debug).format(
                "parcelhandler::put_parcel: handled: {}", pc.parcel_id());
        };

        if (hpx::tolerate_node_faults())
        {
            parcelset::parcel const hold_p = p;
            auto hold_handler = handler;
            hpx::detail::try_catch_exception_ptr(
                [&]() { put_parcel_impl(HPX_MOVE(p), HPX_MOVE(handler)); },
                [&](std::exception_ptr const& ep) {
                    // The handler takes a std::error_code: building a new
                    // exception here would be wasted, and it may suspend the
                    // thread, which may hold locks (see agas::decref).
                    error_code const ec = hpx::make_error_code(ep);
                    hold_handler(ec, hold_p);
                });
        }
        else
        {
            put_parcel_impl(HPX_MOVE(p), HPX_MOVE(handler));
        }
    }

    void parcelhandler::put_parcel(parcelset::parcel p, write_handler_type f)
    {
        LPT_(debug).format(
            "parcelhandler::put_parcel (with handler): submitted: {}",
            p.parcel_id());

        // inform termination detection of a sent message
        if (!p.does_termination_detection())
        {
            hpx::detail::dijkstra_make_black();
        }

        auto handler = [this, f = HPX_MOVE(f)](std::error_code const& ec,
                           parcelset::parcel const& pc) -> void {
            bool const handled = invoke_write_handler(ec, pc);
            invoke_if_not_default_handler(
                f, write_handler_error_code(ec, handled), pc, handled);

            LPT_(debug).format(
                "parcelhandler::put_parcel: handled: {}", pc.parcel_id());
        };

        if (hpx::tolerate_node_faults())
        {
            parcelset::parcel const hold_p = p;
            auto hold_handler = handler;
            hpx::detail::try_catch_exception_ptr(
                [&]() { put_parcel_impl(HPX_MOVE(p), HPX_MOVE(handler)); },
                [&](std::exception_ptr const& ep) {
                    // The handler takes a std::error_code: building a new
                    // exception here would be wasted, and it may suspend the
                    // thread, which may hold locks (see agas::decref).
                    error_code const ec = hpx::make_error_code(ep);
                    hold_handler(ec, hold_p);
                });
        }
        else
        {
            put_parcel_impl(HPX_MOVE(p), HPX_MOVE(handler));
        }
    }

    void parcelhandler::put_parcel_impl(parcel&& p, write_handler_type&& f)
    {
        HPX_ASSERT(is_networking_enabled_);

        naming::gid_type const& gid = p.destination();
        naming::address& addr = p.addr();

        // During bootstrap this is handled separately (see
        // addressing_service::resolve_locality.

        // if this isn't an HPX thread, the stack space check will return false
        if (!this_thread::has_sufficient_stack_space() &&
            hpx::threads::threadmanager_is(hpx::state::running))
        {
            LPT_(debug).format("parcelhandler::put_parcel_impl: reschedule: {}",
                p.parcel_id());

            // reschedule request as an HPX thread to avoid hangs
            parcel hold_p = p;
            write_handler_type hold_f = f;

            reschedule_parcel_send("parcelhandler::put_parcel",
                [this, p = HPX_MOVE(p), f = HPX_MOVE(f),
                    hold_p = HPX_MOVE(hold_p),
                    hold_f = HPX_MOVE(hold_f)]() mutable {
                    hpx::detail::try_catch_exception_ptr(
                        [&]() {
                            this->put_parcel_impl(HPX_MOVE(p), HPX_MOVE(f));
                        },
                        [&](std::exception_ptr const& ep) {
                            LPT_(error).format(
                                "parcelhandler::put_parcel: rescheduled send "
                                "of {} failed: {}",
                                hold_p.parcel_id(), hpx::get_error_what(ep));
                            error_code const ec = hpx::make_error_code(ep);
                            hold_f(ec, hold_p);
                        });
                });
            return;
        }

        // properly initialize parcel
        init_parcel(p);

        bool resolved_locally = true;

        if (!addr)
        {
            resolved_locally = agas::resolve_local(gid, addr);
        }

        write_handler_type wrapped_f =
            hpx::bind_front(&detail::parcel_sent_handler, HPX_MOVE(f));

        // If we were able to resolve the address(es) locally we send the
        // parcel directly to the destination.
        if (resolved_locally)
        {
            // dispatch to the message handler which is associated with the
            // encapsulated action
            destination_ptr const destination =
                find_destination_or_complete(addr.locality_, p, wrapped_f);
            if (!destination)
            {
                return;    // the parcel was completed already
            }
            destination_type const& dest = *destination;

            if (load_message_handlers_ && !hpx::is_stopped_or_shutting_down())
            {
                if (policies::message_handler* mh =
                        p.get_message_handler(dest.second))
                {
                    detail::hand_on_parcel(p, [&] {
                        mh->put_parcel(
                            dest.second, HPX_MOVE(p), HPX_MOVE(wrapped_f));
                    });
                    return;
                }
            }

            detail::hand_on_parcel(p, [&] {
                dest.first->put_parcel(
                    dest.second, HPX_MOVE(p), HPX_MOVE(wrapped_f));
            });
            return;
        }

        // At least one of the addresses is locally unknown, route the parcel
        // to the AGAS managing the destination.
        ++count_routed_;

        detail::hand_on_parcel(
            p, [&] { agas::route(HPX_MOVE(p), HPX_MOVE(wrapped_f)); });
    }

    void parcelhandler::put_parcels(std::vector<parcel> parcels)
    {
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

        std::vector<write_handler_type> handlers(parcels.size(),
            [this](std::error_code const& ec, parcel const& p) -> void {
                [[maybe_unused]] bool const r = invoke_write_handler(ec, p);

                LPT_(debug).format(
                    "parcelhandler::put_parcels: handled: {}", p.parcel_id());
            });

        if (hpx::tolerate_node_faults())
        {
            std::vector<parcel> const hold_parcels = parcels;
            std::vector<write_handler_type> const hold_handlers = handlers;
            hpx::detail::try_catch_exception_ptr(
                [&]() {
                    put_parcels_impl(HPX_MOVE(parcels), HPX_MOVE(handlers));
                },
                [&](std::exception_ptr const& ep) {
                    // The handler takes a std::error_code: building a new
                    // exception here would be wasted, and it may suspend the
                    // thread, which may hold locks (see agas::decref).
                    error_code const ec = hpx::make_error_code(ep);
                    for (std::size_t i = 0; i != hold_parcels.size(); ++i)
                    {
                        hold_handlers[i](ec, hold_parcels[i]);
                    }
                });
        }
        else
        {
            put_parcels_impl(HPX_MOVE(parcels), HPX_MOVE(handlers));
        }
    }

    void parcelhandler::put_parcels(
        std::vector<parcel> parcels, std::vector<write_handler_type> funcs)
    {
        LPT_(debug).format(
            "parcelhandler::put_parcels (with handlers): submitted: {} parcels",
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

        std::vector<write_handler_type> handlers;

        handlers.reserve(parcels.size());
        for (std::size_t i = 0; i != parcels.size(); ++i)
        {
            handlers.emplace_back([this, f = HPX_MOVE(funcs[i])](
                                      std::error_code const& ec,
                                      parcel const& p) -> void {
                bool const handled = invoke_write_handler(ec, p);
                invoke_if_not_default_handler(
                    f, write_handler_error_code(ec, handled), p, handled);

                LPT_(debug).format(
                    "parcelhandler::put_parcels: handled: {}", p.parcel_id());
            });
        }

        if (hpx::tolerate_node_faults())
        {
            std::vector<parcel> const hold_parcels = parcels;
            std::vector<write_handler_type> const hold_handlers = handlers;
            hpx::detail::try_catch_exception_ptr(
                [&]() {
                    put_parcels_impl(HPX_MOVE(parcels), HPX_MOVE(handlers));
                },
                [&](std::exception_ptr const& ep) {
                    // The handler takes a std::error_code: building a new
                    // exception here would be wasted, and it may suspend the
                    // thread, which may hold locks (see agas::decref).
                    error_code const ec = hpx::make_error_code(ep);
                    for (std::size_t i = 0; i != hold_parcels.size(); ++i)
                    {
                        hold_handlers[i](ec, hold_parcels[i]);
                    }
                });
        }
        else
        {
            put_parcels_impl(HPX_MOVE(parcels), HPX_MOVE(handlers));
        }
    }

    void parcelhandler::put_parcels_impl(std::vector<parcel>&& parcels,
        std::vector<write_handler_type>&& handlers)
    {
        HPX_ASSERT(is_networking_enabled_);

        if (parcels.size() != handlers.size())
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "parcelhandler::put_parcels",
                "mismatched number of parcels and handlers");
        }

        // if this isn't an HPX thread, the stack space check will return false
        if (!this_thread::has_sufficient_stack_space() &&
            hpx::threads::threadmanager_is(hpx::state::running))
        {
            LPT_(debug).format(
                "parcelhandler::put_parcels_impl: rescheduling: {}",
                parcels.size());

            // reschedule request as an HPX thread to avoid hangs
            std::vector<parcel> hold_parcels = parcels;
            std::vector<write_handler_type> hold_handlers = handlers;

            reschedule_parcel_send("parcelhandler::put_parcels",
                [this, parcels = HPX_MOVE(parcels),
                    handlers = HPX_MOVE(handlers),
                    hold_parcels = HPX_MOVE(hold_parcels),
                    hold_handlers = HPX_MOVE(hold_handlers)]() mutable {
                    hpx::detail::try_catch_exception_ptr(
                        [&]() {
                            this->put_parcels_impl(
                                HPX_MOVE(parcels), HPX_MOVE(handlers));
                        },
                        [&](std::exception_ptr const& ep) {
                            LPT_(error).format(
                                "parcelhandler::put_parcels: rescheduled send "
                                "of {} parcels failed: {}",
                                hold_parcels.size(), hpx::get_error_what(ep));
                            error_code const ec = hpx::make_error_code(ep);
                            for (std::size_t i = 0; i != hold_parcels.size();
                                ++i)
                            {
                                hold_handlers[i](ec, hold_parcels[i]);
                            }
                        });
                });
            return;
        }

        // partition parcels depending on whether their destination can be
        // resolved locally
        std::size_t const num_parcels = parcels.size();

        std::vector<parcel> resolved_parcels;
        resolved_parcels.reserve(num_parcels);
        std::vector<write_handler_type> resolved_handlers;
        resolved_handlers.reserve(num_parcels);

        destination_ptr resolved_dest;

        std::vector<parcel> nonresolved_parcels;
        std::vector<write_handler_type> nonresolved_handlers;

        nonresolved_parcels.reserve(num_parcels);
        nonresolved_handlers.reserve(num_parcels);

        std::vector<char> resolved(num_parcels, 1);
        for (std::size_t i = 0; i != num_parcels; ++i)
        {
            parcel& p = parcels[i];

            // properly initialize parcel
            init_parcel(p);

            naming::address& addr = p.addr();
            if (!addr)
            {
                resolved[i] =
                    agas::resolve_local(p.destination(), addr) ? 1 : 0;
            }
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

        for (std::size_t i = 0; i != num_parcels; ++i)
        {
            parcel& p = parcels[i];
            bool const resolved_locally = resolved[i] != 0;
            naming::address& addr = p.addr();

            write_handler_type f = hpx::bind_front(
                &detail::parcel_sent_handler, HPX_MOVE(handlers[i]));

            // If we were able to resolve the address(es) locally we would send
            // the parcel directly to the destination.
            if (resolved_locally)
            {
                // dispatch to the message handler which is associated with the
                // encapsulated action
                destination_ptr const destination =
                    find_destination_or_complete(addr.locality_, p, f);
                if (!destination)
                {
                    continue;    // the parcel was completed already
                }
                destination_type const& dest = *destination;

                if (load_message_handlers_)
                {
                    if (policies::message_handler* mh =
                            p.get_message_handler(dest.second))
                    {
                        mh->put_parcel(dest.second, HPX_MOVE(p), HPX_MOVE(f));
                        continue;
                    }
                }

                resolved_parcels.emplace_back(HPX_MOVE(p));
                resolved_handlers.emplace_back(HPX_MOVE(f));
                if (!resolved_dest)
                {
                    resolved_dest = destination;
                }
                else
                {
                    HPX_ASSERT(*resolved_dest == dest);
                }
            }
            else
            {
                nonresolved_parcels.emplace_back(HPX_MOVE(p));
                nonresolved_handlers.emplace_back(HPX_MOVE(f));
            }
        }

        // handle parcel that have been locally resolved
        if (!resolved_parcels.empty())
        {
            HPX_ASSERT(resolved_dest);
            resolved_dest->first->put_parcels(resolved_dest->second,
                HPX_MOVE(resolved_parcels), HPX_MOVE(resolved_handlers));
        }

        // At least one of the addresses is locally unknown, route the
        // parcel to the AGAS managing the destination.
        for (std::size_t i = 0; i != nonresolved_parcels.size(); ++i)
        {
            ++count_routed_;
            agas::route(HPX_MOVE(nonresolved_parcels[i]),
                HPX_MOVE(nonresolved_handlers[i]));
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
    policies::message_handler* parcelhandler::get_message_handler(
        char const* action, char const* message_handler_type,
        std::size_t const num_messages, std::size_t const interval,
        locality const& loc, error_code& ec)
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
                l.unlock();
                if (&ec != &throws)
                {
                    if (it->second)
                        ec = make_success_code();
                    else
                        ec = make_error_code(
                            hpx::error::bad_parameter, throwmode::lightweight);
                }
                return it->second.get();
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
            it = r.first;
        }
        else if (!it->second)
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

        if (&ec != &throws)
            ec = make_success_code();

        return it->second.get();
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
    void parcelhandler::init_parcel(parcel& p)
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
        }
#endif
    }
}    // namespace hpx::parcelset

#endif
