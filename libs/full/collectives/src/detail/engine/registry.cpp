//  Copyright (c) 2026 Anshuman Agrawal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/collectives/detail/engine/registry.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/synchronization.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <typeinfo>
#include <unordered_map>
#include <utility>
#include <vector>

namespace hpx::collectives::detail::engine {

    registry_entry::~registry_entry() = default;

    namespace {

        /// Keeps the errors that arrive before the payload type is known. Only
        /// used under the lock of its shard.
        class pending_errors final : public registry_entry
        {
        public:
            struct record
            {
                msg_header header;
                std::string message;
            };

            [[nodiscard]] std::type_info const* payload_type()
                const noexcept override
            {
                return nullptr;
            }

            void seed_error(msg_header const& header,
                std::string error_msg) noexcept override
            {
                // the first error decides
                if (!first)
                {
                    first.emplace(record{header, HPX_MOVE(error_msg)});
                }
            }

            void deliver_error(msg_header const& header,
                std::string error_msg) noexcept override
            {
                seed_error(header, HPX_MOVE(error_msg));
            }

            [[nodiscard]] bool abandon() noexcept override
            {
                return true;
            }

            std::optional<record> first;
        };

        /// The finished generations of one site. Generations that follow each
        /// other share one range, so the size grows with the number of gaps
        /// and not with the number of operations.
        class generation_set
        {
        public:
            [[nodiscard]] bool contains(std::uint64_t gen) const noexcept
            {
                auto const next = ranges_.upper_bound(gen);
                return next != ranges_.begin() &&
                    gen <= std::prev(next)->second;
            }

            void insert(std::uint64_t gen)
            {
                if (contains(gen))
                {
                    return;
                }

                auto const next = ranges_.upper_bound(gen);
                bool const joins_next =
                    next != ranges_.end() && next->first == gen + 1;
                std::uint64_t const last = joins_next ? next->second : gen;

                if (next != ranges_.begin() &&
                    std::prev(next)->second + 1 == gen)
                {
                    std::prev(next)->second = last;
                }
                else
                {
                    ranges_.emplace_hint(next, gen, last);
                }

                if (joins_next)
                {
                    ranges_.erase(next);
                }
            }

        private:
            // first generation of a range -> its last one
            std::map<std::uint64_t, std::uint64_t> ranges_;
        };

        struct site_key
        {
            comm_key comm;
            std::uint32_t site = 0;

            bool operator==(site_key const&) const noexcept = default;

            struct hash
            {
                std::size_t operator()(site_key const& key) const noexcept
                {
                    std::size_t seed = comm_key::hash{}(key.comm);
                    combine_hash(seed, key.site);
                    return seed;
                }
            };
        };

        site_key site_of(registry_key const& key) noexcept
        {
            return {key.comm, key.dest_site};
        }

        struct entry_slot
        {
            op_kind kind;
            std::shared_ptr<registry_entry> entry;
        };

        // The entries of one site, by generation.
        using entry_map = std::unordered_map<std::uint64_t, entry_slot>;

        /// Everything the registry knows about one site of a communicator.
        struct site_state
        {
            entry_map entries;
            generation_set finished;

            // The localities of all sites, and the handle that watches them.
            std::vector<std::uint32_t> localities;
            void const* watch = nullptr;

            // Set once, a communicator never recovers from a lost locality.
            std::optional<std::uint32_t> lost_locality;

            [[nodiscard]] bool uses_locality(std::uint32_t id) const noexcept
            {
                return std::find(localities.begin(), localities.end(), id) !=
                    localities.end();
            }
        };

        using site_map =
            std::unordered_map<site_key, site_state, site_key::hash>;

        std::string lost_locality_message(std::uint32_t id)
        {
            return hpx::util::format(
                "locality {} was lost, the communicator can't be used anymore",
                id);
        }

        /// An error of another kind of operation shows that the sites use
        /// different ones: this site has to tell all others.
        void check_kind(
            op_kind kind, msg_header& header, std::string& error_msg)
        {
            if (header.kind != kind && header.flags == msg_flags::error)
            {
                header.sender = unknown_sender;
                header.flags = msg_flags::mismatch;
                error_msg = mismatch_message;
            }
        }

