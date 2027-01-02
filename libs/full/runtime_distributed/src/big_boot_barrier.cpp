//  Copyright (c) 2011 Bryce Lelbach & Katelyn Kufahl
//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2015 Anton Bikineev
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/assert.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/agas.hpp>
#include <hpx/modules/agas_base.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/static_reinit.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/modules/tracing.hpp>

#include <hpx/runtime_distributed.hpp>
#include <hpx/runtime_distributed/big_boot_barrier.hpp>
#include <hpx/runtime_distributed/runtime_fwd.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::parcelset {

    // shortcut for get_runtime().get_parcel_handler()
    parcelhandler& get_parcel_handler();
}    // namespace hpx::parcelset

namespace hpx::detail {

    // forward declaration only
    void dijkstra_make_black();
}    // namespace hpx::detail

namespace hpx::agas::detail {

    void register_unassigned_typenames()
    {
        // supposed to be run on locality 0 locality communication
        hpx::serialization::detail::id_registry& serialization_registry =
            hpx::serialization::detail::id_registry::instance();

        serialization_registry.fill_missing_typenames();

        hpx::actions::detail::action_registry& action_registry =
            hpx::actions::detail::action_registry::instance();
        action_registry.fill_missing_typenames();
    }

    ///////////////////////////////////////////////////////////////////////////
    struct unassigned_typename_sequence
    {
        unassigned_typename_sequence() = default;

        explicit unassigned_typename_sequence(bool /*dummy*/)
          : serialization_typenames(
                hpx::serialization::detail::id_registry::instance()
                    .get_unassigned_typenames())
          , action_typenames(hpx::actions::detail::action_registry::instance()
                    .get_unassigned_typenames())
        {
        }

        void save(hpx::serialization::output_archive& ar, unsigned) const
        {
            // part running on worker node
            HPX_ASSERT(!action_typenames.empty());
            ar << serialization_typenames;
            ar << action_typenames;
        }

        void load(hpx::serialization::input_archive& ar, unsigned)
        {
            // part running on locality 0
            ar >> serialization_typenames;
            ar >> action_typenames;
        }
        HPX_SERIALIZATION_SPLIT_MEMBER();

        std::vector<std::string> serialization_typenames;
        std::vector<std::string> action_typenames;
    };

    ///////////////////////////////////////////////////////////////////////////
    struct assigned_id_sequence
    {
        assigned_id_sequence() = default;

        explicit assigned_id_sequence(
            unassigned_typename_sequence const& typenames)
        {
            register_ids_on_main_loc(typenames);
        }

        void save(hpx::serialization::output_archive& ar, unsigned) const
        {
            HPX_ASSERT(!action_ids.empty());
            ar << serialization_ids;    // part running on locality 0
            ar << action_ids;
        }

        void load(hpx::serialization::input_archive& ar, unsigned)
        {
            ar >> serialization_ids;    // part running on worker node
            ar >> action_ids;
        }
        HPX_SERIALIZATION_SPLIT_MEMBER();

    private:
        void register_ids_on_main_loc(
            unassigned_typename_sequence const& unassigned_ids)
        {
            {
                hpx::serialization::detail::id_registry& registry =
                    hpx::serialization::detail::id_registry::instance();
                std::uint32_t max_id = registry.get_max_registered_id();

                for (std::string const& s :
                    unassigned_ids.serialization_typenames)
                {
                    std::uint32_t id = registry.try_get_id(s);
                    if (id ==
                        hpx::serialization::detail::id_registry::invalid_id)
                    {
                        // this id is not registered yet
                        id = ++max_id;
                        registry.assign_id(s, id);
                    }
                    serialization_ids.push_back(id);
                }
            }
            {
                hpx::actions::detail::action_registry& registry =
                    hpx::actions::detail::action_registry::instance();
                std::uint32_t max_id = registry.get_max_registered_id();

                for (std::string const& s : unassigned_ids.action_typenames)
                {
                    std::uint32_t id = registry.try_get_id(s);
                    if (id == hpx::actions::detail::action_registry::invalid_id)
                    {
                        // this id is not registered yet
                        id = ++max_id;
                        registry.assign_id(s, id);
                    }
                    action_ids.push_back(id);
                }
            }
        }

    public:
        void register_ids_on_worker_loc() const
        {
            {
                hpx::serialization::detail::id_registry& registry =
                    hpx::serialization::detail::id_registry::instance();

                // Yes, we look up the unassigned typenames twice, but this allows
                // to avoid using globals and protects from race conditions during
                // de-serialization.
                std::vector<std::string> const typenames =
                    registry.get_unassigned_typenames();

                // we should have received as many ids as we have unassigned names
                HPX_ASSERT(typenames.size() == serialization_ids.size());

                for (std::size_t k = 0; k < serialization_ids.size(); ++k)
                {
                    registry.assign_id(typenames[k], serialization_ids[k]);
                }

                // fill in holes which might have been caused by initialization
                // order problems
                registry.fill_missing_typenames();
            }
            {
                hpx::actions::detail::action_registry& registry =
                    hpx::actions::detail::action_registry::instance();

                // Yes, we look up the unassigned typenames twice, but this allows
                // to avoid using globals and protects from race conditions during
                // de-serialization.
                std::vector<std::string> const typenames =
                    registry.get_unassigned_typenames();

                // we should have received as many ids as we have unassigned names
                HPX_ASSERT(typenames.size() == action_ids.size());

                for (std::size_t k = 0; k < action_ids.size(); ++k)
                {
                    registry.assign_id(typenames[k], action_ids[k]);
                }

                // fill in holes which might have been caused by initialization
                // order problems
                registry.fill_missing_typenames();
            }
        }

