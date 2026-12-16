//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/collectives/config/defines.hpp>

#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
#include <hpx/collectives/detail/engine/shm_state.hpp>
#include <hpx/modules/functional.hpp>

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <new>
#include <utility>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace hpx::collectives::detail {

    namespace {
        constexpr std::uint64_t magic = 0x4850584353484d31ULL;
        constexpr std::uint32_t version = 1;

        struct alignas(64) shm_segment_header
        {
            std::uint64_t magic;
            std::uint64_t comm_msb;
            std::uint64_t comm_lsb;
            std::uint64_t slot_size;
            std::uint64_t slot_depth;
            std::uint64_t total_bytes;
            std::uint32_t version;
            std::uint32_t node_id;
            std::uint32_t local_size;
            std::atomic<std::uint32_t> ready_flag{0};
        };
        static_assert(sizeof(shm_segment_header) == 64);

        // Use fixed-width arithmetic so the name is independent of std::hash.
        std::uint64_t mix(std::uint64_t x) noexcept
        {
            x = (x ^ (x >> 30U)) * 0xbf58476d1ce4e5b9ULL;
            x = (x ^ (x >> 27U)) * 0x94d049bb133111ebULL;
            return x ^ (x >> 31U);
        }

        bool compute_layout(shm_topology const& t, std::size_t& stride,
            std::size_t& direction_slots, std::size_t& bytes) noexcept
        {
            constexpr auto header = sizeof(shm_segment_header);
            constexpr auto padding = alignof(shm_slot_header) - 1;
            if (t.local_size < 2 || t.slot_depth < 4 || t.slot_size < 64 ||
                t.slot_size > UINT32_MAX ||
                t.slot_size > SIZE_MAX - sizeof(shm_slot_header) - padding)
            {
                return false;
            }
            stride =
                (sizeof(shm_slot_header) + t.slot_size + padding) & ~padding;
            auto const max_slots = (SIZE_MAX - header) / stride;
            auto const followers = t.local_size - 1;
            if (t.slot_depth > max_slots ||
                followers > (max_slots / t.slot_depth - 1) / 2)
            {
                return false;
            }
            direction_slots = followers * t.slot_depth;
            bytes = header + (2 * direction_slots + t.slot_depth) * stride;
#if defined(__APPLE__)
            // Darwin reports the page-rounded shm length through fstat.
            auto const page = ::sysconf(_SC_PAGESIZE);
            if (page <= 0 || bytes > SIZE_MAX - static_cast<std::size_t>(page))
            {
                return false;
            }
            auto const size = static_cast<std::size_t>(page);
            bytes = ((bytes + size - 1) / size) * size;
#endif
            return bytes <= static_cast<std::uintmax_t>(
                                (std::numeric_limits<off_t>::max)());
        }
    }    // namespace

    shm_state::shm_state(shm_topology&& topology) noexcept
      : topo(HPX_MOVE(topology))
    {
    }

    std::shared_ptr<shm_state> shm_state::create_singleton_node(
        shm_topology topo)
    {
        if (topo.local_size != 1 || topo.local_rank != 0)
        {
            return nullptr;
        }
        return std::shared_ptr<shm_state>(new shm_state(HPX_MOVE(topo)));
    }

    std::shared_ptr<shm_state> shm_state::create_leader(
        shm_topology topo) noexcept
    {
        return map_segment(HPX_MOVE(topo), true);
    }

    std::shared_ptr<shm_state> shm_state::attach_follower(
        shm_topology topo) noexcept
    {
        return map_segment(HPX_MOVE(topo), false);
    }

    std::shared_ptr<shm_state> shm_state::map_segment(
        shm_topology&& topology, bool leader) noexcept
    {
        try
        {
            auto state =
                std::shared_ptr<shm_state>(new shm_state(HPX_MOVE(topology)));
            auto const& t = state->topo;
            auto& bytes = state->total_bytes_;
            if (t.local_rank >= t.local_size || (t.local_rank == 0) != leader ||
                !compute_layout(
                    t, state->stride_, state->direction_slots_, bytes))
            {
                return nullptr;
            }

            auto const key = mix(mix(t.comm.msb) ^ t.comm.lsb);
            auto const hash = mix(key + t.this_node);
            std::snprintf(state->name_, sizeof(state->name_),
                "/hpxc_%016llx_%06x", static_cast<unsigned long long>(hash),
                static_cast<unsigned>(key & 0xffffffU));
            int const fd = ::shm_open(state->name_,
                leader ? O_CREAT | O_EXCL | O_RDWR : O_RDWR, leader ? 0600 : 0);
            if (fd < 0)
            {
                // In particular EEXIST never gives us unlink ownership.
                return nullptr;
            }
            state->owns_name_.store(leader, std::memory_order_relaxed);
            auto close_fd =
                hpx::experimental::scope_exit([fd]() noexcept { ::close(fd); });
            auto const length = static_cast<off_t>(bytes);
            if (leader)
            {
                if (::ftruncate(fd, length) != 0)
                {
                    return nullptr;
                }
#if defined(__linux__)
                // ftruncate alone permits sparse tmpfs pages that can SIGBUS.
                if (::posix_fallocate(fd, 0, length) != 0)
                {
                    return nullptr;
                }
#endif
            }

            struct stat info{};
            if (::fstat(fd, &info) != 0 || info.st_size != length)
            {
                return nullptr;
            }
            auto* mapping = ::mmap(
                nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (mapping == MAP_FAILED)
            {
                return nullptr;
            }
            state->mapping_ = mapping;
            state->slots_ =
                static_cast<std::byte*>(mapping) + sizeof(shm_segment_header);

            if (leader)
            {
                auto* h = ::new (mapping) shm_segment_header{};
                h->magic = magic;
                h->version = version;
                h->comm_msb = t.comm.msb;
                h->comm_lsb = t.comm.lsb;
                h->node_id = t.this_node;
                h->local_size = t.local_size;
                h->slot_size = t.slot_size;
                h->slot_depth = t.slot_depth;
                h->total_bytes = bytes;
                auto const count = 2 * state->direction_slots_ + t.slot_depth;
                for (std::size_t i = 0; i != count; ++i)
                {
                    ::new (state->slots_ + i * state->stride_)
                        shm_slot_header{};
                }
                h->ready_flag.store(1, std::memory_order_release);
            }
            else
            {
                auto const* h = static_cast<shm_segment_header const*>(mapping);
                if (h->ready_flag.load(std::memory_order_acquire) != 1 ||
                    h->magic != magic || h->version != version ||
                    h->comm_msb != t.comm.msb || h->comm_lsb != t.comm.lsb ||
                    h->node_id != t.this_node ||
                    h->local_size != t.local_size ||
                    h->slot_size != t.slot_size ||
                    h->slot_depth != t.slot_depth || h->total_bytes != bytes)
                {
                    return nullptr;
                }
            }
            return state;
        }
        catch (...)
        {
            return nullptr;
        }
    }

    void shm_state::unlink_segment_name() noexcept
    {
        if (owns_name_.exchange(false, std::memory_order_acq_rel) &&
            ::shm_unlink(name_) != 0 && errno != ENOENT)
        {
            // Permit the destructor to retry a failed early unlink.
            owns_name_.store(true, std::memory_order_release);
        }
    }

    shm_state::~shm_state()
    {
        unlink_segment_name();
        if (mapping_)
        {
            ::munmap(mapping_, total_bytes_);
        }
    }
}    // namespace hpx::collectives::detail

#endif    // HPX_COLLECTIVES_HAVE_SHARED_MEMORY
#endif    // !HPX_COMPUTE_DEVICE_CODE