        /// Fail an operation on a thread of its own: its continuations may
        /// wait for another operation that is about to fail as well.
        void fail_entry(registry_key const& key,
            std::shared_ptr<registry_entry> entry,
            std::uint32_t lost_locality) noexcept
        {
            msg_header header{};
            header.comm = key.comm;
            header.generation = key.gen;
            header.sender = unknown_sender;
            header.dest_site = key.dest_site;
            header.kind = key.kind;
            header.flags = msg_flags::locality_lost;

            auto fail = [header, entry = HPX_MOVE(entry),
                            lost_locality]() noexcept {
                std::string message;
                try
                {
                    message = lost_locality_message(lost_locality);
                }
                catch (...)
                {
                    message.clear();
                }
                entry->deliver_error(header, HPX_MOVE(message));
            };

            try
            {
                hpx::post(fail);
            }
            catch (...)
            {
                fail();
            }
        }

        class registry
        {
            static constexpr std::size_t num_shards = 64;

            // All state of a site is in one shard: looking up an entry,
            // checking for a finished generation, and checking for a lost
            // locality happen under the same lock. Entries are never invoked
            // or destroyed under it, except for pending_errors.
            //
            // Nothing is added once the runtime has stopped. This is checked
            // under the lock, so clear() finds all that was added before.
            struct alignas(64) shard
            {
                hpx::spinlock mtx;
                site_map sites;
            };

            shard& shard_for(site_key const& key) noexcept
            {
                return shards_[site_key::hash{}(key) % num_shards];
            }

        public:
            registry_acquire_result acquire(registry_key const& key,
                std::type_info const& payload_type, entry_factory_type factory)
            {
                shard& sh = shard_for(site_of(key));
                std::lock_guard lock(sh.mtx);
                if (hpx::is_stopped())
                {
                    return {nullptr, acquire_status::stopped};
                }

                site_state& site = sh.sites[site_of(key)];
                if (site.lost_locality)
                {
                    return {nullptr, acquire_status::locality_lost,
                        *site.lost_locality};
                }

                auto const it = site.entries.find(key.gen);
                if (it == site.entries.end())
                {
                    if (site.finished.contains(key.gen))
                    {
                        return {nullptr, acquire_status::finished};
                    }
                    auto entry = factory(key);
                    site.entries.emplace(key.gen, entry_slot{key.kind, entry});
                    return {HPX_MOVE(entry), acquire_status::ok};
                }

                entry_slot& slot = it->second;
                std::type_info const* const type = slot.entry->payload_type();
                if (type == nullptr)
                {
                    // Only errors have arrived so far.
                    auto entry = factory(key);
                    auto& errors = static_cast<pending_errors&>(*slot.entry);
                    check_kind(
                        key.kind, errors.first->header, errors.first->message);
                    entry->seed_error(
                        errors.first->header, HPX_MOVE(errors.first->message));
                    slot = {key.kind, entry};    // may be of another kind
                    return {HPX_MOVE(entry), acquire_status::ok};
                }

                bool const same =
                    slot.kind == key.kind && *type == payload_type;
                return {slot.entry,
                    same ? acquire_status::ok : acquire_status::mismatch};
            }

            /// Remove the entry of \a key if it is \a expected, or any entry
            /// if that is nullptr, and mark the generation as finished.
            void finish(registry_key const& key,
                registry_entry const* expected) noexcept
            {
                shard& sh = shard_for(site_of(key));
                std::shared_ptr<registry_entry> removed;

                try
                {
                    std::lock_guard lock(sh.mtx);
                    if (hpx::is_stopped())
                    {
                        return;
                    }
                    if (expected != nullptr && !sh.sites.contains(site_of(key)))
                    {
                        return;    // the communicator is gone
                    }
                    site_state& site = sh.sites[site_of(key)];
                    auto const it = site.entries.find(key.gen);
                    if (it != site.entries.end())
                    {
                        if (expected != nullptr &&
                            it->second.entry.get() != expected)
                        {
                            return;
                        }
                        removed = HPX_MOVE(it->second.entry);
                        site.entries.erase(it);
                    }
                    site.finished.insert(key.gen);
                }
                catch (...)
                {
                    // Out of memory: a late message may stay until the
                    // communicator goes away.
                    return;
                }
            }

