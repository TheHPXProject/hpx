////////////////////////////////////////////////////////////////////////////////
//  Copyright (c) 2007-2025 Hartmut Kaiser
//  Copyright (c) 2008-2009 Chirag Dekate, Anshul Tandon
//  Copyright (c) 2012-2013 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/hardware.hpp>
#include <hpx/topology/cpu_mask.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <array>
#include <iosfwd>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#endif

#include <hwloc.h>

#if defined(HPX_NATIVE_MIC) && HWLOC_API_VERSION < 0x00010600
#error On Intel Xeon/Phi coprocessors HPX cannot be use with a HWLOC version earlier than V1.6.
#endif

namespace hpx::threads {

    /// Wraps an hwloc bitmap for HPX topology operations.
    HPX_CXX_CORE_EXPORT struct hpx_hwloc_bitmap_wrapper
    {
        HPX_NON_COPYABLE(hpx_hwloc_bitmap_wrapper);

        // take ownership of the hwloc allocated bitmap
        hpx_hwloc_bitmap_wrapper() noexcept
          : bmp_(nullptr)
        {
        }

        explicit hpx_hwloc_bitmap_wrapper(void* bmp) noexcept
          : bmp_(static_cast<hwloc_bitmap_t>(bmp))
        {
        }

        // frees the hwloc allocated bitmap
        ~hpx_hwloc_bitmap_wrapper()
        {
            hwloc_bitmap_free(bmp_);
        }

        void reset(hwloc_bitmap_t bmp) noexcept
        {
            if (bmp_)
                hwloc_bitmap_free(bmp_);
            bmp_ = bmp;
        }

        explicit constexpr operator bool() const noexcept
        {
            return bmp_ != nullptr;
        }

        hwloc_bitmap_t get_bmp() const noexcept
        {
            return bmp_;
        }

        // stringify the bitmap using hwloc
        friend HPX_CORE_EXPORT std::ostream& operator<<(
            std::ostream& os, hpx_hwloc_bitmap_wrapper const* bmp);

    private:
        // the raw bitmap object
        hwloc_bitmap_t bmp_;
    };

    HPX_CXX_CORE_EXPORT using hwloc_bitmap_ptr =
        std::shared_ptr<hpx_hwloc_bitmap_wrapper>;

    /// \brief Please see hwloc documentation for the corresponding
    /// enums HWLOC_MEMBIND_XXX
    HPX_CXX_CORE_EXPORT enum hpx_hwloc_membind_policy : int {
        membind_default = HWLOC_MEMBIND_DEFAULT,
        membind_firsttouch = HWLOC_MEMBIND_FIRSTTOUCH,
        membind_bind = HWLOC_MEMBIND_BIND,
        membind_interleave = HWLOC_MEMBIND_INTERLEAVE,
#if HWLOC_API_VERSION < 0x00020000
        membind_replicate = HWLOC_MEMBIND_REPLICATE,
#endif
        membind_nexttouch = HWLOC_MEMBIND_NEXTTOUCH,
        membind_mixed = HWLOC_MEMBIND_MIXED,
        // special HPX addition
        membind_user = HWLOC_MEMBIND_MIXED + 256
    };

#include <hpx/config/warnings_prefix.hpp>

    /// The cache of one level above a processing unit (see
    /// topology::get_cache_info).
    HPX_CXX_CORE_EXPORT struct cache_info
    {
        /// The size of the cache in bytes, 0 if the processing unit has no
        /// cache of the level.
        std::size_t size = 0;

        /// The size of a cache line in bytes.
        std::size_t line_size = 0;

        /// The number of cores that share the cache.
        std::size_t cores = 0;

        /// The number of processing units that share the cache.
        std::size_t pus = 0;

        /// The logical index of the cache among the caches of its level
        /// (with hwloc before 2.0, among all caches): processing units with
        /// a cache of the level share it if its index is the same.
        std::size_t index = 0;
    };

