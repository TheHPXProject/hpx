////////////////////////////////////////////////////////////////////////////////
//  Copyright (c) 2011 Bryce Adelstein-Lelbach
//  Copyright (c) 2016 Thomas Heller
//  Copyright (c) 2012-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
////////////////////////////////////////////////////////////////////////////////

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/hashing.hpp>
#include <hpx/modules/parcelset_base.hpp>

#include <hpx/agas_base/server/symbol_namespace.hpp>
#include <hpx/agas_base/symbol_namespace.hpp>

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <map>
#include <string>
#include <utility>
#include <vector>

using hpx::agas::server::symbol_namespace;

HPX_DEFINE_COMPONENT_NAME(symbol_namespace, hpx_symbol_namespace)
HPX_DEFINE_GET_COMPONENT_TYPE_STATIC(symbol_namespace,
    to_int(components::component_enum_type::agas_symbol_namespace))

HPX_REGISTER_ACTION_ID(symbol_namespace::bind_action,
    symbol_namespace_bind_action, hpx::actions::symbol_namespace_bind_action_id)

HPX_REGISTER_ACTION_ID(symbol_namespace::resolve_action,
    symbol_namespace_resolve_action,
    hpx::actions::symbol_namespace_resolve_action_id)

HPX_REGISTER_ACTION_ID(symbol_namespace::unbind_action,
    symbol_namespace_unbind_action,
    hpx::actions::symbol_namespace_unbind_action_id)

HPX_REGISTER_ACTION_ID(symbol_namespace::unbind_if_equals_action,
    symbol_namespace_unbind_if_equals_action,
    hpx::actions::symbol_namespace_unbind_if_equals_action_id)

HPX_REGISTER_ACTION_ID(symbol_namespace::iterate_action,
    symbol_namespace_iterate_action,
    hpx::actions::symbol_namespace_iterate_action_id)

HPX_REGISTER_ACTION_ID(symbol_namespace::on_event_action,
    symbol_namespace_on_event_action,
    hpx::actions::symbol_namespace_on_event_action_id)

HPX_REGISTER_ACTION_ID(symbol_namespace::cancel_on_event_action,
    symbol_namespace_cancel_on_event_action,
    hpx::actions::symbol_namespace_cancel_on_event_action_id)

namespace hpx::agas {

    namespace {

        // Wait for the result of a (possibly remote) symbol namespace request,
        // but not for longer than the AGAS RPC timeout (hpx.agas.rpc_timeout).
        // A remote symbol namespace that does not answer (for instance,
        // because its locality is overloaded or gone) would otherwise block
        // the caller without bound. On timeout, this throws an hpx::exception
        // with error::future_wait_timed_out (the same as the hosted
        // locality and component namespaces do). The addressing_service
        // converts this into an error reported through its error_code
        // overloads.
        //
        // Requests that are handled locally return a ready future, they are
        // never delayed by this.
        template <typename T>
        T wait_for_symbol_namespace(hpx::future<T>&& f, char const* name)
        {
            return hpx::wait_or_handle_timeout(
                HPX_MOVE(f), name, hpx::agas::get_rpc_timeout());
        }
    }    // namespace

    naming::gid_type symbol_namespace::get_service_instance(
        std::uint32_t const service_locality_id)
    {
        constexpr naming::gid_type service(
            agas::symbol_ns_msb, agas::symbol_ns_lsb);
        return naming::replace_locality_id(service, service_locality_id);
    }