            void deliver_error(
                msg_header header, std::string error_msg) noexcept
            {
                registry_key const key = header.key();
                shard& sh = shard_for(site_of(key));
                std::shared_ptr<registry_entry> target;

                try
                {
                    std::lock_guard lock(sh.mtx);
                    if (hpx::is_stopped())
                    {
                        return;
                    }
                    site_state& site = sh.sites[site_of(key)];
                    auto const it = site.entries.find(key.gen);
                    if (it == site.entries.end())
                    {
                        if (site.lost_locality ||
                            site.finished.contains(key.gen))
                        {
                            return;
                        }
                        auto errors = std::make_shared<pending_errors>();
                        errors->seed_error(header, HPX_MOVE(error_msg));
                        site.entries.emplace(
                            key.gen, entry_slot{key.kind, HPX_MOVE(errors)});
                        return;
                    }
                    if (it->second.entry->payload_type() == nullptr)
                    {
                        return;    // an earlier error decides already
                    }
                    target = it->second.entry;
                    check_kind(it->second.kind, header, error_msg);
                }
                catch (...)
                {
                    return;
                }

                target->deliver_error(header, HPX_MOVE(error_msg));
            }

            void watch(site_key const& key, void const* handle,
                std::vector<std::uint32_t> locality_ids)
            {
                shard& sh = shard_for(key);
                bool usable = false;
                {
                    std::lock_guard lock(sh.mtx);
                    usable =
                        !hpx::is_stopped() && sh.sites[key].watch == nullptr;
                    if (usable)
                    {
                        site_state& site = sh.sites[key];
                        site.localities = HPX_MOVE(locality_ids);
                        site.watch = handle;
                    }
                }
                if (!usable)
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "engine::registry_watch_localities",
                        "the runtime has stopped, or the site is watched "
                        "already");
                }
            }

            void unwatch(site_key const& key, void const* handle) noexcept
            {
                shard& sh = shard_for(key);
                std::optional<site_state> removed;

                std::unique_lock lock(sh.mtx);
                auto const it = sh.sites.find(key);
                if (it != sh.sites.end() && it->second.watch == handle)
                {
                    removed.emplace(HPX_MOVE(it->second));
                    sh.sites.erase(it);
                }
                lock.unlock();    // before `removed` is destroyed
            }

            void locality_lost(std::uint32_t id) noexcept
            {
                for (auto& sh : shards_)
                {
                    while (true)
                    {
                        // Mark the site first, then fail its operations: one
                        // that starts now either sees the mark or is among the
                        // ones failed below.
                        site_key site;
                        entry_map running;
                        {
                            std::lock_guard lock(sh.mtx);
                            auto const it = std::find_if(sh.sites.begin(),
                                sh.sites.end(), [id](auto const& kv) {
                                    return !kv.second.lost_locality &&
                                        kv.second.uses_locality(id);
                                });
                            if (it == sh.sites.end())
                            {
                                break;
                            }
                            site = it->first;
                            it->second.lost_locality = id;
                            running.swap(it->second.entries);
                        }

                        for (auto& [gen, slot] : running)
                        {
                            fail_entry({site.comm, site.site, gen, slot.kind},
                                HPX_MOVE(slot.entry), id);
                        }
                    }
                }
            }

            void clear() noexcept
            {
                for (auto& sh : shards_)
                {
                    site_map removed;
                    std::unique_lock lock(sh.mtx);
                    removed.swap(sh.sites);
                    lock.unlock();    // before `removed` is destroyed
                }
            }