        std::vector<std::uint32_t> serialization_ids;
        std::vector<std::uint32_t> action_ids;
    };
}    // namespace hpx::agas::detail

namespace hpx::agas {

    template <typename Action, typename... Args>
    void big_boot_barrier::apply(std::uint32_t source_locality_id,
        std::uint32_t const target_locality_id, parcelset::locality dest,
        Action act, Args&&... args)
    {
        apply_cb(source_locality_id, target_locality_id, HPX_MOVE(dest),
            &parcelset::parcelport::early_pending_parcel_handler, act,
            HPX_FORWARD(Args, args)...);
    }

    template <typename Action, typename... Args>
    void big_boot_barrier::apply_cb(std::uint32_t source_locality_id,
        std::uint32_t const target_locality_id, parcelset::locality dest,
        parcelset::write_handler_type handler, Action act, Args&&... args)
    {    // {{{
        HPX_ASSERT(pp);
        naming::address addr(
            naming::get_gid_from_locality_id(target_locality_id));
        parcelset::parcel p(parcelset::detail::create_parcel::call(
            naming::get_gid_from_locality_id(target_locality_id),
            HPX_MOVE(addr), act, HPX_FORWARD(Args, args)...));
#if defined(HPX_HAVE_PARCEL_PROFILING)
        if (!p.parcel_id())
        {
            p.parcel_id() =
                parcelset::parcel::generate_unique_id(source_locality_id);
        }

        // these parcels do not go through the parcelhandler, which reports
        // the creation of all others
        hpx::tracing::parcel_created(p.parcel_id().get_msb(),
            p.parcel_id().get_lsb(), p.get_action_name(), target_locality_id,
            reinterpret_cast<std::uint64_t>(p.get_parent_thread_id().get()));
#else
        HPX_UNUSED(source_locality_id);
#endif

        parcelset::detail::parcel_await_apply(HPX_MOVE(p), HPX_MOVE(handler), 0,
            [this, dest](
                parcelset::parcel&& p, parcelset::write_handler_type&& f) {
                pp->put_parcel(dest, HPX_MOVE(p), HPX_MOVE(f));
            });
    }    // }}}

    // The response to a locality that registers after the startup goes
    // through the bootstrap parcelport: the locality reads no other one
    // before it is hosted (wait_hosted()), while the parcel handler might
    // choose any parcelport that can reach it.
    //
    // A failure to send it is handled as for any parcel (see
    // parcelhandler::make_write_handler), not as a fatal error of the startup
    // (see apply()). The runtime runs already and may be shutting down, so
    // the termination detection is told of this parcel as well, when it is sent
    // and when that is done. The parcel handler does it only for the parcels
    // it sends itself.
    template <typename Action, typename... Args>
    void big_boot_barrier::apply_late(std::uint32_t const source_locality_id,
        std::uint32_t const target_locality_id, parcelset::locality const& dest,
        Action act, Args&&... args)
    {    // {{{
        hpx::detail::dijkstra_make_black();

        auto handler =
            [f = parcelset::get_parcel_handler().make_write_handler({})](
                std::error_code const& ec, parcelset::parcel const& p) {
                hpx::detail::dijkstra_make_black();
                f(ec, p);
            };

        apply_cb(source_locality_id, target_locality_id, dest,
            HPX_MOVE(handler), act, HPX_FORWARD(Args, args)...);
    }    // }}}

    //typedef components::detail::heap_factory<
    //    lcos::detail::promise<
    //        response
    //      , response
    //    >
    //  , components::managed_component<
    //        lcos::detail::promise<
    //            response
    //          , response
    //        >
    //    >
    //> response_heap_type;

    // This structure is used when a locality registers with node zero
    // (first round trip)
    struct registration_header
    {
        registration_header() = default;

        registration_header(parcelset::endpoints_type const& endpoints_,
            naming::address_type const primary_ns_ptr_,
            naming::address_type const symbol_ns_ptr_,
            std::uint32_t const cores_needed_, std::uint32_t const num_threads_,
            std::string const& hostname_,
            detail::unassigned_typename_sequence const& typenames_,
            naming::gid_type prefix_, bool is_connecting_,
            std::uint64_t const registration_id_,
            std::string const& locality_name_)
          : endpoints(endpoints_)
          , primary_ns_ptr(primary_ns_ptr_)
          , symbol_ns_ptr(symbol_ns_ptr_)
          , cores_needed(cores_needed_)
          , num_threads(num_threads_)
          , hostname(hostname_)
          , typenames(typenames_)
          , prefix(prefix_)
          , is_connecting(is_connecting_)
          , registration_id(registration_id_)
          , locality_name(locality_name_)
        {
        }

        parcelset::endpoints_type endpoints;
        naming::address_type primary_ns_ptr = nullptr;
        naming::address_type symbol_ns_ptr = nullptr;
        std::uint32_t cores_needed = 0;
        std::uint32_t num_threads = 0;
        std::string hostname;    // hostname of locality
        detail::unassigned_typename_sequence typenames;
        naming::gid_type prefix;    // suggested prefix (optional)
        bool is_connecting = false;

        // the same for all repetitions of one registration
        std::uint64_t registration_id = 0;

        // the explicit name of the locality (hpx.locality_name), if any
        std::string locality_name;

