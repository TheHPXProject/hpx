//  Copyright (c) 2011 Bryce Adelstein-Lelbach
//  Copyright (c) 2012-2026 Hartmut Kaiser
//  Copyright (c) 2016 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/modules/util.hpp>

#include <hpx/agas_base/server/symbol_namespace.hpp>

#include <atomic>
#include <cstdint>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <regex>
#include <string>
#include <utility>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::agas {

    naming::gid_type bootstrap_symbol_namespace_gid()
    {
        return naming::gid_type(agas::symbol_ns_msb, agas::symbol_ns_lsb);
    }

    hpx::id_type bootstrap_symbol_namespace_id()
    {
        return {agas::symbol_ns_msb, agas::symbol_ns_lsb,
            hpx::id_type::management_type::unmanaged};
    }
}    // namespace hpx::agas

namespace hpx::agas::server {

    namespace {

        // Deliver the outcome of an (asynchronous) credit split to the LCO
        // that subscribed to the name. The split either produced a gid that
        // carries its share of the credits, or it failed (for instance,
        // because the incref request to the owner of the gid failed). In the
        // latter case, the error is handed to the LCO, so that whoever waits
        // on it sees the failure instead of waiting forever.
        void deliver_split_gid(char const* function_name,
            std::string const& name, hpx::id_type const& lco,
            hpx::future<naming::gid_type>&& f)
        {
            try
            {
                naming::gid_type const new_gid = f.get();

                set_lco_value(lco, new_gid);

                LAGAS_(info).format("symbol_namespace::{1}, notify: key({2}), "
                                    "new_gid({3})",
                    function_name, name, new_gid);
            }
            catch (...)
            {
                LAGAS_(warning).format(
                    "symbol_namespace::{1}, notify: key({2}), "
                    "splitting the credit failed",
                    function_name, name);

                // propagate the error to the waiting side
                set_lco_error(lco, std::current_exception());
            }
        }

        // Trigger the given LCO with a copy of the gid stored for a name.
        //
        // The receiving end expects to keep the referenced object alive, so
        // the stored gid's credit has to be split. If the stored gid has
        // enough credits left, the split happens right away and the LCO is
        // triggered inline. If its credits are exhausted, new credits have to
        // be requested from the owner of the gid (an incref round trip that
        // may go to another locality and may take arbitrarily long). In this
        // case, we do not wait for the split to complete but attach a
        // continuation that triggers the LCO once the new credits have
        // arrived. This keeps the caller (bind or on_event, which might have
        // been invoked inline by a local client) from blocking on a remote
        // locality.
        //
        // The function must not be called while holding the mutex protecting
        // the GID table, as the split may suspend (lock verification) and may
        // send parcels.
        //
        // The shared_ptr keeps the stored gid alive until the split has
        // completed (the asynchronous part of the split updates the stored
        // gid in place, see naming::detail::postprocess_incref), even if the
        // name is unbound concurrently. The continuation captures everything
        // it needs by value and never touches the GID table.
        void trigger_lco_with_split_gid(char const* function_name,
            std::string const& name,
            std::shared_ptr<naming::gid_type> stored_gid,
            hpx::id_type const& lco)
        {
            hpx::future_or_value<naming::gid_type> split =
                naming::detail::split_gid_if_needed(*stored_gid);

            if (split.has_value())
            {
                // fast path: enough credits were left, no round trip needed
                naming::gid_type const new_gid = HPX_MOVE(split).get_value();

                stored_gid.reset();
                set_lco_value(lco, new_gid);

                LAGAS_(info).format("symbol_namespace::{1}, notify: key({2}), "
                                    "new_gid({3})",
                    function_name, name, new_gid);
                return;
            }

            HPX_ASSERT(split.has_future());
            hpx::future<naming::gid_type> f = HPX_MOVE(split).get_future();

            // The split might have completed (or failed) already, no need to
            // schedule a continuation in this case.
            if (f.is_ready())
            {
                stored_gid.reset();
                deliver_split_gid(function_name, name, lco, HPX_MOVE(f));
                return;
            }

            // Run the continuation on a new HPX thread: the future becomes
            // ready in the context of the thread that processes the incref
            // response, and triggering the LCO may run arbitrary continuations
            // attached to it (it is a local promise more often than not).
            //
            // The returned future is intentionally not waited for: the
            // continuation handles all errors itself.
            [[maybe_unused]] hpx::future<void> done = f.then(hpx::launch::async,
                [function_name, name, stored_gid = HPX_MOVE(stored_gid), lco](
                    hpx::future<naming::gid_type>&& split_f) mutable {
                    stored_gid.reset();
                    deliver_split_gid(
                        function_name, name, lco, HPX_MOVE(split_f));
                });
        }
        naming::gid_type copy_gid(naming::gid_type const& gid)
        {
            std::lock_guard lock(gid.get_mutex());
            return gid;
        }
    }    // namespace

