//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/collectives/config/defines.hpp>

#include <hpx/collectives/create_communicator.hpp>
#include <hpx/collectives/detail/engine/fwd.hpp>
#include <hpx/collectives/detail/engine/schedule.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::collectives::detail {

    /// One engine per logical site. Async attachment initializes site metadata
    /// immediately and defers topology/SHM setup until ensure_setup_async().
    /// Setup publishes the topology once before setting setup_ready_.
    /// Concurrent operations retain a shared handle and may read topology
    /// without locking once is_setup_ready() is true. Never hold mutex_ across
    /// transport calls, user code or future completion.
    HPX_CXX_EXPORT class HPX_EXPORT collective_engine
      : public std::enable_shared_from_this<collective_engine>
    {
    public:
        ~collective_engine();

        collective_engine(collective_engine const&) = delete;
        collective_engine(collective_engine&&) = delete;
        collective_engine& operator=(collective_engine const&) = delete;
        collective_engine& operator=(collective_engine&&) = delete;

        /// Query the global engine setting for flat communicator creation.
        static bool direct_engine_enabled();

        /// Attach an engine with lazy topology setup without waiting for peers.
        static communicator attach_async(communicator c);

        /// Complete collective setup before returning the client.
        static communicator attach_sync(communicator c);

        /// True once collective setup has published topology and SHM state.
        [[nodiscard]] bool is_setup_ready() const noexcept
        {
            return setup_ready_.load(std::memory_order_acquire);
        }

        /// Trigger lazy collective setup once and return its shared completion.
        [[nodiscard]] hpx::shared_future<void> ensure_setup_async();

        [[nodiscard]] engine::comm_key key() const noexcept
        {
            return key_;
        }

        [[nodiscard]] std::uint32_t num_sites() const noexcept
        {
            return num_sites_;
        }

        [[nodiscard]] std::uint32_t this_site() const noexcept
        {
            return this_site_;
        }

        /// The root is fixed by communicator_data::root_site_ at setup.
        [[nodiscard]] std::uint32_t root_site() const noexcept
        {
            return root_site_;
        }

        /// \pre site is a logical index below num_sites().
        [[nodiscard]] hpx::id_type const& locality_of_site(
            std::uint32_t site) const noexcept
        {
            return site_locality_ids_[site];
        }

        /// \pre site is a logical index below num_sites().
        [[nodiscard]] std::uint32_t site_to_locality_id(
            std::uint32_t site) const noexcept
        {
            return site_to_locality_[site];
        }

        /// Automatic generations start above every explicit generation.
        /// \throws hpx::exception for zero or explicit use after automatic use.
        std::uint64_t resolve_generation(
            generation_arg gen, char const* op_name);

        /// Lazily cache only this site's rounds. Handles survive cache growth.
        [[nodiscard]] std::shared_ptr<engine::program const> program_for(
            engine::op_kind kind);

#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
        [[nodiscard]] std::shared_ptr<shm_state> const& shm() const noexcept
        {
            return shm_;
        }

        [[nodiscard]] bool has_shm() const noexcept
        {
            return static_cast<bool>(shm_);
        }

        /// Ordered scans require contiguous site ranges on all nodes.
        [[nodiscard]] bool shm_nodes_contiguous() const noexcept
        {
            return nodes_contiguous_;
        }

        [[nodiscard]] std::uint32_t num_nodes() const noexcept
        {
            return static_cast<std::uint32_t>(node_leaders_.size());
        }

        [[nodiscard]] std::uint32_t this_node() const noexcept
        {
            return this_node_;
        }

        [[nodiscard]] std::uint32_t root_node() const noexcept
        {
            return root_node_;
        }

        /// \pre node is a node index below num_nodes().
        [[nodiscard]] std::uint32_t node_leader_site(
            std::uint32_t node) const noexcept
        {
            return node_leaders_[node];
        }

        [[nodiscard]] hpx::id_type const& node_leader_locality(
            std::uint32_t node) const noexcept
        {
            return locality_of_site(node_leader_site(node));
        }

        /// Leader programs use node indices, rooted at the root site's node.
        /// \pre The calling site is its node's leader.
        [[nodiscard]] std::shared_ptr<engine::program const> leader_program_for(
            engine::op_kind kind);
#endif

    private:
        collective_engine() = default;

        static hpx::future<communicator> attach_async_future(communicator c);

        void finish_setup() noexcept;
        void clear_pending_server_id() noexcept;

        struct pending_setup
        {
            hpx::id_type server_id;
            engine::comm_key base_key;
            std::uint32_t locality_id = 0;
            std::uint64_t incarnation_id = 0;
            std::uint64_t host_hash = 0;
            std::uint64_t host_hash2 = 0;
            std::uint8_t shm_requested = 0;
            std::uint32_t slot_size = 8192;
            std::uint32_t slot_depth = 16;
        };

        engine::comm_key key_;
        std::uint32_t num_sites_ = 0;
        std::uint32_t this_site_ = 0;
        std::uint32_t root_site_ = 0;
        std::vector<std::uint32_t> site_to_locality_;
        std::vector<hpx::id_type> site_locality_ids_;

        // Setup publication state. setup_ready_ is released only after
        // topology and optional SHM state are written and server_id is
        // cleared. mutex_ serializes setup initiation, generation allocation,
        // and both program caches.
        std::atomic<bool> setup_ready_{false};
        pending_setup pending_;
        hpx::shared_future<void> setup_future_;

        std::mutex mutex_;
        std::uint64_t high_water_ = 0;
        std::uint64_t contiguous_gen_ = 0;
        std::set<std::uint64_t> seen_above_watermark_;
        bool automatic_ = false;
        using program_cache = std::unordered_map<engine::op_kind,
            std::shared_ptr<engine::program const>>;
        program_cache programs_;

#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
        std::shared_ptr<shm_state> shm_;
        bool nodes_contiguous_ = false;
        std::uint32_t this_node_ = 0;
        std::uint32_t root_node_ = 0;
        std::vector<std::uint32_t> node_leaders_;
        program_cache leader_programs_;
#endif
    };
}    // namespace hpx::collectives::detail

#include <hpx/config/warnings_suffix.hpp>
