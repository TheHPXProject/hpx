// Copyright (c) 2012 Vinay C Amatya
// Copyright (c) Bryce Adelstein-Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(__linux) || defined(linux) || defined(linux__) || defined(__linux__)

#include <sys/mman.h>
#include <sys/param.h>
#include <sys/types.h>
#include <unistd.h>

#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/hardware.hpp>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <locale>
#include <string>
#include <vector>

namespace hpx { namespace performance_counters { namespace memory {

    namespace {

        // fields of /proc/<pid>/statm, in pages
        struct proc_statm
        {
            std::uint64_t size;
            std::uint64_t resident;
            std::uint64_t share;
            std::uint64_t text;
            std::uint64_t lib;
            std::uint64_t data;
            std::uint64_t dt;
        };
    }    // namespace

    bool read_proc_statm(proc_statm& ps, std::int32_t pid)
    {
        std::string filename = hpx::util::format("/proc/{1}/statm", pid);

        std::ifstream in(filename);
        // a global locale could treat the separating spaces as grouping
        in.imbue(std::locale::classic());

        return static_cast<bool>(in >> ps.size >> ps.resident >> ps.share >>
            ps.text >> ps.lib >> ps.data >> ps.dt);
    }

    ///////////////////////////////////////////////////////////////////////////
    // Returns virtual memory usage.
    std::uint64_t read_psm_virtual(bool)
    {
        proc_statm ps;

        if (!read_proc_statm(ps, getpid()))
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_data,
                "hpx::performance_counters::memory::read_psm_virtual",
                "failed to parse '/proc/{1}/statm'", getpid());
            return std::uint64_t(-1);
        }

        // ps.size is in pages, but we need to return the number of bytes.
        return ps.size * hpx::util::hardware::page_size();
    }

    // Returns resident memory usage.
    std::uint64_t read_psm_resident(bool)
    {
        proc_statm ps;

        if (!read_proc_statm(ps, getpid()))
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_data,
                "hpx::performance_counters::memory::read_psm_resident",
                "failed to parse '/proc/{1}/statm'", getpid());
            return std::uint64_t(-1);
        }

        // ps.resident is in pages, but we need to return the number of bytes.
        return ps.resident * hpx::util::hardware::page_size();
    }

    // Returns total available memory
    std::uint64_t read_total_mem_avail(bool)
    {
        std::string file = "/proc/meminfo";
        std::ifstream in;

        char buffer[1024];
        in.open(file.c_str());

        //Available Memory is on 3rd line
        for (int k = 0; k < 3; k++)
        {
            in.getline(buffer, 1024);
        }
        in.close();
        std::string tbuf = buffer;
        tbuf.copy(buffer, 11, 13);
        return atol(buffer);
    }

}}}    // namespace hpx::performance_counters::memory

#endif
