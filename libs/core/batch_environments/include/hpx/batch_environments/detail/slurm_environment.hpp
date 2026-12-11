//  Copyright (c) 2007-2022 Hartmut Kaiser
//  Copyright (c) 2013-2015 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <vector>
#endif

namespace hpx::util::batch_environments::detail {

    // export this for tests
    HPX_CXX_CORE_EXPORT struct slurm_environment
    {
        HPX_CORE_EXPORT slurm_environment(
            std::vector<std::string>& nodelist, bool debug);

        constexpr bool valid() const noexcept
        {
            return valid_;
        }

        constexpr std::size_t node_num() const noexcept
        {
            return node_num_;
        }

        constexpr std::size_t num_threads() const noexcept
        {
            return num_threads_;
        }

        constexpr std::size_t num_localities() const noexcept
        {
            return num_localities_;
        }

    private:
        std::size_t node_num_;
        std::size_t num_threads_;
        std::size_t num_tasks_;
        std::size_t num_localities_;
        bool valid_;

        HPX_CORE_EXPORT void retrieve_number_of_localities(bool debug);
        HPX_CORE_EXPORT void retrieve_number_of_tasks(bool debug);
        HPX_CORE_EXPORT void retrieve_nodelist(
            std::vector<std::string>& nodes, bool debug);
        HPX_CORE_EXPORT void retrieve_number_of_threads();
    };
}    // namespace hpx::util::batch_environments::detail