        template <typename Archive>
        void serialize(Archive& ar, unsigned int const)
        {
            ar & endpoints;

            std::size_t address = reinterpret_cast<std::size_t>(primary_ns_ptr);
            ar & address;
            primary_ns_ptr = reinterpret_cast<naming::address_type>(address);

            address = reinterpret_cast<std::size_t>(symbol_ns_ptr);
            ar & address;
            symbol_ns_ptr = reinterpret_cast<naming::address_type>(address);

            ar & cores_needed;
            ar & num_threads;
            ar & hostname;
            ar & typenames;
            ar & prefix;
            ar & is_connecting;
            ar & registration_id;
            ar & locality_name;
        }
    };

    // This structure is used in the response from node zero to the locality which
    // is trying to register (first roundtrip).
    struct notification_header
    {
        notification_header() = default;

        notification_header(naming::gid_type const& prefix_,
            parcelset::locality const& agas_locality_,
            naming::address const& locality_ns_address_,
            naming::address const& primary_ns_address_,
            naming::address const& component_ns_address_,
            naming::address const& symbol_ns_address_,
            std::uint32_t const num_localities_,
            std::uint32_t const used_cores_,
            parcelset::endpoints_type const& agas_endpoints_,
            detail::assigned_id_sequence const& ids_)
          : prefix(prefix_)
          , agas_locality(agas_locality_)
          , locality_ns_address(locality_ns_address_)
          , primary_ns_address(primary_ns_address_)
          , component_ns_address(component_ns_address_)
          , symbol_ns_address(symbol_ns_address_)
          , num_localities(num_localities_)
          , used_cores(used_cores_)
          , agas_endpoints(agas_endpoints_)
          , ids(ids_)
        {
        }

        naming::gid_type prefix;
        parcelset::locality agas_locality;
        naming::address locality_ns_address;
        naming::address primary_ns_address;
        naming::address component_ns_address;
        naming::address symbol_ns_address;
        std::uint32_t num_localities = 0;
        std::uint32_t used_cores = 0;
        parcelset::endpoints_type agas_endpoints;
        detail::assigned_id_sequence ids;
        std::vector<parcelset::endpoints_type> endpoints;

        // The root locality is shutting down and has not registered the
        // sender. None of the other members are valid.
        bool try_again = false;

        // Why the root locality has refused to register the sender, e.g. as
        // its explicit name is taken. None of the other members are valid if
        // this isn't empty.
        std::string refused;

        template <typename Archive>
        void serialize(Archive& ar, unsigned int const)
        {
            ar & try_again;
            if (try_again)
                return;

            ar & refused;
            if (!refused.empty())
                return;

            ar & prefix;
            ar & agas_locality;
            ar & locality_ns_address;
            ar & primary_ns_address;
            ar & component_ns_address;
            ar & symbol_ns_address;
            ar & num_localities;
            ar & used_cores;
            ar & agas_endpoints;
            ar & ids;
            ar & endpoints;
        }
    };

}    // namespace hpx::agas

namespace hpx::traits {

    // the endpoints, addresses, numbers, strings and type names of the
    // locality that registers: nothing whose saving defers to the
    // preprocessing pass (an endpoints_type answers true only because the
    // map's answer allows for incomplete element types)
    template <>
    struct needs_preprocessing<hpx::agas::registration_header> : std::false_type
    {
    };

    // the same for the answer of locality 0
    template <>
    struct needs_preprocessing<hpx::agas::notification_header> : std::false_type
    {
    };
}    // namespace hpx::traits

namespace hpx::agas {

    // {{{ early action forwards
    void register_worker(registration_header const& header);
    void notify_worker(notification_header const& header);
    // }}}

    // {{{ early action types
    using register_worker_action =
        actions::direct_action<void (*)(registration_header const&),
            register_worker>;

    using notify_worker_action =
        actions::direct_action<void (*)(notification_header const&),
            notify_worker>;
    // }}}
}    // namespace hpx::agas

using hpx::agas::notify_worker_action;
using hpx::agas::register_worker_action;

// notify_worker holds the barrier lock across possible suspensions.
// Bound priority keeps it on the OS thread that acquired the lock.
// Keep register_worker bound as well.
HPX_ACTION_HAS_BOUND_PRIORITY(register_worker_action)
HPX_ACTION_HAS_BOUND_PRIORITY(notify_worker_action)

HPX_REGISTER_ACTION_ID(register_worker_action, register_worker_action,
    hpx::actions::register_worker_action_id)
HPX_REGISTER_ACTION_ID(notify_worker_action, notify_worker_action,
    hpx::actions::notify_worker_action_id)

namespace hpx::agas {

    namespace detail {

        // Return the endpoint to use for sending messages to the given
        // locality during startup.
        parcelset::locality get_bootstrap_endpoint(
            parcelset::endpoints_type const& endpoints,
            parcelset::locality const& here)
        {
            auto const it = std::ranges::find_if(endpoints,
                [&](auto const& e) { return e.second.type() == here.type(); });
            return it != endpoints.end() ? it->second : parcelset::locality();
        }

        bool is_shutting_down()
        {
            auto const* rts = hpx::get_runtime_support_ptr();
            return hpx::is_stopped_or_shutting_down() ||
                (rts != nullptr && rts->is_shutting_down());
        }