    struct symbol_namespace::binding : naming::gid_type
    {
        explicit binding(naming::gid_type const& gid)
          : naming::gid_type(gid)
          , identity_(naming::detail::get_stripped_gid(gid))
        {
        }

        ~binding()
        {
            if (unbound_)
            {
                unbound_->result.get_gid() = *this;
                if (!naming::detail::has_credits(*this))
                    unbound_->result.make_unmanaged();
                unbound_->ready.set_value(HPX_MOVE(unbound_->result));
            }
        }

        // Comparing a name does not require locking its mutable credits.
        naming::gid_type const identity_;

        // Only the thread removing this entry sets the promise. Its last
        // reader delivers the credits after completing any outstanding split.
        struct pending_unbind
        {
            explicit pending_unbind(naming::gid_type const& identity)
              : result(identity, hpx::id_type::management_type::managed)
            {
            }

            hpx::id_type result;
            hpx::promise<hpx::id_type> ready;
        };
        std::optional<pending_unbind> unbound_;
    };

    void symbol_namespace::register_server_instance(
        char const* servicename, std::uint32_t locality_id, error_code& ec)
    {
        // set locality_id for this component
        if (locality_id == naming::invalid_locality_id)
            locality_id = 0;    // if not given, we're on the root

        this->base_type::set_locality_id(locality_id);

        // now register this AGAS instance with AGAS :-P
        instance_name_ = agas::service_instance_name(
            servicename, agas::server::symbol_namespace_service_name);

        // register a gid (not the id) to avoid AGAS holding a reference to this
        // component
        agas::register_name(
            launch::sync, instance_name_, get_unmanaged_id().get_gid(), ec);
    }

    void symbol_namespace::unregister_server_instance(error_code& ec) const
    {
        if (!instance_name_.empty())
        {
            agas::unregister_name(launch::sync, instance_name_, ec);
        }
        this->base_type::finalize();
    }

    void symbol_namespace::finalize() const
    {
        if (!instance_name_.empty())
        {
            error_code ec(throwmode::lightweight);
            agas::unregister_name(launch::sync, instance_name_, ec);
        }
    }

