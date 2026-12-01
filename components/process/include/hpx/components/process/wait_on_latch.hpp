// Copyright (c) 2016-2022 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/process_local.hpp>
#include <hpx/modules/serialization.hpp>

#include <string>

namespace hpx::components::process {

    // An initializer of hpx::process::execute that waits, after the child is
    // started, until the HPX locality it runs connects back to this one (by
    // a latch registered under the given name). It needs the distributed
    // runtime, so it is part of this component, not of hpx::process.
    class wait_on_latch
#if defined(HPX_WINDOWS)
      : public hpx::process::windows::initializers::initializer_base
#else
      : public hpx::process::posix::initializers::initializer_base
#endif
    {
    public:
        wait_on_latch() = default;

        explicit wait_on_latch(std::string const& connect_to)
          : connect_to_(connect_to)
        {
        }

#if defined(HPX_WINDOWS)
        template <typename WindowsExecutor>
        void on_CreateProcess_success(WindowsExecutor&) const
#else
        template <typename PosixExecutor>
        void on_fork_success(PosixExecutor&) const
#endif
        {
            // wait for the newly launched HPX locality to connect back here
            hpx::distributed::latch l(2);
            l.register_as(connect_to_);
            l.arrive_and_wait();
        }

    private:
        friend class hpx::serialization::access;

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            // clang-format off
            ar & connect_to_;
            // clang-format on
        }

        std::string connect_to_;
    };
}    // namespace hpx::components::process