        // The answer to a registration that succeeded, without the endpoints
        // of the other localities (see apply_notification). It is the same
        // each time it is built for a registration, as ids that were assigned
        // stay the same. The caller holds the lock of the barrier, as this may
        // assign new ones.
        notification_header make_notification(big_boot_barrier const& bbb,
            registration_header const& header, naming::gid_type const& prefix,
            std::uint32_t const first_core)
        {
            agas::addressing_service& agas_client = naming::get_agas_client();

            naming::address const locality_addr(agas::get_locality(),
                to_int(
                    components::component_enum_type::agas_locality_namespace),
                agas_client.locality_ns_->ptr());
            naming::address const primary_addr(agas::get_locality(),
                to_int(components::component_enum_type::agas_primary_namespace),
                agas_client.primary_ns_.ptr());
            naming::address const component_addr(agas::get_locality(),
                to_int(
                    components::component_enum_type::agas_component_namespace),
                agas_client.component_ns_->ptr());
            naming::address const symbol_addr(agas::get_locality(),
                to_int(components::component_enum_type::agas_symbol_namespace),
                agas_client.symbol_ns_.ptr());

            // register all ids
            assigned_id_sequence const assigned_ids(header.typenames);

            runtime& rt = get_runtime_distributed();
            return notification_header(prefix, bbb.here(), locality_addr,
                primary_addr, component_addr, symbol_addr,
                rt.get_config().get_num_localities(), first_core,
                bbb.get_endpoints(), assigned_ids);
        }

        // see testing::set_late_answer_hook
        struct late_answer_hook
        {
            hpx::spinlock mtx;
            hpx::function<std::size_t(std::uint32_t)> hook;
        };

        late_answer_hook& get_late_answer_hook()
        {
            static late_answer_hook hook;
            return hook;
        }

        // how many times to send the answer to the given locality
        std::size_t call_late_answer_hook(std::uint32_t const locality_id)
        {
            hpx::function<std::size_t(std::uint32_t)> hook;
            {
                auto& h = get_late_answer_hook();
                std::lock_guard<hpx::spinlock> l(h.mtx);
                hook = h.hook;
            }

            // called without holding the lock, the hook may wait
            return hook ? hook(locality_id) : 1;
        }
    }    // namespace detail

    void testing::set_late_answer_hook(
        hpx::function<std::size_t(std::uint32_t)> hook)
    {
        auto& h = detail::get_late_answer_hook();
        std::lock_guard<hpx::spinlock> l(h.mtx);
        h.hook = HPX_MOVE(hook);
    }