    bool symbol_namespace::bind(
        std::string const& key, naming::gid_type const& gid_)
    {
        util::scoped_timer<std::atomic<std::int64_t>> update(
            counter_data_.bind_.time_, counter_data_.bind_.enabled_);
        counter_data_.increment_bind_count();

        std::unique_lock<mutex_type> l(mutex_);

        naming::gid_type gid = gid_;

        auto const it = gids_.find(key);
        if (auto const end = gids_.end(); it != end)
        {
            if (it->second->identity_ != gid)
            {
                l.unlock();
                LAGAS_(info).format(
                    "symbol_namespace::bind, key({1}), gid({2}), "
                    "response(no_success)",
                    key, gid);
                return false;
            }

            // An unbind waits for this reference before handing off the
            // credits, even if the name is rebound after the lookup.
            auto entry = it->second;
            l.unlock();

            auto const credits = naming::detail::get_credit_from_gid(gid);
            std::unique_lock gid_lock(entry->get_mutex());
            auto const old_credit = naming::detail::get_credit_from_gid(*entry);
            naming::detail::add_credit_to_gid(*entry, credits);
            gid_lock.unlock();

            LAGAS_(info).format("symbol_namespace::bind, key({1}), gid({2}), "
                                "old_credit({3}), new_credit({4})",
                key, gid, old_credit, old_credit + credits);
            return true;
        }

        if (HPX_UNLIKELY(!util::insert_checked(
                gids_.emplace(key, std::make_shared<binding>(gid)))))
        {
            l.unlock();

            HPX_THROW_EXCEPTION(hpx::error::lock_error,
                "symbol_namespace::bind",
                "GID table insertion failed due to a locking error or "
                "memory corruption");
        }

        // handle registered events
        if (auto const [first, last] = on_event_data_.equal_range(key);
            first != last)
        {
            std::vector<hpx::id_type> lcos;

            auto iter = first;
            while (iter != last)
            {
                lcos.push_back(iter->second);
                ++iter;
            }

            on_event_data_.erase(first, last);

            // notify all LCOS which were registered with this name
            for (hpx::id_type const& id : lcos)
            {
                // re-locate the entry in the GID table for each LCO anew, as we
                // need to unlock the mutex protecting the table for each
                // iteration below
                auto gid_it = gids_.find(key);
                if (gid_it == gids_.end())
                {
                    l.unlock();

                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "symbol_namespace::bind",
                        "unable to re-locate the entry in the GID table");
                }

                {
                    // hold on to the gid while the map is unlocked
                    std::shared_ptr<naming::gid_type> current_gid =
                        gid_it->second;

                    unlock_guard<std::unique_lock<mutex_type>> ul(l);

                    // split the credit as the receiving end will expect to keep
                    // the object alive, trigger the lco once the split is done
                    // (without waiting for it if new credits must be requested)
                    trigger_lco_with_split_gid(
                        "bind", key, HPX_MOVE(current_gid), id);
                }
            }
        }

        l.unlock();

        LAGAS_(info).format(
            "symbol_namespace::bind, key({1}), gid({2})", key, gid);

