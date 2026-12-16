//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/collectives/config/defines.hpp>
#include <hpx/collectives/detail/engine/mailbox.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/type_support.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <typeinfo>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace hpx::collectives::detail::engine {

    registry_entry::~registry_entry() = default;
    op_state_base::~op_state_base() = default;

    namespace {

        /// Lightweight immutable sentinel for msg_phase::shm_claim entries.
        class claim_entry final : public registry_entry
        {
        public:
            [[nodiscard]] registry_entry_kind entry_kind()
                const noexcept override
            {
                return registry_entry_kind::claim;
            }

            [[nodiscard]] std::type_info const* payload_type()
                const noexcept override
            {
                return nullptr;
            }

            void seed_pending_error(
                std::uint32_t, std::uint32_t, std::string) noexcept override
            {
            }

            void deliver_error(
                std::uint32_t, std::uint32_t, std::string) noexcept override
            {
            }
        };

        /// Type-agnostic placeholder buffered when error parcels arrive
        /// before the target op_state<T> or overflow_box<T> is created.
        /// Accessed exclusively under the owning shard's mutex so early
        /// arrivals can never race with replacement by a typed entry.
        class pending_error_entry final : public registry_entry
        {
        public:
            struct record
            {
                std::uint32_t round = 0;
                std::uint32_t sender = 0;
                std::string message;
            };

            [[nodiscard]] registry_entry_kind entry_kind()
                const noexcept override
            {
                return registry_entry_kind::pending_error;
            }

            [[nodiscard]] std::type_info const* payload_type()
                const noexcept override
            {
                return nullptr;
            }

            void seed_pending_error(std::uint32_t round, std::uint32_t sender,
                std::string error_msg) noexcept override
            {
                append_locked(round, sender, HPX_MOVE(error_msg));
            }

            void deliver_error(std::uint32_t round, std::uint32_t sender,
                std::string error_msg) noexcept override
            {
                append_locked(round, sender, HPX_MOVE(error_msg));
            }

            void append_locked(std::uint32_t round, std::uint32_t sender,
                std::string error_msg) noexcept
            {
                try
                {
                    for (auto const& existing : errors_)
                    {
                        if (existing.round == round &&
                            existing.sender == sender)
                        {
                            return;
                        }
                    }
                    errors_.push_back(
                        record{round, sender, HPX_MOVE(error_msg)});
                }
                catch (...)
                {
                    return;
                }
            }

            std::vector<record> take_errors_locked() noexcept
            {
                return HPX_MOVE(errors_);
            }

        private:
            std::vector<record> errors_;
        };

        [[nodiscard]] bool types_match(
            std::type_info const* a, std::type_info const* b) noexcept
        {
            return a == b || (a != nullptr && b != nullptr && *a == *b);
        }

        class sharded_registry
        {
            static constexpr std::size_t num_shards = 64;
            static constexpr std::size_t max_retired_per_shard = 128;

            struct alignas(64) shard
            {
                hpx::spinlock mtx;
                std::unordered_map<registry_key,
                    std::shared_ptr<registry_entry>, registry_key::hash>
                    entries;
                std::unordered_set<registry_key, registry_key::hash>
                    retired_set;
                std::array<registry_key, max_retired_per_shard> retired_ring{};
                std::size_t retired_head = 0;
                std::size_t retired_count = 0;
            };

            shard& shard_for(registry_key const& key) noexcept
            {
                return shards_[registry_key::hash{}(key) & (num_shards - 1)];
            }

            static void record_retired_locked(
                shard& sh, registry_key const& key)
            {
                if (sh.retired_set.find(key) != sh.retired_set.end())
                {
                    return;
                }
                if (sh.retired_count == max_retired_per_shard)
                {
                    sh.retired_set.erase(sh.retired_ring[sh.retired_head]);
                }
                else
                {
                    ++sh.retired_count;
                }
                sh.retired_ring[sh.retired_head] = key;
                sh.retired_set.insert(key);
                sh.retired_head = (sh.retired_head + 1) % max_retired_per_shard;
            }

        public:
            registry_acquire_result acquire(registry_key const& key,
                registry_entry_kind expected_kind,
                std::type_info const* expected_type, entry_factory_fn factory)
            {
                shard& sh = shard_for(key);
                std::shared_ptr<registry_entry> replaced;
                registry_acquire_result result{};

                {
                    std::lock_guard lock(sh.mtx);
                    auto it = sh.entries.find(key);
                    if (it != sh.entries.end())
                    {
                        if (it->second->entry_kind() ==
                            registry_entry_kind::pending_error)
                        {
                            auto* pending = static_cast<pending_error_entry*>(
                                it->second.get());
                            auto created = factory(key);
                            auto buffered = pending->take_errors_locked();
                            for (auto& err : buffered)
                            {
                                created->seed_pending_error(err.round,
                                    err.sender, HPX_MOVE(err.message));
                            }
                            replaced = HPX_MOVE(it->second);
                            it->second = created;
                            result.entry = HPX_MOVE(created);
                            result.status = acquire_status::ok;
                        }
                        else if (it->second->entry_kind() == expected_kind &&
                            types_match(
                                it->second->payload_type(), expected_type))
                        {
                            result.entry = it->second;
                            result.status = acquire_status::ok;
                        }
                        else
                        {
                            result.entry = it->second;
                            result.status = acquire_status::type_mismatch;
                        }
                    }
                    else if (sh.retired_set.find(key) != sh.retired_set.end())
                    {
                        result.status = acquire_status::retired;
                    }
                    else
                    {
                        auto created = factory(key);
                        sh.entries.emplace(key, created);
                        result.entry = HPX_MOVE(created);
                        result.status = acquire_status::ok;
                    }
                }
                return result;
            }

            bool claim_once(registry_key const& key)
            {
                shard& sh = shard_for(key);
                std::lock_guard lock(sh.mtx);
                if (sh.entries.find(key) != sh.entries.end() ||
                    sh.retired_set.find(key) != sh.retired_set.end())
                {
                    return false;
                }
                sh.entries.emplace(key, claim_sentinel_);
                return true;
            }

            void cancel(registry_key const& key) noexcept
            {
                shard& sh = shard_for(key);
                std::shared_ptr<registry_entry> removed;

                {
                    std::lock_guard lock(sh.mtx);
                    auto it = sh.entries.find(key);
                    if (it != sh.entries.end())
                    {
                        removed = HPX_MOVE(it->second);
                        sh.entries.erase(it);
                    }
                    try
                    {
                        record_retired_locked(sh, key);
                    }
                    catch (...)
                    {
                        HPX_UNUSED(0);
                    }
                }
                // `removed` is destroyed outside the shard lock.
            }

            void deliver_error(
                msg_header const& header, std::string error_msg) noexcept
            {
                registry_key const key = header.key();
                shard& sh = shard_for(key);
                std::shared_ptr<registry_entry> target;

                try
                {
                    std::lock_guard lock(sh.mtx);
                    auto it = sh.entries.find(key);
                    if (it != sh.entries.end())
                    {
                        if (it->second->entry_kind() ==
                            registry_entry_kind::pending_error)
                        {
                            // Append under the shard lock so concurrent
                            // acquire() cannot replace the placeholder before
                            // this arrival is recorded.
                            static_cast<pending_error_entry*>(it->second.get())
                                ->append_locked(header.round, header.sender,
                                    HPX_MOVE(error_msg));
                            return;
                        }
                        target = it->second;
                    }
                    else
                    {
                        if (sh.retired_set.find(key) != sh.retired_set.end())
                        {
                            return;
                        }
                        auto placeholder =
                            std::make_shared<pending_error_entry>();
                        placeholder->seed_pending_error(
                            header.round, header.sender, HPX_MOVE(error_msg));
                        sh.entries.emplace(key, HPX_MOVE(placeholder));
                        return;
                    }
                }
                catch (...)
                {
                    return;
                }

                // Always deliver outside the shard lock.
                if (target)
                {
                    target->deliver_error(
                        header.round, header.sender, HPX_MOVE(error_msg));
                }
            }

            void release(registry_key const& key,
                registry_entry const* expected, bool retire) noexcept
            {
                shard& sh = shard_for(key);
                std::shared_ptr<registry_entry> removed;

                {
                    std::lock_guard lock(sh.mtx);
                    auto it = sh.entries.find(key);
                    if (it != sh.entries.end() &&
                        (expected == nullptr || it->second.get() == expected))
                    {
                        removed = HPX_MOVE(it->second);
                        sh.entries.erase(it);
                        if (retire)
                        {
                            try
                            {
                                record_retired_locked(sh, key);
                            }
                            catch (...)
                            {
                                HPX_UNUSED(0);
                            }
                        }
                    }
                }
                // `removed` is destroyed outside the shard lock.
            }

            void clear() noexcept
            {
                std::vector<std::shared_ptr<registry_entry>> leftover;
                for (auto& sh : shards_)
                {
                    std::lock_guard lock(sh.mtx);
                    for (auto& kv : sh.entries)
                    {
                        try
                        {
                            leftover.push_back(HPX_MOVE(kv.second));
                        }
                        catch (...)
                        {
                            continue;
                        }
                    }
                    sh.entries.clear();
                    sh.retired_set.clear();
                    sh.retired_ring = {};
                    sh.retired_head = 0;
                    sh.retired_count = 0;
                }
                // Destroy collected entries outside all shard locks.
            }

        private:
            std::shared_ptr<registry_entry> claim_sentinel_ =
                std::make_shared<claim_entry>();
            std::array<shard, num_shards> shards_{};
        };

        sharded_registry& global_registry()
        {
            static sharded_registry reg;
            return reg;
        }

        struct lifecycle_state
        {
            std::mutex mtx;
            std::uint64_t runtime_gen = 1;
            std::uint64_t registered_gen = 0;
            std::atomic<bool> fast_registered{false};
        };

        lifecycle_state& lifecycle()
        {
            static lifecycle_state state;
            return state;
        }

        void on_runtime_exit()
        {
            {
                auto& state = lifecycle();
                std::lock_guard lock(state.mtx);
                ++state.runtime_gen;
                state.fast_registered.store(false, std::memory_order_release);
            }
            registry_clear();
        }

        void ensure_exit_hook_registered() noexcept
        {
            auto& state = lifecycle();
            if (state.fast_registered.load(std::memory_order_acquire))
            {
                return;
            }
            try
            {
                std::lock_guard lock(state.mtx);
                if (state.registered_gen == state.runtime_gen)
                {
                    return;
                }
                if (hpx::get_runtime_ptr() == nullptr || hpx::is_stopped())
                {
                    return;
                }
                if (hpx::register_on_exit(&on_runtime_exit))
                {
                    state.registered_gen = state.runtime_gen;
                    state.fast_registered.store(
                        true, std::memory_order_release);
                }
            }
            catch (...)
            {
                return;
            }
        }
    }    // namespace

    void deliver_error_rpc(msg_header header, std::string error_msg) noexcept
    {
        registry_deliver_error(header, HPX_MOVE(error_msg));
    }
}    // namespace hpx::collectives::detail::engine

