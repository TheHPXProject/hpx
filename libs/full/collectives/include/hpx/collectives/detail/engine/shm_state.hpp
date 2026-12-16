//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/collectives/config/defines.hpp>

#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)

#include <hpx/assert.hpp>
#include <hpx/collectives/detail/engine/fwd.hpp>
#include <hpx/collectives/detail/engine/shm_slot.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <exception>
#include <memory>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::collectives::detail {

    HPX_CXX_EXPORT struct shm_topology
    {
        engine::comm_key comm;
        std::uint32_t num_sites = 0;
        std::uint32_t this_site = 0;
        std::uint32_t root_site = 0;
        std::uint32_t num_nodes = 0;
        std::uint32_t this_node = 0;
        std::uint32_t root_node = 0;
        std::uint32_t local_rank = 0;
        std::uint32_t local_size = 0;
        bool nodes_contiguous = false;
        std::vector<std::uint32_t> site_to_node;
        std::vector<std::uint32_t> site_to_local_rank;
        std::vector<std::uint32_t> node_leaders;
        std::vector<std::vector<std::uint32_t>> node_members;
        std::size_t slot_size = 8192;
        std::size_t slot_depth = 16;
    };

    HPX_CXX_EXPORT struct HPX_EXPORT shm_state
    {
        /// Create or attach during collective setup. Null requests fallback.
        static std::shared_ptr<shm_state> create_leader(
            shm_topology topo) noexcept;
        static std::shared_ptr<shm_state> attach_follower(
            shm_topology topo) noexcept;

        /// Keep leader topology without a mapping on a single-site node.
        static std::shared_ptr<shm_state> create_singleton_node(
            shm_topology topo);

        /// Drop the rendezvous name after the attachment agreement.
        void unlink_segment_name() noexcept;
        ~shm_state();

        shm_state(shm_state const&) = delete;
        shm_state& operator=(shm_state const&) = delete;

        shm_topology const topo;

        /// Follower rank to leader, indexed by the full generation.
        [[nodiscard]] shm_slot up_slot(
            std::uint32_t rank, std::uint64_t gen) const noexcept
        {
            HPX_ASSERT(rank > 0 && rank < topo.local_size);
            return slot((rank - 1) * topo.slot_depth, gen);
        }

        /// Leader to one follower.
        [[nodiscard]] shm_slot down_slot(
            std::uint32_t rank, std::uint64_t gen) const noexcept
        {
            HPX_ASSERT(rank > 0 && rank < topo.local_size);
            return slot(direction_slots_ + (rank - 1) * topo.slot_depth, gen);
        }

        /// Leader to all followers. Publish with topo.local_size - 1 readers.
        [[nodiscard]] shm_slot bcast_slot(std::uint64_t gen) const noexcept
        {
            return slot(2 * direction_slots_, gen);
        }

    private:
        explicit shm_state(shm_topology&& topology) noexcept;
        static std::shared_ptr<shm_state> map_segment(
            shm_topology&& topology, bool leader) noexcept;

        [[nodiscard]] shm_slot slot(
            std::size_t base, std::uint64_t gen) const noexcept
        {
            HPX_ASSERT(slots_ != nullptr);
            auto const i = base + (gen - 1) % topo.slot_depth;
            return {*reinterpret_cast<shm_slot_header*>(slots_ + i * stride_),
                topo.slot_size};
        }

        char name_[31]{};
        std::atomic<bool> owns_name_{false};
        void* mapping_ = nullptr;
        std::byte* slots_ = nullptr;
        std::size_t total_bytes_ = 0;
        std::size_t stride_ = 0;
        std::size_t direction_slots_ = 0;
    };

    HPX_CXX_EXPORT struct HPX_EXPORT shm_op_base
      : std::enable_shared_from_this<shm_op_base>
    {
        virtual ~shm_op_base() = default;

        /// Atomic probes only. May race with advance on another worker.
        virtual bool is_ready() noexcept = 0;
        /// Run on an HPX thread. Return true once complete.
        virtual bool advance() = 0;
        /// Complete exceptionally and propagate failure to dependent peers.
        virtual void fail(std::exception_ptr ep) noexcept = 0;

        std::atomic<bool> scheduled_{false};
        std::atomic<bool> completed_{false};
        std::atomic<bool> wake_requested_{false};

        // Distinguish queued work from an advance already executing at exit.
        enum class phase
        {
            initial,
            waiting,
            running,
            stopping,
            finished
        };
        std::atomic<phase> phase_{phase::initial};
    };

    /// Register once, after initializing all state used by the operation.
    HPX_CXX_EXPORT HPX_EXPORT void register_shm_op(
        std::shared_ptr<shm_op_base> op);

    /// Request progress after publishing mailbox or inter-node data.
    HPX_CXX_EXPORT HPX_EXPORT void notify_shm_op(
        std::shared_ptr<shm_op_base> const& op) noexcept;
}    // namespace hpx::collectives::detail

#include <hpx/config/warnings_suffix.hpp>

#endif    // HPX_COLLECTIVES_HAVE_SHARED_MEMORY