        private:
            std::array<shard, num_shards> shards_{};
        };

        std::shared_ptr<registry> const& global_registry()
        {
            static std::shared_ptr<registry> const reg =
                std::make_shared<registry>();
            return reg;
        }

        std::mutex exit_mtx;
        std::atomic<bool> exit_function_registered{false};

        void on_runtime_exit()
        {
            {
                // A runtime that is started again needs a new registration.
                std::lock_guard lock(exit_mtx);
                exit_function_registered = false;
            }
            global_registry()->clear();
        }

        /// Payloads can refer to components, and a runtime that is started
        /// again uses the same ids again: nothing may outlive the runtime.
        void clear_on_runtime_exit()
        {
            if (exit_function_registered)
            {
                return;
            }
            std::lock_guard lock(exit_mtx);
            // The runtime is marked as stopped before it calls its on_exit
            // functions. It calls this one if it hasn't stopped afterwards.
            if (!exit_function_registered && !hpx::is_stopped() &&
                hpx::register_on_exit(&on_runtime_exit) && !hpx::is_stopped())
            {
                exit_function_registered = true;
            }
        }

        /// Forgets the site once the last copy of the handle goes away.
        struct locality_watch
        {
            explicit locality_watch(site_key const& k)
              : key(k)
              , reg(global_registry())
            {
            }

            locality_watch(locality_watch const&) = delete;
            locality_watch(locality_watch&&) = delete;
            locality_watch& operator=(locality_watch const&) = delete;
            locality_watch& operator=(locality_watch&&) = delete;

            ~locality_watch()
            {
                reg->unwatch(key, this);
            }

            site_key key;

            // A communicator can outlive the static objects of this file.
            std::shared_ptr<registry> reg;
        };
    }    // namespace

    registry_acquire_result registry_acquire_entry(registry_key const& key,
        std::type_info const& payload_type, entry_factory_type factory)
    {
        clear_on_runtime_exit();
        return global_registry()->acquire(key, payload_type, factory);
    }

    void registry_finish_entry(
        registry_key const& key, registry_entry const& entry) noexcept
    {
        global_registry()->finish(key, &entry);
    }

    void registry_cancel_entry(registry_key const& key) noexcept
    {
        global_registry()->finish(key, nullptr);
    }

    void registry_deliver_error(
        msg_header const& header, std::string error_msg) noexcept
    {
        try
        {
            clear_on_runtime_exit();
        }
        catch (...)
        {
            return;
        }
        global_registry()->deliver_error(header, HPX_MOVE(error_msg));
    }

    std::shared_ptr<void const> registry_watch_localities(comm_key const& comm,
        std::uint32_t site, std::vector<std::uint32_t> locality_ids)
    {
        clear_on_runtime_exit();

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
        // Handlers can't be removed. Adding this one twice does no harm, but
        // no site may be watched before it was added.
        static std::atomic<bool> handler_added{false};
        if (!handler_added)
        {
            hpx::parcelset::detail::add_locality_lost_handler(
                &registry_locality_lost);
            handler_added = true;
        }
#endif

        site_key const key{comm, site};
        auto handle = std::make_shared<locality_watch const>(key);
        global_registry()->watch(key, handle.get(), locality_ids);

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
        // HPX records a loss before it calls the handlers: a loss that the
        // handler missed because the site was not watched yet is seen here.
        for (std::uint32_t const id : locality_ids)
        {
            if (hpx::parcelset::detail::was_locality_lost(id))
            {
                registry_locality_lost(id);
            }
        }
#endif
        return handle;
    }

    void registry_locality_lost(std::uint32_t locality_id) noexcept
    {
        global_registry()->locality_lost(locality_id);
    }

    std::exception_ptr make_lost_locality_exception(
        std::uint32_t locality_id) noexcept
    {
        try
        {
            return hpx::parcelset::with_lost_locality(
                HPX_GET_EXCEPTION(hpx::error::locality_was_disconnected,
                    "collectives::engine", lost_locality_message(locality_id)),
                locality_id);
        }
        catch (...)
        {
            return std::current_exception();
        }
    }
}    // namespace hpx::collectives::detail::engine

#endif