HPX_PLAIN_DIRECT_ACTION(hpx::collectives::detail::engine::deliver_error_rpc,
    collectives_engine_deliver_error_action)

namespace hpx::collectives::detail::engine {

    registry_acquire_result registry_acquire_entry(registry_key const& key,
        registry_entry_kind expected_kind, std::type_info const* expected_type,
        entry_factory_fn factory)
    {
        ensure_exit_hook_registered();
        return global_registry().acquire(
            key, expected_kind, expected_type, factory);
    }

    void registry_release_entry(registry_key const& key,
        registry_entry const* expected, bool retire) noexcept
    {
        global_registry().release(key, expected, retire);
    }

    bool registry_claim_once(registry_key const& key)
    {
        ensure_exit_hook_registered();
        return global_registry().claim_once(key);
    }

    void registry_release_claim(registry_key const& key) noexcept
    {
        global_registry().release(key, nullptr, /*retire=*/true);
    }

    void registry_cancel_entry(registry_key const& key) noexcept
    {
        ensure_exit_hook_registered();
        global_registry().cancel(key);
    }

    void registry_deliver_error(
        msg_header const& header, std::string error_msg) noexcept
    {
        ensure_exit_hook_registered();
        global_registry().deliver_error(header, HPX_MOVE(error_msg));
    }

    void post_error_message(hpx::id_type const& target,
        msg_header const& header, std::string error_msg)
    {
        hpx::post(::collectives_engine_deliver_error_action(), target, header,
            HPX_MOVE(error_msg));
    }

    void registry_clear() noexcept
    {
        global_registry().clear();
    }
}    // namespace hpx::collectives::detail::engine

#endif    // !HPX_COMPUTE_DEVICE_CODE