    // remote call to AGAS
    void register_worker(registration_header const& header)
    {
        big_boot_barrier& bbb = get_big_boot_barrier();

        // A locality that has been shut down already may be started again
        // while this one is still shutting down. Don't register it here, it
        // belongs to the next runtime of this locality.
        if (detail::is_shutting_down())
        {
            bbb.send_try_again(header);
            return;
        }

        // A repetition of a refused registration: the refusal may have been
        // lost, it is sent again
        if (bbb.repeat_refusal(header))
        {
            return;
        }

        // The same for a registration that was answered
        if (bbb.repeat_answer(header))
        {
            return;
        }

        // ignore the repetitions of a registration that isn't answered yet, or
        // that takes part in the startup synchronization
        if (!bbb.add_registration(header.registration_id))
        {
            return;
        }

        // If registration exits before taking the lock below, preserve the
        // original scoped_lock's notification on the way out.
        struct notify_on_early_exit
        {
            big_boot_barrier& barrier;
            bool active = true;

            ~notify_on_early_exit()
            {
                if (active)
                {
                    big_boot_barrier::scoped_lock lock(barrier);
                }
            }
        } notify_guard{bbb};

        agas::addressing_service& agas_client = naming::get_agas_client();

        if (HPX_UNLIKELY(agas_client.is_connecting()))
        {
            HPX_THROW_EXCEPTION(hpx::error::internal_server_error,
                "agas::register_worker",
                "a locality in connect mode cannot be an AGAS server.");
        }

        if (HPX_UNLIKELY(!agas_client.is_bootstrap()))
        {
            HPX_THROW_EXCEPTION(hpx::error::internal_server_error,
                "agas::register_worker",
                "registration parcel received by non-bootstrap locality.");
        }

        naming::gid_type prefix = header.prefix;
        if (prefix != naming::invalid_gid &&
            naming::get_locality_id_from_gid(prefix) == 0)
        {
            HPX_THROW_EXCEPTION(hpx::error::internal_server_error,
                "agas::register_worker",
                "worker node ({}) can't suggest locality_id zero, "
                "this is reserved for the console",
                header.endpoints);
        }

        if (!agas_client.register_locality(header.endpoints, prefix,
                header.num_threads, header.is_connecting))
        {
            HPX_THROW_EXCEPTION(hpx::error::internal_server_error,
                "agas::register_worker",
                "attempt to register locality {} more than once",
                header.endpoints);
        }

        std::uint32_t const locality_id =
            naming::get_locality_id_from_gid(prefix);

        // A locality that is refused stops with an error
        auto const refuse = [&](std::string const& reason) {
            bbb.send_refusal(header, locality_id, reason);

            // The localities started together can't start without this one
            if (!header.is_connecting)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "agas::register_worker", "locality {}: {}", locality_id,
                    reason);
            }
        };

        // The explicit name of the locality, if it was given one. A name that
        // is taken is refused.
        if (!header.locality_name.empty() &&
            !agas_client.assign_locality_name(prefix, header.locality_name))
        {
            agas_client.unregister_locality(prefix);
            refuse(hpx::util::format(
                "the name '{}' (hpx.locality_name) is taken by another "
                "locality",
                header.locality_name));
            return;
        }

        // assign cores to the new locality
        runtime& rt = get_runtime_distributed();
        std::uint32_t const first_core =
            rt.assign_cores(header.hostname, locality_id, header.cores_needed);

        // The locality may have been removed from AGAS since it was registered
        // above, before it had any cores to give back. It must not start on
        // them, another locality may get them now.
        if (agas_client.locality_ns_->resolve_locality(prefix).empty())
        {
            rt.release_cores(locality_id);
            refuse("it was removed while it was registering");
            return;
        }

        parcelset::locality dest;
        notification_header hdr;
        {
            // This lock acquires the bbb mutex on creation. When it goes out of
            // scope, its dtor calls big_boot_barrier::notify(). Release it
            // before send_late_answer(), which may suspend the calling HPX
            // thread. The scoped lock now owns the notification. Disable the
            // early-exit guard before constructing it, as on the base branch
            // a failed lock acquisition does not run a lock destructor.
            notify_guard.active = false;
            big_boot_barrier::scoped_lock lock(bbb);

            hdr = detail::make_notification(bbb, header, prefix, first_core);

            dest = detail::get_bootstrap_endpoint(header.endpoints, bbb.here());

            // collect endpoints from all registering localities
            bbb.add_locality_endpoints(
                naming::get_locality_id_from_gid(prefix), header.endpoints);

            // Delay the final response until the thread manager of this
            // locality runs: the parcelhandler holds it until then, together
            // with the parcels received before (see
            // parcelhandler::hold_until_running). 'hdr' is moved only if the
            // response is held.
            //
            // A locality registering while AGAS starts takes part in the
            // startup synchronization: its response carries the endpoints of
            // all localities registered by the time it is sent (see
            // apply_notification). One registering after that is answered
            // like any later one (send_late_answer, see below), so that a
            // failure to send the response is handled by the policy of the
            // parcel handler (e.g. a connection reset with node fault
            // tolerance), not taken for a fatal error of the startup.
            bool const startup_synchronization =
                agas_client.get_status() == hpx::state::starting;
            if (parcelset::get_parcel_handler().hold_until_running(
                    [&]() -> hpx::move_only_function<void()> {
                        if (startup_synchronization)
                        {
                            return util::one_shot(hpx::bind_front(
                                &big_boot_barrier::apply_notification, &bbb, 0,
                                locality_id, dest, HPX_MOVE(hdr)));
                        }
                        return util::one_shot(
                            [&bbb, registration_id = header.registration_id,
                                locality_id, first_core, dest,
                                hdr = HPX_MOVE(hdr)]() {
                                bbb.send_late_answer(registration_id,
                                    locality_id, first_core, dest, hdr);
                            });
                    }))
            {
                // leaving through here releases the bbb lock (scoped_lock's
                // dtor calls big_boot_barrier::notify()) and keeps the
                // moved-from 'hdr' off the code path below
                return;
            }
        }

        // We can just send the parcel now, the connecting locality isn't a
        // part of startup synchronization.
        bbb.send_late_answer(
            header.registration_id, locality_id, first_core, dest, hdr);
    }

    // AGAS callback to client (first round trip response)
    void notify_worker(notification_header const& header)
    {
        if (header.try_again)
        {
            get_big_boot_barrier().request_try_again();
            return;
        }
        if (!header.refused.empty())
        {
            get_big_boot_barrier().refuse_registration(header.refused);
            return;
        }

        // The root locality answers each repetition of the registration. If
        // the first answer was only late, this locality has its id already and
        // may be running.
        if (!get_big_boot_barrier().accept_answer())
        {
            return;
        }

        // This lock acquires the bbb mutex on creation. When it goes out of scope,
        // it's dtor calls big_boot_barrier::notify().
        big_boot_barrier::scoped_lock lock(get_big_boot_barrier());

        // register all ids with this locality
        header.ids.register_ids_on_worker_loc();

        runtime_distributed& rt = get_runtime_distributed();
        agas::addressing_service& agas_client = naming::get_agas_client();

        if (HPX_UNLIKELY(agas_client.get_status() != hpx::state::starting))
        {
            HPX_THROW_EXCEPTION(hpx::error::internal_server_error,
                "agas::notify_worker", "locality {} has launched early",
                rt.here());
        }

        util::runtime_configuration& cfg = rt.get_config();

        // set our prefix
        agas_client.set_local_locality(header.prefix);
        agas_client.register_console(header.agas_endpoints);
        cfg.parse("assigned locality",
            hpx::util::format("hpx.locality!={1}",
                naming::get_locality_id_from_gid(header.prefix)));

        // store the full addresses of the agas servers in our local service
        agas_client.component_ns_.reset(new detail::hosted_component_namespace(
            header.component_ns_address));
        agas_client.locality_ns_.reset(
            new detail::hosted_locality_namespace(header.locality_ns_address));
        naming::gid_type const& here = agas::get_locality();

        // register runtime support component
        naming::gid_type runtime_support_gid(
            header.prefix.get_msb(), rt.get_runtime_support_lva());
        naming::address const runtime_support_address(here,
            components::get_component_type<
                components::server::runtime_support>(),
            rt.get_runtime_support_lva());
        agas_client.bind_local(runtime_support_gid, runtime_support_address);

        runtime_support_gid.set_lsb(static_cast<std::uint64_t>(0));
        agas_client.bind_local(runtime_support_gid, runtime_support_address);

        // Assign the initial parcel gid range to the parcelport.
        rt.init_id_pool_range();

        // store number of initial localities
        cfg.set_num_localities(header.num_localities);

        // prevent adding a core-offset if the user provided explicit affinity
        // bindings
        bool const explicit_core_assignment =
            cfg.get_entry("hpx.bind-provided", "0") != "0";

        // store number of used cores by other localities
        cfg.set_first_used_core(
            explicit_core_assignment ? 0 : header.used_cores);
        rt.assign_cores();

        // pre-cache all known locality endpoints in local AGAS
        agas_client.pre_cache_endpoints(header.endpoints);
    }
    // }}}

    void big_boot_barrier::apply_notification(
        std::uint32_t const source_locality_id,
        std::uint32_t const target_locality_id, parcelset::locality const& dest,
        notification_header&& hdr)
    {
        // This runs once the thread manager runs (see
        // parcelhandler::release_held), without the lock of the barrier.
        // Other localities may register meanwhile and add their endpoints
        // under that lock (see add_locality_endpoints), so take it while the
        // endpoints are copied. Not while sending: apply() may suspend.
        {
            std::lock_guard<std::mutex> lock(mtx);
            hdr.endpoints = localities;
        }
        apply(source_locality_id, target_locality_id, dest,
            notify_worker_action(), HPX_MOVE(hdr));
    }

    void big_boot_barrier::send_try_again(registration_header const& header)
    {
        // the registering locality has no id yet if it didn't ask for one
        std::uint32_t const target_locality_id =
            header.prefix != naming::invalid_gid ?
            naming::get_locality_id_from_gid(header.prefix) :
            1;

        // more than the connections to one locality that are kept by default
        constexpr std::size_t max_attempts = 10;

        send_try_again(target_locality_id,
            detail::get_bootstrap_endpoint(header.endpoints, here()),
            max_attempts);
    }

    void big_boot_barrier::send_try_again(
        std::uint32_t const target_locality_id, parcelset::locality const& dest,
        std::size_t const attempts)
    {
        notification_header hdr;
        hdr.try_again = true;

        // The connections that are still cached lead to the previous runtime of
        // the other locality. Sending fails for those, which removes them from
        // the cache. All other errors are ignored: the other locality repeats
        // its registration also if it gets no answer.
        apply_cb(
            0, target_locality_id, dest,
            [this, target_locality_id, dest, attempts](
                std::error_code const& ec, parcelset::parcel const&) {
                if (ec && ec.category() != hpx::get_hpx_category() &&
                    attempts > 1)
                {
                    send_try_again(target_locality_id, dest, attempts - 1);
                }
            },
            notify_worker_action(), HPX_MOVE(hdr));
    }

    bool big_boot_barrier::add_registration(std::uint64_t const id)
    {
        std::lock_guard<std::mutex> lock(mtx);
        return registrations.insert(id).second;
    }

    void big_boot_barrier::request_try_again()
    {
        {
            std::lock_guard<std::mutex> lock(mtx);
            try_again = true;
        }
        cond.notify_all();
    }

    void big_boot_barrier::send_refusal(registration_header const& header,
        std::uint32_t const target_locality_id, std::string const& reason)
    {
        // The refusal is kept: the other locality repeats its registration
        // until it gets an answer, and a repetition gets the refusal again
        // (see repeat_refusal), also if this one gets lost
        {
            std::lock_guard<std::mutex> lock(mtx);
            refusals.insert_or_assign(
                header.registration_id, refusal{target_locality_id, reason});
        }

        notification_header hdr;
        hdr.refused = reason;

        apply_cb(
            0, target_locality_id,
            detail::get_bootstrap_endpoint(header.endpoints, here()),
            [](std::error_code const&, parcelset::parcel const&) {},
            notify_worker_action(), HPX_MOVE(hdr));
    }

    bool big_boot_barrier::repeat_refusal(registration_header const& header)
    {
        refusal r{};
        {
            std::lock_guard<std::mutex> lock(mtx);
            auto const it = refusals.find(header.registration_id);
            if (it == refusals.end())
            {
                return false;
            }
            r = it->second;
        }

        send_refusal(header, r.target_locality_id, r.reason);
        return true;
    }

    void big_boot_barrier::send_late_answer(std::uint64_t const registration_id,
        std::uint32_t const locality_id, std::uint32_t const first_core,
        parcelset::locality const& dest, notification_header const& hdr)
    {
        // What the answer needs is kept. The other locality repeats its
        // registration until it gets an answer, and a repetition is answered
        // again (see repeat_answer), as this answer may get lost
        {
            std::lock_guard<std::mutex> lock(mtx);
            answers.insert_or_assign(
                registration_id, answer{locality_id, first_core});
        }

        // (once, unless a test has installed a hook)
        for (std::size_t n = detail::call_late_answer_hook(locality_id); n != 0;
            --n)
        {
            apply_late(0, locality_id, dest, notify_worker_action(), hdr);
        }
    }

    bool big_boot_barrier::repeat_answer(registration_header const& header)
    {
        answer a{};
        {
            std::lock_guard<std::mutex> lock(mtx);
            auto const it = answers.find(header.registration_id);
            if (it == answers.end())
            {
                return false;
            }
            a = it->second;
        }

        // The locality may have been removed from AGAS since it was answered.
        // Its id and its cores aren't its own anymore, it must not start with
        // them.
        naming::gid_type const prefix =
            naming::get_gid_from_locality_id(a.locality_id);
        if (naming::get_agas_client()
                .locality_ns_->resolve_locality(prefix)
                .empty())
        {
            send_refusal(header, a.locality_id,
                "it was removed while it was registering");
            return true;
        }

        notification_header hdr;
        {
            std::lock_guard<std::mutex> lock(mtx);
            hdr =
                detail::make_notification(*this, header, prefix, a.first_core);
        }

        send_late_answer(header.registration_id, a.locality_id, a.first_core,
            detail::get_bootstrap_endpoint(header.endpoints, here()), hdr);
        return true;
    }

    bool big_boot_barrier::accept_answer()
    {
        std::lock_guard<std::mutex> lock(mtx);
        return !std::exchange(answered, true);
    }

    void big_boot_barrier::refuse_registration(std::string const& reason)
    {
        {
            std::lock_guard<std::mutex> lock(mtx);
            refused = reason;
        }
        cond.notify_all();
    }

    void big_boot_barrier::add_locality_endpoints(
        std::uint32_t const locality_id,
        parcelset::endpoints_type const& endpoints_data)
    {
        if (localities.size() < static_cast<std::size_t>(locality_id) + 1)
            localities.resize(static_cast<std::size_t>(locality_id) + 1);

        localities[static_cast<std::size_t>(locality_id)] = endpoints_data;
    }

    ///////////////////////////////////////////////////////////////////////////////
    void big_boot_barrier::spin()
    {
        std::unique_lock<std::mutex> lock(mtx);
        while (connected != 0 && !aborted_)
        {
            cond.wait(lock);    //-V1089
        }

        // Startup failed: do not touch AGAS, just return.
        if (aborted_)
        {
            return;
        }

        // pre-cache all known locality endpoints in local AGAS on locality 0 as well
        if (service_mode::bootstrap == service_type)
        {
            agas::addressing_service& agas_client = naming::get_agas_client();
            agas_client.pre_cache_endpoints(localities);
        }
    }

    // Send the registration to the root locality until it is answered.
    //
    // The message may reach a root locality that is still shutting down its
    // previous runtime. That one either asks to try again, closes the
    // connection, or drops the message without any notice if its threads have
    // stopped already. All repetitions have the same id. The root locality
    // registers this one only once, and repeats its answer, which may have been
    // lost.
    void big_boot_barrier::register_with_root(registration_header const& hdr)
    {
        using namespace std::chrono_literals;

        constexpr std::chrono::milliseconds try_again_delay = 100ms;
        constexpr std::chrono::milliseconds max_delay = 60s;

        // Starting many localities may take a while, don't flood the root
        // locality with repetitions if there is no sign of a problem.
        std::chrono::milliseconds delay = 5s;

        // refused counts as answered, see below
        auto const registered = [this] {
            return connected == 0 || !refused.empty();
        };

        std::unique_lock<std::mutex> lock(mtx);
        while (!registered())
        {
            try_again = false;

            {
                unlock_guard<std::unique_lock<std::mutex>> ul(lock);

                // random first parcel id
                apply_cb(
                    static_cast<std::uint32_t>(std::random_device{}()), 0,
                    bootstrap_agas,
                    [this](
                        std::error_code const& ec, parcelset::parcel const& p) {
                        handle_registration_sent(ec, p);
                    },
                    register_worker_action(), hdr);
            }

            cond.wait_for(
                lock, delay, [&] { return registered() || try_again; });

            if (try_again)
            {
                delay = try_again_delay;
                cond.wait_for(lock, delay, registered);
            }
            else
            {
                delay = (std::min) (2 * delay, max_delay);
            }
        }

        // The root locality has refused to register this one, which can't
        // start then
        if (!refused.empty())
        {
            std::string const reason = refused;
            lock.unlock();
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "big_boot_barrier::register_with_root",
                "the root locality has refused to register this locality: {}",
                reason);
        }
    }

    void big_boot_barrier::handle_registration_sent(
        std::error_code const& ec, parcelset::parcel const& p)
    {
        // A connection that breaks belonged to a root locality that has
        // stopped since. HPX reports with its own errors that no connection
        // could be established at all, which is fatal.
        if (ec && ec.category() != hpx::get_hpx_category())
        {
            request_try_again();
            return;
        }
        parcelset::parcelport::early_pending_parcel_handler(ec, p);
    }

    inline std::size_t get_number_of_bootstrap_connections(
        util::runtime_configuration const& ini)
    {
        service_mode const service_type = ini.get_agas_service_mode();
        std::size_t result = 1;

        if (service_mode::bootstrap == service_type)
        {
            std::size_t const num_localities =
                static_cast<std::size_t>(ini.get_num_localities());
            result = num_localities ? num_localities - 1 : 0;
        }

        return result;
    }

    big_boot_barrier::big_boot_barrier(parcelset::parcelport* pp_,
        parcelset::endpoints_type const& endpoints_,
        util::runtime_configuration const& ini_)
      : pp(pp_)
      , endpoints(endpoints_)
      , service_type(ini_.get_agas_service_mode())
      , bootstrap_agas(pp_ ? pp_->agas_locality(ini_) : parcelset::locality())
      , cond()
      , mtx()
      , connected(get_number_of_bootstrap_connections(ini_))
      , aborted_(false)
    {
        // register all not registered typenames
        if (service_type == service_mode::bootstrap)
        {
            detail::register_unassigned_typenames();
            // store endpoints of root locality for later
            add_locality_endpoints(0, get_endpoints());
        }
    }

    void big_boot_barrier::wait_bootstrap()
    {    // {{{
        HPX_ASSERT(service_mode::bootstrap == service_type);

        // the root just waits until all localities have connected
        spin();
    }    // }}}

    namespace detail {

        std::uint32_t get_number_of_pus_in_cores(std::uint32_t const num_cores)
        {
            threads::topology const& top = threads::create_topology();

            std::uint32_t num_pus = 0;
            for (std::uint32_t i = 0; i != num_cores; ++i)
            {
                std::uint32_t const num_pus_core = static_cast<std::uint32_t>(
                    top.get_number_of_core_pus(static_cast<std::size_t>(i)));
                if (num_pus_core == ~static_cast<std::uint32_t>(0))
                    return num_cores;    // assume one pu per core

                num_pus += num_pus_core;
            }

            return num_pus;
        }
    }    // namespace detail

    void big_boot_barrier::wait_hosted(std::string const& locality_name,
        naming::address::address_type const& primary_ns_server,
        naming::address::address_type const& symbol_ns_server,
        bool is_connecting)
    {    // {{{
        HPX_ASSERT(service_mode::bootstrap != service_type);

        // any worker sends a request for registration and waits
        HPX_ASSERT(nullptr != primary_ns_server);
        HPX_ASSERT(nullptr != symbol_ns_server);

        runtime& rt = get_runtime_distributed();

        // get the number of cores we need for our locality. This respects the
        // affinity description. Cores that are partially used are counted as well
        std::uint32_t const cores_needed = rt.assign_cores();
        std::uint32_t const num_threads =
            static_cast<std::uint32_t>(rt.get_config().get_os_thread_count());

        naming::gid_type suggested_prefix;

        std::string const locality_str =
            rt.get_config().get_entry("hpx.locality", "-1");
        if (locality_str != "-1")
        {
            suggested_prefix = naming::get_gid_from_locality_id(
                util::from_string<std::uint32_t>(locality_str, -1));
        }

        // pre-load all unassigned ids
        detail::unassigned_typename_sequence const unassigned(true);

        // contact the bootstrap AGAS node
        std::random_device rd;
        registration_header const hdr(
            parcelset::get_parcel_handler().endpoints(), primary_ns_server,
            symbol_ns_server, cores_needed, num_threads, locality_name,
            unassigned, suggested_prefix, is_connecting,
            std::uniform_int_distribution<std::uint64_t>()(rd),
            rt.get_config().get_entry("hpx.locality_name", ""));

        // returns once the registration is complete
        register_with_root(hdr);
    }    // }}}

    // 26110: Caller failing to hold lock 'this->mtx' before calling function
