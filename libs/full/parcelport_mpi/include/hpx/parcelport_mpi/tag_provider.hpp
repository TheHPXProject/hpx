//  Copyright (c) 2014-2015 Thomas Heller
//  Copyright (c)      2023 Jiakun Yan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_MPI)
#include <hpx/modules/mpi_base.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#endif

namespace hpx::parcelset::policies::mpi {

    struct tag_provider
    {
        constexpr tag_provider() noexcept
          : next_tag(0)
        {
        }

        [[nodiscard]] int get_next_tag() noexcept
        {
            // MPI_MAX_TAG has all lower bits set. That way the tags are always
            // positive, and they still don't repeat early if the counter wraps
            // around.
            auto const mask =
                static_cast<unsigned int>(util::mpi_environment::MPI_MAX_TAG);
            unsigned int tag;
            do
            {
                tag = next_tag.fetch_add(1, std::memory_order_relaxed) & mask;
            } while (tag == 0);    // reserved for header messages
            return static_cast<int>(tag);
        }

        std::atomic<unsigned int> next_tag;
    };
}    // namespace hpx::parcelset::policies::mpi

#endif