    naming::gid_type symbol_namespace::get_service_instance(
        naming::gid_type const& dest, error_code& ec)
    {
        std::uint32_t const service_locality_id =
            naming::get_locality_id_from_gid(dest);
        if (service_locality_id == naming::invalid_locality_id)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "symbol_namespace::get_service_instance",
                "can't retrieve a valid locality id from global address "
                "({1}): ",
                dest);
            return {};
        }
        return get_service_instance(service_locality_id);
    }

    bool symbol_namespace::is_service_instance(naming::gid_type const& gid)
    {
        return gid.get_lsb() == agas::symbol_ns_lsb &&
            (gid.get_msb() & ~naming::gid_type::locality_id_mask) ==
            (agas::symbol_ns_msb & ~naming::gid_type::locality_id_mask);
    }

    hpx::id_type symbol_namespace::symbol_namespace_locality(
        std::string const& key)
    {
        // if key starts with '/<locality_id>' use that as the service locality
        if (key.size() > 2 && key[0] == '/' && std::isdigit(key[1]))
        {
            std::string::size_type const p =
                key.find_first_not_of("0123456789", 1);
            if (p != std::string::npos && key[p] == '/')
            {
                std::int32_t const locality_id =
                    util::from_string<std::int32_t>(key.substr(1, p - 1), -1);

                if (static_cast<std::uint32_t>(locality_id) !=
                    naming::invalid_locality_id)
                {
                    return {get_service_instance(locality_id),
                        hpx::id_type::management_type::unmanaged};
                }
            }
        }

        // otherwise generate locality_id from the key's hash value
        util::jenkins_hash const hash;
        std::uint32_t const hash_value =
            hash(key) % get_initial_num_localities();

        return {get_service_instance(hash_value),
            hpx::id_type::management_type::unmanaged};
    }

    symbol_namespace::symbol_namespace()
      : server_(std::make_unique<server::symbol_namespace>())
    {
    }

    naming::address_type symbol_namespace::ptr() const
    {
        return server_.get();
    }

    naming::address symbol_namespace::addr() const
    {
        return {agas::get_locality(),
            to_int(components::component_enum_type::agas_symbol_namespace),
            this->ptr()};
    }

    hpx::id_type symbol_namespace::gid() const
    {
        return {get_service_instance(agas::get_locality()),
            hpx::id_type::management_type::unmanaged};
    }

    hpx::future<bool> symbol_namespace::bind_async(
        [[maybe_unused]] std::string const& key,
        [[maybe_unused]] naming::gid_type const& gid) const
    {
        hpx::id_type dest = symbol_namespace_locality(key);

        if (naming::get_locality_id_from_id(dest) == agas::get_locality_id())
        {
            return hpx::make_ready_future(server_->bind(key, gid));
        }

#if !defined(HPX_COMPUTE_DEVICE_CODE)
        constexpr server::symbol_namespace::bind_action action;
        return hpx::async(action, HPX_MOVE(dest), key, gid);
#else
        HPX_ASSERT(false);
        return hpx::make_ready_future(true);
#endif
    }

    bool symbol_namespace::bind([[maybe_unused]] std::string const& key,
        [[maybe_unused]] naming::gid_type const& gid) const
    {
        hpx::id_type dest = symbol_namespace_locality(key);

        if (naming::get_locality_id_from_id(dest) == agas::get_locality_id())
        {
            return server_->bind(key, gid);
        }

#if !defined(HPX_COMPUTE_DEVICE_CODE)
        // bound the wait for the remote symbol namespace
        constexpr server::symbol_namespace::bind_action action;
        return wait_for_symbol_namespace(
            hpx::async(action, HPX_MOVE(dest), key, gid),
            "symbol_namespace::bind");
#else
        HPX_ASSERT(false);
        return true;
#endif
    }

    hpx::future<hpx::id_type> symbol_namespace::resolve_async(
        std::string const& key) const
    {
        hpx::id_type dest = symbol_namespace_locality(key);

        if (naming::get_locality_id_from_id(dest) == agas::get_locality_id())
        {
            naming::gid_type const raw_gid = server_->resolve(key);

            if (naming::detail::has_credits(raw_gid))
            {
                return hpx::make_ready_future(hpx::id_type(
                    raw_gid, hpx::id_type::management_type::managed));
            }

            return hpx::make_ready_future(hpx::id_type(
                raw_gid, hpx::id_type::management_type::unmanaged));
        }

#if !defined(HPX_COMPUTE_DEVICE_CODE)
        constexpr server::symbol_namespace::resolve_action action;
        return hpx::async(action, HPX_MOVE(dest), key);
#else
        HPX_ASSERT(false);
        return hpx::make_ready_future(hpx::id_type{});
#endif
    }

    hpx::id_type symbol_namespace::resolve(std::string const& key) const
    {
        // the future is ready if the key is handled locally, otherwise bound
        // the wait for the remote symbol namespace
        return wait_for_symbol_namespace(
            resolve_async(key), "symbol_namespace::resolve");
    }

    hpx::future<hpx::id_type> symbol_namespace::unbind_async(
        std::string key) const
    {
        hpx::id_type dest = symbol_namespace_locality(key);

        if (naming::get_locality_id_from_id(dest) == agas::get_locality_id())
        {
            naming::gid_type const raw_gid = server_->unbind(HPX_MOVE(key));

            if (naming::detail::has_credits(raw_gid))
            {
                return hpx::make_ready_future(hpx::id_type(
                    raw_gid, hpx::id_type::management_type::managed));
            }

            return hpx::make_ready_future(hpx::id_type(
                raw_gid, hpx::id_type::management_type::unmanaged));
        }

#if !defined(HPX_COMPUTE_DEVICE_CODE)
        constexpr server::symbol_namespace::unbind_action action;
        return hpx::async(action, HPX_MOVE(dest), HPX_MOVE(key));
#else
        HPX_ASSERT(false);
        return hpx::make_ready_future(hpx::id_type{});
#endif
    }

    hpx::id_type symbol_namespace::unbind(std::string key) const
    {
        // the future is ready if the key is handled locally, otherwise bound
        // the wait for the remote symbol namespace
        return wait_for_symbol_namespace(
            unbind_async(HPX_MOVE(key)), "symbol_namespace::unbind");
    }

    hpx::future<bool> symbol_namespace::unbind_if_equals_async(
        std::string key, naming::gid_type const& expected) const
    {
        hpx::id_type dest = symbol_namespace_locality(key);
        hpx::future<std::pair<bool, hpx::id_type>> removed;

        if (naming::get_locality_id_from_id(dest) == agas::get_locality_id())
        {
            removed = hpx::make_ready_future(
                server_->unbind_if_equals(key, expected));
        }
        else
        {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
            constexpr server::symbol_namespace::unbind_if_equals_action action;
            removed =
                hpx::async(action, HPX_MOVE(dest), HPX_MOVE(key), expected);
#else
            HPX_ASSERT(false);
            return hpx::make_ready_future(false);
#endif
        }

        // Destroying the returned managed id releases the binding's credits.
        return removed.then([](hpx::future<std::pair<bool, hpx::id_type>> f) {
            return f.get().first;
        });
    }

    hpx::future<bool> symbol_namespace::on_event(std::string const& name,
        bool call_for_past_events, hpx::id_type lco) const
    {
        hpx::id_type dest = symbol_namespace_locality(name);

        if (naming::get_locality_id_from_id(dest) == agas::get_locality_id())
        {
            return hpx::make_ready_future(
                server_->on_event(name, call_for_past_events, HPX_MOVE(lco)));
        }

#if !defined(HPX_COMPUTE_DEVICE_CODE)
        constexpr server::symbol_namespace::on_event_action action;
        return hpx::async(
            action, HPX_MOVE(dest), name, call_for_past_events, HPX_MOVE(lco));
#else
        return hpx::make_ready_future(true);
#endif
    }

    hpx::future<bool> symbol_namespace::cancel_on_event(
        std::string const& name, hpx::id_type const& lco) const
    {
        hpx::id_type dest = symbol_namespace_locality(name);

        if (naming::get_locality_id_from_id(dest) == agas::get_locality_id())
        {
            return hpx::make_ready_future(server_->cancel_on_event(name, lco));
        }

#if !defined(HPX_COMPUTE_DEVICE_CODE)
        constexpr server::symbol_namespace::cancel_on_event_action action;
        return hpx::async(action, HPX_MOVE(dest), name, lco);
#else
        return hpx::make_ready_future(false);
#endif
    }

    hpx::future<symbol_namespace::iterate_names_return_type>
    symbol_namespace::iterate_async(
        [[maybe_unused]] std::string const& pattern) const
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        using return_type = server::symbol_namespace::iterate_names_return_type;

        std::vector<std::uint32_t> const ids = agas::get_all_locality_ids();

        std::vector<hpx::future<return_type>> results;
        results.reserve(ids.size());
        for (auto const& id : ids)
        {
            hpx::id_type target(get_service_instance(id),
                hpx::id_type::management_type::unmanaged);

            constexpr server::symbol_namespace::iterate_action iterate_action;
            results.push_back(
                hpx::async(iterate_action, HPX_MOVE(target), pattern));
        }

        return hpx::dataflow(
            [ids](std::vector<hpx::future<return_type>>&& data) {
                std::map<std::string, hpx::id_type> result;
                for (std::size_t i = 0; i != data.size(); ++i)
                {
                    auto& f = data[i];

                    // A locality that was lost meanwhile is still listed
                    // until its loss has been handled everywhere. The names
                    // its part of the symbol namespace held are gone with
                    // it: it adds none, instead of failing the whole query.
                    // Only if the error names that locality, though: its
                    // part may also fail because of another locality that
                    // is lost (e.g. when it asks that one for credits of an
                    // id). That error comes back from the locality that was
                    // asked and names none, and skipping it would drop that
                    // locality's names without notice. Any other error is
                    // passed on.
                    if (f.has_exception())
                    {
                        std::exception_ptr const e = f.get_exception_ptr();
                        if (parcelset::is_locality_lost_error(e, ids[i]))
                        {
                            continue;
                        }
                        std::rethrow_exception(e);
                    }

                    for (auto& [k, v] : f.get())
                    {
                        bool const has_credits = naming::detail::has_credits(v);
                        result[k] = hpx::id_type(HPX_MOVE(v),
                            has_credits ?
                                hpx::id_type::management_type::managed :
                                hpx::id_type::management_type::unmanaged);
                    }
                }
                return result;
            },
            HPX_MOVE(results));
#else
        HPX_ASSERT(false);
        return hpx::make_ready_future(
            symbol_namespace::iterate_names_return_type{});
#endif
    }

    symbol_namespace::iterate_names_return_type symbol_namespace::iterate(
        std::string const& pattern) const
    {
        // iterate queries the symbol namespaces of all localities, bound the
        // wait for all of them
        return wait_for_symbol_namespace(
            iterate_async(pattern), "symbol_namespace::iterate");
    }

    ///////////////////////////////////////////////////////////////////////////
    void symbol_namespace::register_server_instance(
        std::uint32_t const locality_id) const
    {
        std::string const str("locality#" + std::to_string(locality_id) + "/");
        server_->register_server_instance(str.c_str(), locality_id);
    }

    void symbol_namespace::unregister_server_instance(error_code& ec) const
    {
        server_->unregister_server_instance(ec);
    }
}    // namespace hpx::agas