#if defined(HPX_MSVC)
#pragma warning(push)
#pragma warning(disable : 26110)
#endif
    void big_boot_barrier::notify()
    {
        agas::addressing_service const& agas_client = naming::get_agas_client();

        bool notify = false;
        {
            std::lock_guard<std::mutex> lk(mtx, std::adopt_lock);
            if (!aborted_ && agas_client.get_status() == hpx::state::starting)
            {
                --connected;
                if (connected == 0)
                    notify = true;
            }
        }
        if (notify)
            cond.notify_all();
    }
#if defined(HPX_MSVC)
#pragma warning(pop)
#endif

    ///////////////////////////////////////////////////////////////////////////////
    struct bbb_tag;

    void create_big_boot_barrier(parcelset::parcelport* pp_,
        parcelset::endpoints_type const& endpoints_,
        util::runtime_configuration const& ini_)
    {
        util::reinitializable_static<std::shared_ptr<big_boot_barrier>, bbb_tag>
            bbb;
        if (bbb.get())
        {
            HPX_THROW_EXCEPTION(hpx::error::internal_server_error,
                "create_big_boot_barrier",
                "create_big_boot_barrier was called more than once");
        }
        bbb.get().reset(new big_boot_barrier(pp_, endpoints_, ini_));
    }

    void destroy_big_boot_barrier()
    {
        util::reinitializable_static<std::shared_ptr<big_boot_barrier>, bbb_tag>
            bbb;
        // called from ~addressing_service, also when the runtime's
        // construction failed before the barrier was created
        bbb.get().reset();
    }

    void big_boot_barrier::abort()
    {
        // Abort wakes bootstrap waiters, but does not release held startup
        // work. If construction unwinds before release_held(), the
        // parcel-handler destructor drops that work.
        {
            std::lock_guard<std::mutex> lk(mtx);
            if (aborted_)
            {
                return;
            }
            aborted_ = true;
            connected = 0;
        }

        cond.notify_all();
    }
    void abort_big_boot_barrier()
    {
        util::reinitializable_static<std::shared_ptr<big_boot_barrier>, bbb_tag>
            bbb;
        // no-op if construction failed before the barrier existed
        if (bbb.get())
        {
            bbb.get()->abort();
        }
    }

    big_boot_barrier& get_big_boot_barrier()
    {
        util::reinitializable_static<std::shared_ptr<big_boot_barrier>, bbb_tag>
            bbb;
        if (!bbb.get())
        {
            HPX_THROW_EXCEPTION(hpx::error::internal_server_error,
                "get_big_boot_barrier",
                "big_boot_barrier has not been created yet");
        }
        return *(bbb.get());
    }
}    // namespace hpx::agas

#endif