        return true;
    }

    naming::gid_type symbol_namespace::resolve(std::string const& key)
    {
        util::scoped_timer<std::atomic<std::int64_t>> update(
            counter_data_.resolve_.time_, counter_data_.resolve_.enabled_);
        counter_data_.increment_resolve_count();

        std::unique_lock<mutex_type> l(mutex_);

        auto const it = gids_.find(key);
        if (auto const end = gids_.end(); it == end)
        {
            l.unlock();

            LAGAS_(info).format(
                "symbol_namespace::resolve, key({1}), response(no_success)",
                key);

            return naming::invalid_gid;
        }

        // hold on to gid before unlocking the map
        std::shared_ptr<naming::gid_type> const current_gid(it->second);

        l.unlock();

        naming::gid_type gid = naming::detail::split_gid_if_needed(
            hpx::launch::sync, *current_gid);

        LAGAS_(info).format("symbol_namespace::resolve, key({1}), "
                            "stored_gid({2}), gid({3})",
            key, copy_gid(*current_gid), gid);

        return gid;
    }

    hpx::future<hpx::id_type> symbol_namespace::try_unbind_async(
        std::string const& key, naming::gid_type const* expected)
    {
        util::scoped_timer<std::atomic<std::int64_t>> update(
            counter_data_.unbind_.time_, counter_data_.unbind_.enabled_);
        counter_data_.increment_unbind_count();

        std::unique_lock<mutex_type> l(mutex_);
        auto const it = gids_.find(key);
        if (it == gids_.end() ||
            (expected != nullptr && it->second->identity_ != *expected))
        {
            l.unlock();
            if (expected == nullptr)
            {
                LAGAS_(info).format(
                    "symbol_namespace::unbind, key({1}), response(no_success)",
                    key);
            }
            return {};
        }

        auto& pending = it->second->unbound_.emplace(it->second->identity_);
        auto ready = pending.ready.get_future();
        auto entry = HPX_MOVE(it->second);
        gids_.erase(it);
        l.unlock();
        // The last reader fulfils the promise outside the namespace lock.
        // If the caller abandoned its future, the managed result returns
        // the credits when the shared state is destroyed.
        if (expected == nullptr)
        {
            LAGAS_(info).format("symbol_namespace::unbind, key({1}), gid({2})",
                key, entry->identity_);
        }
        entry.reset();
        return ready;
    }

    naming::gid_type symbol_namespace::unbind(std::string const& key)
    {
        auto removed = try_unbind_async(key);
        if (!removed.valid())
            return naming::invalid_gid;
        auto result = removed.get();
        return naming::detail::move_gid(result.get_gid());
    }

    std::pair<bool, hpx::id_type> symbol_namespace::unbind_if_equals(
        std::string const& key, naming::gid_type const& expected)
    {
        auto removed = try_unbind_async(key, &expected);
        if (!removed.valid())
            return {false, hpx::invalid_id};
        return {true, removed.get()};
    }

    symbol_namespace::iterate_names_return_type symbol_namespace::iterate(
        std::string const& pattern)
    {
        util::scoped_timer<std::atomic<std::int64_t>> update(
            counter_data_.iterate_names_.time_,
            counter_data_.iterate_names_.enabled_);
        counter_data_.increment_iterate_names_count();

        std::map<std::string, naming::gid_type> found;

        std::optional<std::regex> rx;
        if (pattern.find_first_of("*?[]") != std::string::npos)
        {
            rx.emplace(util::regex_from_pattern(pattern, throws));
        }

        gid_table_type entries;
        {
            std::lock_guard<mutex_type> l(mutex_);
            for (auto const& entry : gids_)
            {
                if (rx ? std::regex_match(entry.first, *rx) :
                         pattern.empty() || pattern == entry.first)
                {
                    entries.insert(entry);
                }
            }
        }
        auto return_credits = hpx::experimental::scope_fail([&found] {
            for (auto const& item : found)
            {
                if (naming::detail::has_credits(item.second))
                    naming::decrement_refcnt(item.second);
            }
        });
        for (auto& [key, entry] : entries)
        {
            auto& result = found[key];
            result =
                naming::detail::split_gid_if_needed(hpx::launch::sync, *entry);
            entry.reset();
        }

        LAGAS_(info).format("symbol_namespace::iterate");

        return found;
    }

    bool symbol_namespace::on_event(std::string const& name,
        bool call_for_past_events, hpx::id_type const& lco)
    {
        util::scoped_timer<std::atomic<std::int64_t>> update(
            counter_data_.on_event_.time_, counter_data_.on_event_.enabled_);
        counter_data_.increment_on_event_count();

        std::unique_lock<mutex_type> l(mutex_);

        bool handled = false;

        if (call_for_past_events)
        {
            if (auto const it = gids_.find(name); it != gids_.end())
            {
                // split the credit as the receiving end will expect to keep the
                // object alive
                {
                    // hold on to entry while map is unlocked
                    std::shared_ptr<naming::gid_type> current_gid(it->second);

                    unlock_guard<std::unique_lock<mutex_type>> ul(l);

                    // The name is already bound to an id: trigger the LCO with
                    // it. If the stored gid's credits are exhausted, the split
                    // has to request new credits from the gid's owner, which
                    // might be a remote (and slow) locality. Do not wait for
                    // this round trip here, the LCO is triggered (with the new
                    // gid or with the error) once the split has completed.
                    // This keeps local callers (the client side calls this
                    // function inline if the name's symbol namespace is local)
                    // from blocking.
                    trigger_lco_with_split_gid(
                        "on_event", name, HPX_MOVE(current_gid), lco);

                    // the LCO has been (or will be) triggered, no need to
                    // register it for future events
                    handled = true;
                }
            }
        }

        if (!handled)
        {
            [[maybe_unused]] auto const it = on_event_data_.emplace(name, lco);

            // This overload of insert always returns the iterator pointing
            // to the inserted value. It should never point to end
            HPX_ASSERT_LOCKED(l, it != on_event_data_.end());
        }

        l.unlock();

        LAGAS_(info).format("symbol_namespace::on_event: name({1})", name);

        return true;
    }

    bool symbol_namespace::cancel_on_event(
        std::string const& name, hpx::id_type const& lco)
    {
        std::unique_lock<mutex_type> l(mutex_);

        bool removed = false;
        auto const [first, last] = on_event_data_.equal_range(name);
        for (auto it = first; it != last;)
        {
            if (it->second == lco)
            {
                it = on_event_data_.erase(it);
                removed = true;
            }
            else
            {
                ++it;
            }
        }

        l.unlock();

        LAGAS_(info).format(
            "symbol_namespace::cancel_on_event: name({1}), removed({2})", name,
            removed);

        return removed;
    }

    // access current counter values
    std::int64_t symbol_namespace::counter_data::get_bind_count(bool reset)
    {
        return util::get_and_reset_value(bind_.count_, reset);
    }

    std::int64_t symbol_namespace::counter_data::get_resolve_count(bool reset)
    {
        return util::get_and_reset_value(resolve_.count_, reset);
    }

    std::int64_t symbol_namespace::counter_data::get_unbind_count(bool reset)
    {
        return util::get_and_reset_value(unbind_.count_, reset);
    }

    std::int64_t symbol_namespace::counter_data::get_iterate_names_count(
        bool reset)
    {
        return util::get_and_reset_value(iterate_names_.count_, reset);
    }

    std::int64_t symbol_namespace::counter_data::get_on_event_count(bool reset)
    {
        return util::get_and_reset_value(on_event_.count_, reset);
    }

    std::int64_t symbol_namespace::counter_data::get_overall_count(bool reset)
    {
        return util::get_and_reset_value(bind_.count_, reset) +
            util::get_and_reset_value(resolve_.count_, reset) +
            util::get_and_reset_value(unbind_.count_, reset) +
            util::get_and_reset_value(iterate_names_.count_, reset) +
            util::get_and_reset_value(on_event_.count_, reset);
    }

    void symbol_namespace::counter_data::enable_all()
    {
        bind_.enabled_ = true;
        resolve_.enabled_ = true;
        unbind_.enabled_ = true;
        iterate_names_.enabled_ = true;
        on_event_.enabled_ = true;
    }

    // access execution time counters
    std::int64_t symbol_namespace::counter_data::get_bind_time(bool reset)
    {
        return util::get_and_reset_value(bind_.time_, reset);
    }

    std::int64_t symbol_namespace::counter_data::get_resolve_time(bool reset)
    {
        return util::get_and_reset_value(resolve_.time_, reset);
    }

    std::int64_t symbol_namespace::counter_data::get_unbind_time(bool reset)
    {
        return util::get_and_reset_value(unbind_.time_, reset);
    }

    std::int64_t symbol_namespace::counter_data::get_iterate_names_time(
        bool reset)
    {
        return util::get_and_reset_value(iterate_names_.time_, reset);
    }

    std::int64_t symbol_namespace::counter_data::get_on_event_time(bool reset)
    {
        return util::get_and_reset_value(on_event_.time_, reset);
    }

    std::int64_t symbol_namespace::counter_data::get_overall_time(bool reset)
    {
        return util::get_and_reset_value(bind_.time_, reset) +
            util::get_and_reset_value(resolve_.time_, reset) +
            util::get_and_reset_value(unbind_.time_, reset) +
            util::get_and_reset_value(iterate_names_.time_, reset) +
            util::get_and_reset_value(on_event_.time_, reset);
    }

    // increment counter values
    void symbol_namespace::counter_data::increment_bind_count()
    {
        if (bind_.enabled_)
        {
            ++bind_.count_;
        }
    }

    void symbol_namespace::counter_data::increment_resolve_count()
    {
        if (resolve_.enabled_)
        {
            ++resolve_.count_;
        }
    }

    void symbol_namespace::counter_data::increment_unbind_count()
    {
        if (unbind_.enabled_)
        {
            ++unbind_.count_;
        }
    }

    void symbol_namespace::counter_data::increment_iterate_names_count()
    {
        if (iterate_names_.enabled_)
        {
            ++iterate_names_.count_;
        }
    }

    void symbol_namespace::counter_data::increment_on_event_count()
    {
        if (on_event_.enabled_)
        {
            ++on_event_.count_;
        }
    }
}    // namespace hpx::agas::server