    /// A kind of core, for processors with cores of more than one kind (for
    /// instance performance and efficiency cores; see
    /// topology::get_core_kind_info).
    HPX_CXX_CORE_EXPORT struct core_kind
    {
        /// The index of the kind, from 0 to the number of kinds - 1.
        std::size_t index = 0;

        /// The rank of the kind by its efficiency, from 0 to the number of
        /// kinds - 1: a higher rank means greater performance (and possibly
        /// less energy efficiency). -1 if it is unknown.
        int efficiency = -1;

        /// The number of processing units of this kind, 0 if the kind
        /// doesn't exist.
        std::size_t pus = 0;

        /// What hwloc knows about the kind, as pairs of a name and a value
        /// (for instance "CoreType" or "FrequencyMaxMHz"); may be empty.
        std::vector<std::pair<std::string, std::string>> infos;
    };

    /// Provides access to the machine's processing-unit and memory topology.
    HPX_CXX_CORE_EXPORT struct HPX_CORE_EXPORT topology
    {
        topology();

        topology(topology const&) = delete;
        topology(topology&&) = delete;
        topology& operator=(topology const&) = delete;
        topology& operator=(topology&&) = delete;

        ~topology();

        /// \brief Return the Socket number of the processing unit the
        ///        given thread is running on.
        ///
        /// \param num_thread [in]
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        std::size_t get_socket_number(std::size_t num_thread,
            [[maybe_unused]] error_code& ec = throws) const noexcept
        {
            return socket_numbers_[num_thread % num_of_pus_];
        }

        /// \brief Return the NUMA node number of the processing unit the
        ///        given thread is running on.
        ///
        /// \param num_thread [in]
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        std::size_t get_numa_node_number(std::size_t num_thread,
            [[maybe_unused]] error_code& ec = throws) const noexcept
        {
            return numa_node_numbers_[num_thread % num_of_pus_];
        }

        /// \brief Return the number of the cache of the given level above
        ///        the given processing unit: processing units share the
        ///        cache of a level if its number is the same (the logical
        ///        index of the cache, see cache_info::index).
        ///
        /// \param num_pu [in] The processing unit.
        /// \param level  [in] The level of the cache, 1 to 5 (as for
        ///               get_cache_info).
        ///
        /// \returns no_cache if the processing unit has no cache of the
        ///          level, or if the level is not 1 to 5.
        std::size_t get_cache_number(
            std::size_t num_pu, int level) const noexcept
        {
            if (level < 1 || level > max_cache_level)
            {
                return no_cache;
            }
            return cache_numbers_[static_cast<std::size_t>(level - 1)]
                                 [num_pu % num_of_pus_];
        }

        static constexpr std::size_t no_cache = static_cast<std::size_t>(-1);
        static constexpr int max_cache_level = 5;

        /// \brief Return the hardware latency distance between two NUMA nodes.
        ///        Values are sourced from hwloc's distance matrix when
        ///        available; otherwise a standard default (10 = local,
        ///        20 = remote) is returned.
        ///
        /// \param node_a [in] logical index of the first NUMA node
        /// \param node_b [in] logical index of the second NUMA node
        std::size_t get_numa_distance(
            std::size_t node_a, std::size_t node_b) const noexcept
        {
            if (node_a < numa_node_distances_.size() &&
                node_b < numa_node_distances_[node_a].size())
            {
                return numa_node_distances_[node_a][node_b];
            }
            return node_a == node_b ? 10u : 20u;
        }

        /// \brief Return a bit mask where each set bit corresponds to a
        ///        processing unit available to the application.
        ///
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        mask_cref_type get_machine_affinity_mask(
            error_code& ec = throws) const noexcept;

        /// \brief Return a bit mask where each set bit corresponds to a
        ///        processing unit available to the service threads in the
        ///        application.
        ///
        /// \param used_processing_units [in] This is the mask of processing
        ///                   units which are not available for service threads.
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        mask_type get_service_affinity_mask(
            mask_cref_type used_processing_units,
            error_code& ec = throws) const;

        /// \brief Return a bit mask where each set bit corresponds to a
        ///        processing unit available to the given thread inside
        ///        the socket it is running on.
        ///
        /// \param num_thread [in]
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        mask_cref_type get_socket_affinity_mask(
            std::size_t num_thread, error_code& ec = throws) const;

        /// \brief Return a bit mask where each set bit corresponds to a
        ///        processing unit available to the given thread inside
        ///        the NUMA domain it is running on.
        ///
        /// \param num_thread [in]
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        mask_cref_type get_numa_node_affinity_mask(
            std::size_t num_thread, error_code& ec = throws) const;

        /// \brief Return a bit mask where each set bit corresponds to a
        ///        processing unit available to the given thread inside
        ///        the core it is running on.
        ///
        /// \param num_thread [in]
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        mask_cref_type get_core_affinity_mask(
            std::size_t num_thread, error_code& ec = throws) const;

        /// \brief Return a bit mask where each set bit corresponds to a
        ///        processing unit available to the given thread.
        ///
        /// \param num_thread [in]
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        mask_cref_type get_thread_affinity_mask(
            std::size_t num_thread, error_code& ec = throws) const;

        /// \brief Use the given bit mask to set the affinity of the given
        ///        thread. Each set bit corresponds to a processing unit the
        ///        thread will be allowed to run on.
        ///
        /// \param mask       [in]
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        ///
        /// \note  Use this function on systems where the affinity must be
        ///        set from inside the thread itself.
        void set_thread_affinity_mask(
            mask_cref_type mask, error_code& ec = throws) const;

        /// \brief Return a bit mask where each set bit corresponds to a
        ///        processing unit co-located with the memory the given
        ///        address is currently allocated on.
        ///
        /// \param lva        [in]
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        mask_type get_thread_affinity_mask_from_lva(
            void const* lva, error_code& ec = throws) const;

        /// \brief Prints the given mask \a m to os in a human-readable  form
        void print_affinity_mask(std::ostream& os, std::size_t num_thread,
            mask_cref_type m, std::string const& pool_name) const;

        /// \brief Reduce thread priority of the current thread.
        ///
        /// \param ec         [in,out] this represents the error status on exit,
        ///                   if this is pre-initialized to \a hpx#throws
        ///                   the function will throw on error instead.
        bool reduce_thread_priority(error_code& ec = throws) const;

        /// \brief Return the number of available NUMA domains
        std::size_t get_number_of_sockets() const;

        /// \brief Return the number of available NUMA domains
        std::size_t get_number_of_numa_nodes() const;

        /// \brief Return the number of available cores
        std::size_t get_number_of_cores() const;

        /// \brief Return the number of available hardware processing units
        std::size_t get_number_of_pus() const noexcept;

        /// \brief Return the model of the processor as the operating system
        ///        reports it (hwloc's CPUModel of the first package, or of
        ///        the machine; on Windows, where hwloc has none, the
        ///        registry's name of the first processor; on Linux without
        ///        a model name, as on aarch64, /proc/cpuinfo's implementer
        ///        and the parts of all cores, for instance "implementer 0x41
        ///        part 0xd85 0xd87"), empty if it is not known
        std::string get_cpu_model() const;

        /// \brief Return the name of this host, empty if it is not known
        std::string get_host_name() const;

        /// \brief Return the name of the operating system (for instance
        ///        "Linux" or "Windows"), empty if it is not known
        std::string get_os_name() const;

        /// \brief Return the release of the operating system (on Linux the
        ///        kernel's release), empty if it is not known
        std::string get_os_release() const;

        /// \brief Return the version of the operating system (on Linux the
        ///        kernel's build), empty if it is not known
        std::string get_os_version() const;

        /// \brief Return the architecture of the machine (for instance
        ///        "x86_64" or "aarch64"), empty if it is not known
        std::string get_architecture() const;

        /// \brief Return number of cores in given numa domain
        std::size_t get_number_of_numa_node_cores(std::size_t numa) const;

        /// \brief Return number of processing units in a given numa domain
        std::size_t get_number_of_numa_node_pus(std::size_t numa) const;

        /// \brief Return number of processing units in a given socket
        std::size_t get_number_of_socket_pus(std::size_t socket) const;

        /// \brief Return number of processing units in given core
        std::size_t get_number_of_core_pus(std::size_t core) const;

        /// \brief Return number of cores units in given socket
        std::size_t get_number_of_socket_cores(std::size_t socket) const;

        std::size_t get_core_number(
            std::size_t num_thread, error_code& /*ec*/ = throws) const
        {
            return core_numbers_[num_thread % num_of_pus_];
        }

        std::size_t get_pu_number(std::size_t num_core, std::size_t num_pu,
            error_code& ec = throws) const;

        /// Return the size of the cache associated with the given mask.
        std::size_t get_cache_size(mask_cref_type mask, int level) const;

        /// Return the cache of the given level (1 to 5; level 1 is the data
        /// or unified L1, not the instruction cache) above the given
        /// processing unit: its size, the size of its lines, and the number
        /// of cores and processing units that share it, so that a core's
        /// share of a cache is its size divided by its cores. All members
        /// are 0 if the processing unit has no cache of the level, or if the
        /// level or the processing unit don't exist.
        ///
        /// \param num_pu [in] The number of the processing unit (as for
        ///               get_pu_number).
        /// \param level  [in] The level of the cache, 1 to 5.
        cache_info get_cache_info(std::size_t num_pu, int level) const;

        /// Return the number of kinds of cores of the machine, at least 1.
        /// The kinds come from hwloc (version 2.4 and later); all cores are
        /// of one kind if hwloc doesn't know their kinds.
        std::size_t get_number_of_core_kinds() const;

        /// Return the kind of core of the given processing unit, from 0 to
        /// get_number_of_core_kinds() - 1 (see get_core_kind_info); 0 if
        /// the processing unit doesn't exist or its kind is unknown.
        ///
        /// \param num_pu [in] The number of the processing unit (as for
        ///               get_pu_number).
        std::size_t get_core_kind(std::size_t num_pu) const;

        /// Return the kind of core of the given index: its rank by
        /// efficiency, its number of processing units and what hwloc knows
        /// about it. Its number of processing units is 0 if the kind
        /// doesn't exist.
        ///
        /// \param kind [in] The index of the kind, from 0 to
        ///             get_number_of_core_kinds() - 1.
        core_kind get_core_kind_info(std::size_t kind) const;

        mask_type get_cpubind_mask(error_code& ec = throws) const;
        mask_type get_cpubind_mask(
            std::thread& handle, error_code& ec = throws) const;

        /// convert a cpu mask into a numa node mask in hwloc bitmap form
        hwloc_bitmap_ptr cpuset_to_nodeset(mask_cref_type mask) const;

        void write_to_log() const;

        /// This is equivalent to malloc(), except that it tries to allocate
        /// page-aligned memory from the OS.
        void* allocate(std::size_t len) const;

        /// allocate memory with binding to a numa node set as
        /// specified by the policy and flags (see hwloc docs)
        void* allocate_membind(std::size_t len, hwloc_bitmap_ptr const& bitmap,
            hpx_hwloc_membind_policy policy, int flags) const;

        threads::mask_type get_area_membind_nodeset(
            void const* addr, std::size_t len) const;

        bool set_area_membind_nodeset(
            void const* addr, std::size_t len, void* nodeset) const;

        int get_numa_domain(void const* addr) const;

        /// Free memory that was previously allocated by allocate
        void deallocate(void* addr, std::size_t len) const noexcept;

        static void print_vector(
            std::ostream& os, std::vector<std::size_t> const& v);
        static void print_mask_vector(
            std::ostream& os, std::vector<mask_type> const& v);
        void print_hwloc(std::ostream&) const;

        mask_type init_socket_affinity_mask_from_socket(
            std::size_t num_socket) const;
        mask_type init_numa_node_affinity_mask_from_numa_node(
            std::size_t num_numa_node) const;
        mask_type init_core_affinity_mask_from_core(std::size_t num_core,
            mask_cref_type default_mask = empty_mask) const;
        mask_type init_thread_affinity_mask(std::size_t num_thread) const;
        mask_type init_thread_affinity_mask(
            std::size_t num_core, std::size_t num_pu) const;

        hwloc_bitmap_t mask_to_bitmap(mask_cref_type mask,
            hwloc_obj_type_t htype, unsigned* count = nullptr) const;
        mask_type bitmap_to_mask(
            hwloc_bitmap_t bitmap, hwloc_obj_type_t htype) const;

    private:
        static mask_type empty_mask;

        std::size_t init_node_number(
            std::size_t num_thread, hwloc_obj_type_t type) const;

        std::size_t init_socket_number(std::size_t num_thread) const
        {
            return init_node_number(num_thread, HWLOC_OBJ_SOCKET);
        }

        std::size_t init_numa_node_number(std::size_t num_thread) const;

        std::size_t init_core_number(std::size_t num_thread) const
        {
            return init_node_number(
                num_thread, use_pus_as_cores_ ? HWLOC_OBJ_PU : HWLOC_OBJ_CORE);
        }

        void extract_node_mask(hwloc_obj_t parent, mask_type& mask) const;

        std::size_t get_number_of_core_pus_locked(std::size_t core) const;

        std::size_t extract_node_count(
            hwloc_obj_t parent, hwloc_obj_type_t type, std::size_t count) const;
        std::size_t extract_node_count_locked(
            hwloc_obj_t parent, hwloc_obj_type_t type, std::size_t count) const;

        mask_type init_machine_affinity_mask() const;
        mask_type init_socket_affinity_mask(std::size_t num_thread) const
        {
            return init_socket_affinity_mask_from_socket(
                get_socket_number(num_thread));
        }

        mask_type init_numa_node_affinity_mask(std::size_t num_thread) const
        {
            return init_numa_node_affinity_mask_from_numa_node(
                get_numa_node_number(num_thread));
        }

        mask_type init_core_affinity_mask(std::size_t num_thread) const
        {
            mask_type const default_mask =
                numa_node_affinity_masks_[num_thread];
            return init_core_affinity_mask_from_core(
                get_core_number(num_thread), default_mask);
        }

        void init_num_of_pus();

        hwloc_obj_t get_pu_obj(std::size_t num_pu) const;

        hwloc_topology_t topo = nullptr;

        // We need to define a constant pu offset.
        // This is mainly to skip the first Core on the Xeon Phi
        // which is reserved for OS related tasks
#if !defined(HPX_NATIVE_MIC)
        static constexpr std::size_t pu_offset = 0;
        static constexpr std::size_t core_offset = 0;
#else
        static constexpr std::size_t pu_offset = 4;
        static constexpr std::size_t core_offset = 1;
#endif

        std::size_t num_of_pus_ = 0;
        bool use_pus_as_cores_ = false;

        using mutex_type = hpx::util::spinlock;
        mutable mutex_type topo_mtx;

        // Number masks:
        // Vectors of non-negative integers
        // Indicating which architecture object each PU belongs to.
        // For example, numa_node_numbers[0] indicates which numa node
        // number PU #0 (zero-based index) belongs to
        std::vector<std::size_t> socket_numbers_;
        std::vector<std::size_t> numa_node_numbers_;
        std::vector<std::size_t> core_numbers_;
        // the number of the cache of each level (1 to 5) above each PU, or
        // no_cache (see get_cache_number)
        std::array<std::vector<std::size_t>, max_cache_level> cache_numbers_;

        // Affinity masks: vectors of bitmasks
        // - Length of the vector: number of PUs of the machine
        // - Elements of the vector:
        // Bitmasks of length equal to the number of PUs of the machine.
        // The bitmasks indicate which PUs belong to which resource.
        // For example, core_affinity_masks[0] is a bitmask, where the
        // elements = 1 indicate the PUs that belong to the core on which
        // PU #0 (zero-based index) lies.
        mask_type machine_affinity_mask_ = mask_type();
        std::vector<mask_type> socket_affinity_masks_;
        std::vector<mask_type> numa_node_affinity_masks_;
        std::vector<mask_type> core_affinity_masks_;
        std::vector<mask_type> thread_affinity_masks_;

        // numa_node_distances_[i][j] holds the hardware latency distance
        // between NUMA node i and NUMA node j as reported by hwloc.
        // Indexed by logical NUMA node number.
        std::vector<std::vector<std::size_t>> numa_node_distances_;

        void init_numa_node_distances();
    };

#include <hpx/config/warnings_suffix.hpp>

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT topology& create_topology();

    /// Get the global topology instance
    HPX_CXX_CORE_EXPORT inline topology const& get_topology()
    {
        return create_topology();
    }

    ///////////////////////////////////////////////////////////////////////////
    // Forwards to hpx::util::hardware::page_size(), which the coroutines use
    // too.
    HPX_CXX_CORE_EXPORT inline std::size_t get_memory_page_size()
    {
        return hpx::util::hardware::page_size();
    }
}    // namespace hpx::threads
